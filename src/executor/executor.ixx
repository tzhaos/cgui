export module cgui:executor;

import std;

import :platform;

export namespace cgui {

class BackgroundExecutor {
public:
    explicit BackgroundExecutor(std::size_t thread_count = 0) {
        const std::size_t count =
            thread_count > 0 ? thread_count : std::max<std::size_t>(2, std::thread::hardware_concurrency());
        workers_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            workers_.emplace_back([this]() { worker_loop(); });
        }
    }

    ~BackgroundExecutor() { shutdown(); }

    BackgroundExecutor(const BackgroundExecutor&) = delete;
    BackgroundExecutor& operator=(const BackgroundExecutor&) = delete;

    void spawn(std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                return;
            }
            queue_.push_back(std::move(task));
        }
        cv_.notify_one();
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                return;
            }
            stopping_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) {
                t.join();
            }
        }
        workers_.clear();
    }

    std::size_t worker_count() const noexcept { return workers_.size(); }

private:
    void worker_loop() {
        while (true) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) {
                    return;
                }
                job = std::move(queue_.front());
                queue_.pop_front();
            }
            if (job) {
                job();
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::vector<std::thread> workers_;
    bool stopping_ = false;
};

class ForegroundExecutor {
public:
    explicit ForegroundExecutor(Platform& platform) noexcept : platform_(platform) {}

    void spawn(std::function<void()> task) const { platform_.post_to_foreground(std::move(task)); }

private:
    Platform& platform_;
};

// The UI owns submission and cancellation. A worker can retain one running revision
// and one successor. The same token invalidates results already queued for delivery.
class LatestJob {
public:
    LatestJob() = default;
    LatestJob(const LatestJob&) = delete;
    LatestJob& operator=(const LatestJob&) = delete;
    ~LatestJob() {
        cancel();
        worker_.request_stop();
        changed_.notify_one();
    }

    void cancel() {
        current_.request_stop();
        std::lock_guard lock(mutex_);
        next_ = {};
    }

    template <typename Owner, typename Build, typename Publish>
    void submit(Platform& platform, std::weak_ptr<Owner> owner, Build build, Publish publish) {
        current_.request_stop();
        current_ = std::stop_source{};
        auto task = [&platform, owner, token = current_.get_token(), build = std::move(build),
                     publish = std::move(publish)]() mutable {
            // The platform queue stores copyable callbacks, including for move-only results.
            auto result = std::make_shared<decltype(build(token))>(build(token));
            if (token.stop_requested()) return;
            platform.post_to_foreground([owner, token, result = std::move(result),
                                         publish = std::move(publish)]() mutable {
                if (token.stop_requested()) return;
                if (auto target = owner.lock()) publish(*target, std::move(*result));
            });
        };
        {
            std::lock_guard lock(mutex_);
            next_ = std::move(task);
        }
        if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
        changed_.notify_one();
    }

private:
    void run(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::unique_lock lock(mutex_);
            if (!changed_.wait(lock, stop, [this] { return static_cast<bool>(next_); })) return;
            auto task = std::exchange(next_, {});
            lock.unlock();
            task();
        }
    }

    std::stop_source current_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::function<void()> next_;
    std::jthread worker_;
};

// Coroutine Task with RAII auto-cancellation when dropped (unless detached).
class Task {
public:
    struct promise_type {
        std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);

        Task get_return_object() noexcept {
            return Task{std::coroutine_handle<promise_type>::from_promise(*this), cancelled};
        }
        std::suspend_never initial_suspend() noexcept { return {}; }
        std::suspend_never final_suspend() noexcept { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() noexcept { std::terminate(); }
    };

    Task() noexcept = default;
    Task(std::coroutine_handle<promise_type> h, std::shared_ptr<std::atomic<bool>> cancel_flag) noexcept
        : handle_(h), cancelled_(std::move(cancel_flag)) {}

    ~Task() { cancel(); }

    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    Task(Task&& other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)),
          cancelled_(std::move(other.cancelled_)),
          detached_(std::exchange(other.detached_, false)) {}

    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            cancel();
            handle_ = std::exchange(other.handle_, nullptr);
            cancelled_ = std::move(other.cancelled_);
            detached_ = std::exchange(other.detached_, false);
        }
        return *this;
    }

    void detach() noexcept { detached_ = true; }

    void cancel() noexcept {
        if (!detached_ && cancelled_) {
            cancelled_->store(true, std::memory_order_release);
        }
        handle_ = nullptr;
    }

    bool is_cancelled() const noexcept {
        return cancelled_ && cancelled_->load(std::memory_order_acquire);
    }

private:
    std::coroutine_handle<promise_type> handle_{};
    std::shared_ptr<std::atomic<bool>> cancelled_;
    bool detached_ = false;
};

struct SwitchToBackground {
    BackgroundExecutor& executor;
    std::shared_ptr<std::atomic<bool>> cancelled;

    bool await_ready() const noexcept { return false; }

    void await_suspend(std::coroutine_handle<Task::promise_type> h) {
        cancelled = h.promise().cancelled;
        executor.spawn([h, flag = cancelled]() {
            if (flag && flag->load(std::memory_order_acquire)) {
                h.destroy();
                return;
            }
            h.resume();
        });
    }

    void await_resume() const noexcept {}
};

struct SwitchToForeground {
    ForegroundExecutor& executor;
    std::shared_ptr<std::atomic<bool>> cancelled;

    bool await_ready() const noexcept { return false; }

    void await_suspend(std::coroutine_handle<Task::promise_type> h) {
        cancelled = h.promise().cancelled;
        executor.spawn([h, flag = cancelled]() {
            if (flag && flag->load(std::memory_order_acquire)) {
                h.destroy();
                return;
            }
            h.resume();
        });
    }

    void await_resume() const noexcept {}
};

inline SwitchToBackground on_background(BackgroundExecutor& bg) noexcept {
    return SwitchToBackground{bg, {}};
}

inline SwitchToForeground on_foreground(ForegroundExecutor& fg) noexcept {
    return SwitchToForeground{fg, {}};
}

} // namespace cgui
