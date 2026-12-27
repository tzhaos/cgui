export module cgui:app;

import std;

import :slot_map;
import :frame;

export namespace cgui {

class App;
class Platform;
class Window;
class AnyElement;
class FrameContext;
struct WindowOptions;
struct PathPromptOptions;
struct SavePathPromptOptions;

struct WindowId {
    std::uint64_t id = 0;

    constexpr bool valid() const noexcept { return id != 0; }
    constexpr bool operator==(const WindowId&) const noexcept = default;
};

template <typename V = void>
class WindowHandle;

template <typename T>
class Entity;

template <typename T>
class WeakEntity;

template <typename T>
class Context;

class Subscription {
public:
    Subscription() noexcept = default;
    explicit Subscription(std::function<void()> unsubscribe) noexcept : unsubscribe_(std::move(unsubscribe)) {}
    ~Subscription() { cancel(); }

    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;

    Subscription(Subscription&& other) noexcept : unsubscribe_(std::exchange(other.unsubscribe_, nullptr)) {}
    Subscription& operator=(Subscription&& other) noexcept {
        if (this != &other) {
            cancel();
            unsubscribe_ = std::exchange(other.unsubscribe_, nullptr);
        }
        return *this;
    }

    void detach() noexcept { unsubscribe_ = nullptr; }

    void cancel() noexcept {
        if (unsubscribe_) {
            auto fn = std::exchange(unsubscribe_, nullptr);
            fn();
        }
    }

private:
    std::function<void()> unsubscribe_;
};

} // namespace cgui

namespace cgui::detail {

template <typename Win, typename V>
void attach_window_root_view(Win& win, const Entity<V>& root) {
    win.set_root_view(root);
}

struct EntityToken {
    EntityId id{};
    std::function<void(EntityId)> on_drop;

    EntityToken() = default;
    EntityToken(EntityId entity_id, std::function<void(EntityId)> drop_callback)
        : id(entity_id), on_drop(std::move(drop_callback)) {}

    EntityToken(const EntityToken&) = delete;
    EntityToken& operator=(const EntityToken&) = delete;
    EntityToken(EntityToken&&) = delete;
    EntityToken& operator=(EntityToken&&) = delete;

    ~EntityToken() {
        if (on_drop && id.valid()) {
            on_drop(id);
        }
    }
};

} // namespace cgui::detail

export namespace cgui {

template <typename T>
class WeakEntity {
public:
    WeakEntity() noexcept = default;

    explicit WeakEntity(std::weak_ptr<detail::EntityToken> token, EntityId id) noexcept
        : token_(std::move(token)), id_(id) {}

    EntityId entity_id() const noexcept { return id_; }

    std::optional<Entity<T>> upgrade() const noexcept;

    bool is_alive() const noexcept { return !token_.expired(); }

private:
    std::weak_ptr<detail::EntityToken> token_;
    EntityId id_{};
};

template <typename T>
class Entity {
public:
    Entity() noexcept = default;

    explicit Entity(std::shared_ptr<detail::EntityToken> token) noexcept : token_(std::move(token)) {}

    bool valid() const noexcept { return static_cast<bool>(token_) && token_->id.valid(); }
    EntityId entity_id() const noexcept { return token_ ? token_->id : EntityId{}; }

    WeakEntity<T> downgrade() const noexcept {
        return WeakEntity<T>{std::weak_ptr<detail::EntityToken>(token_), entity_id()};
    }

    const T& read(const App& app) const;

    template <typename Fn>
    decltype(auto) update(App& app, Fn&& fn) const;

    bool operator==(const Entity& other) const noexcept { return entity_id() == other.entity_id(); }

private:
    std::shared_ptr<detail::EntityToken> token_;
};

template <typename T>
std::optional<Entity<T>> WeakEntity<T>::upgrade() const noexcept {
    if (auto sp = token_.lock()) {
        return Entity<T>{std::move(sp)};
    }
    return std::nullopt;
}

class App {
public:
    App() : alive_flag_(std::make_shared<bool>(true)) {}
    ~App() { *alive_flag_ = false; }

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    template <typename T, typename Fn>
    Entity<T> new_entity(Fn&& build) {
        // Insert placeholder or construct directly with Context after slot allocation.
        auto alive = alive_flag_;
        std::shared_ptr<detail::EntityToken> token;

        if constexpr (std::is_invocable_v<Fn, Context<T>&>) {
            // Reserve with default or build first, then bind token.
            auto pending_id = EntityId{};
            auto token_holder = std::make_shared<detail::EntityToken>();
            Context<T> cx(*this, token_holder);
            T value = std::forward<Fn>(build)(cx);
            pending_id = entities_.insert(std::move(value));
            token_holder->id = pending_id;
            token_holder->on_drop = [this, alive](EntityId id) {
                if (*alive) {
                    drop_entity(id);
                }
            };
            token = std::move(token_holder);
        } else {
            T value = std::forward<Fn>(build)();
            const EntityId id = entities_.insert(std::move(value));
            token = std::make_shared<detail::EntityToken>(
                id,
                [this, alive](EntityId dropped_id) {
                    if (*alive) {
                        drop_entity(dropped_id);
                    }
                });
        }

        flush_effects();
        return Entity<T>{std::move(token)};
    }

    template <typename T>
    const T& read(const Entity<T>& entity) const {
        dependencies_.read(entity.entity_id());
        return entities_.read<T>(entity.entity_id());
    }

    template <typename T, typename Fn>
    decltype(auto) update(const Entity<T>& entity, Fn&& fn) {
        auto lease = entities_.lease<T>(entity.entity_id());
        dependencies_.read(entity.entity_id());
        ++effect_depth_;
        Context<T> cx(*this, entity);
        if constexpr (std::is_void_v<std::invoke_result_t<Fn, T&, Context<T>&>>) {
            try {
                std::forward<Fn>(fn)(*lease, cx);
            } catch (...) {
                lease.release();
                --effect_depth_;
                throw;
            }
            lease.release();
            --effect_depth_;
            flush_effects();
        } else {
            auto result = [&]() {
                try {
                    return std::forward<Fn>(fn)(*lease, cx);
                } catch (...) {
                    lease.release();
                    --effect_depth_;
                    throw;
                }
            }();
            lease.release();
            --effect_depth_;
            flush_effects();
            return result;
        }
    }

    template <typename T>
    Subscription observe(const Entity<T>& target, std::function<void(App&)> callback) {
        const EntityId id = target.entity_id();
        const std::uint64_t sub_id = ++next_sub_id_;
        observers_[id].push_back(ObserverEntry{sub_id, std::move(callback)});
        auto alive = alive_flag_;
        return Subscription{[this, alive, id, sub_id]() {
            if (!*alive) {
                return;
            }
            if (auto it = observers_.find(id); it != observers_.end()) {
                auto& vec = it->second;
                std::erase_if(vec, [sub_id](const ObserverEntry& e) { return e.id == sub_id; });
            }
        }};
    }

    template <typename Event, typename T>
    Subscription subscribe(const Entity<T>& emitter, std::function<void(const Event&, App&)> callback) {
        const EventKey key{emitter.entity_id(), std::type_index(typeid(Event))};
        const std::uint64_t sub_id = ++next_sub_id_;
        subscribers_[key].push_back(SubscriberEntry{
            sub_id,
            [cb = std::move(callback)](const std::any& payload, App& app) {
                cb(std::any_cast<const Event&>(payload), app);
            }});
        auto alive = alive_flag_;
        return Subscription{[this, alive, key, sub_id]() {
            if (!*alive) {
                return;
            }
            if (auto it = subscribers_.find(key); it != subscribers_.end()) {
                auto& vec = it->second;
                std::erase_if(vec, [sub_id](const SubscriberEntry& e) { return e.id == sub_id; });
            }
        }};
    }

    template <typename G>
    void set_global(G value) {
        const std::type_index tid(typeid(G));
        auto& slot = globals_[tid];
        slot.value = std::make_shared<G>(std::move(value));
        ++slot.revision;
        queue_global_notify(tid);
        flush_effects();
    }

    template <typename G>
    bool has_global() const {
        const std::type_index tid(typeid(G));
        const bool present = globals_.contains(tid);
        if (!present) dependencies_.read(tid);
        return present;
    }

    template <typename G>
    std::uint64_t global_revision() const {
        const std::type_index tid(typeid(G));
        dependencies_.read(tid);
        const auto it = globals_.find(tid);
        return it == globals_.end() ? 0 : it->second.revision;
    }

    template <typename G>
    const G& global() const {
        const std::type_index tid(typeid(G));
        dependencies_.read(tid);
        const auto it = globals_.find(tid);
        if (it == globals_.end()) {
            throw std::runtime_error("App::global: requested global is not registered");
        }
        return *static_cast<const G*>(it->second.value.get());
    }

    template <typename G, typename Fn>
    void update_global(Fn&& fn) {
        const std::type_index tid(typeid(G));
        const auto it = globals_.find(tid);
        if (it == globals_.end()) {
            throw std::runtime_error("App::update_global: requested global is not registered");
        }
        ++effect_depth_;
        try {
            std::forward<Fn>(fn)(*static_cast<G*>(it->second.value.get()), *this);
        } catch (...) {
            --effect_depth_;
            throw;
        }
        --effect_depth_;
        ++globals_.at(tid).revision;
        queue_global_notify(tid);
        flush_effects();
    }

    template <typename G>
    Subscription observe_global(std::function<void(App&)> callback) {
        const std::type_index tid(typeid(G));
        const std::uint64_t sub_id = ++next_sub_id_;
        global_observers_[tid].push_back(ObserverEntry{sub_id, std::move(callback)});
        auto alive = alive_flag_;
        return Subscription{[this, alive, tid, sub_id]() {
            if (!*alive) {
                return;
            }
            if (auto it = global_observers_.find(tid); it != global_observers_.end()) {
                std::erase_if(it->second, [sub_id](const ObserverEntry& e) { return e.id == sub_id; });
            }
        }};
    }

    void queue_notify(EntityId id) {
        if (id.valid() && pending_notifications_.insert(id).second) {
            pending_effects_.push_back([this, id]() {
                pending_notifications_.erase(id);
                dependencies_.changed(id);
                if (auto it = observers_.find(id); it != observers_.end()) {
                    const auto copy = it->second;
                    for (const auto& entry : copy) {
                        if (entry.callback) {
                            entry.callback(*this);
                        }
                    }
                }
            });
            if (effect_depth_ == 0) {
                flush_effects();
            }
        }
    }

    template <typename Event>
    void queue_emit(EntityId emitter, Event event) {
        const EventKey key{emitter, std::type_index(typeid(Event))};
        std::any payload = std::move(event);
        pending_effects_.push_back([this, key, payload = std::move(payload)]() {
            if (auto it = subscribers_.find(key); it != subscribers_.end()) {
                const auto copy = it->second;
                for (const auto& entry : copy) {
                    if (entry.callback) {
                        entry.callback(payload, *this);
                    }
                }
            }
        });
        if (effect_depth_ == 0) {
            flush_effects();
        }
    }

    std::size_t entity_count() const noexcept { return entities_.live_count(); }

    // Integrated Platform & Multi-Window management (implemented in `cgui:window`).
    Platform& platform();
    bool has_platform() const noexcept { return platform_ != nullptr; }

    template <typename V, typename BuildFn>
    WindowHandle<V> open_window(const WindowOptions& options, BuildFn&& build_root_view) {
        auto [wid, win] = create_window(options);

        Entity<V> root;
        if constexpr (std::is_invocable_r_v<Entity<V>, BuildFn, Window&, App&>) {
            root = std::forward<BuildFn>(build_root_view)(*win, *this);
        } else if constexpr (std::is_invocable_v<BuildFn, Window&, Context<V>&>) {
            Window* win_ptr = win.get();
            root = new_entity<V>([&](Context<V>& cx) -> V {
                return std::forward<BuildFn>(build_root_view)(*win_ptr, cx);
            });
        } else {
            root = new_entity<V>(std::forward<BuildFn>(build_root_view));
        }

        detail::attach_window_root_view(*win, root);
        return WindowHandle<V>{wid, root};
    }

    WindowHandle<void> open_window(const WindowOptions& options, std::function<AnyElement(Window&)> render_fn);

    Window* find_window(WindowId id) noexcept {
        const auto it = managed_windows_.find(id.id);
        return it != managed_windows_.end() ? it->second.get() : nullptr;
    }

    const Window* find_window(WindowId id) const noexcept {
        const auto it = managed_windows_.find(id.id);
        return it != managed_windows_.end() ? it->second.get() : nullptr;
    }

    void close_window(WindowId id);
    std::size_t window_count() const noexcept { return managed_windows_.size(); }

    void set_quit_when_all_windows_closed(bool enabled) noexcept { quit_when_all_windows_closed_ = enabled; }
    bool quit_when_all_windows_closed() const noexcept { return quit_when_all_windows_closed_; }

    std::vector<std::string> prompt_for_paths(const PathPromptOptions& options);
    std::optional<std::string> prompt_for_new_path(const SavePathPromptOptions& options);

    void run();
    void quit();

private:
    struct ObserverEntry {
        std::uint64_t id = 0;
        std::function<void(App&)> callback;
    };

    struct SubscriberEntry {
        std::uint64_t id = 0;
        std::function<void(const std::any&, App&)> callback;
    };

    struct EventKey {
        EntityId id{};
        std::type_index type;

        bool operator==(const EventKey&) const noexcept = default;
    };

    struct EventKeyHash {
        std::size_t operator()(const EventKey& k) const noexcept {
            return EntityIdHash{}(k.id) ^ (k.type.hash_code() * 0x9E3779B97F4A7C15ull);
        }
    };

    void queue_global_notify(std::type_index tid) {
        if (!pending_globals_.insert(tid).second) return;
        pending_effects_.push_back([this, tid]() {
            pending_globals_.erase(tid);
            dependencies_.changed(tid);
            if (auto it = global_observers_.find(tid); it != global_observers_.end()) {
                const auto copy = it->second;
                for (const auto& entry : copy) {
                    if (entry.callback) {
                        entry.callback(*this);
                    }
                }
            }
        });
    }

    void flush_effects() {
        if (effect_depth_ > 0 || flushing_) {
            return;
        }
        flushing_ = true;
        try {
            while (!pending_effects_.empty()) {
                auto fn = std::move(pending_effects_.front());
                pending_effects_.pop_front();
                if (fn) {
                    fn();
                }
            }
        } catch (...) {
            flushing_ = false;
            throw;
        }
        flushing_ = false;
    }

    void drop_entity(EntityId id) {
        observers_.erase(id);
        for (auto it = subscribers_.begin(); it != subscribers_.end();) {
            if (it->first.id == id) {
                it = subscribers_.erase(it);
            } else {
                ++it;
            }
        }
        entities_.remove(id);
    }

    template <typename V>
    friend class WindowHandle;
    friend class Window;
    friend class FrameContext;

    std::pair<WindowId, std::shared_ptr<Window>> create_window(const WindowOptions& options);

    void retire_managed_window(WindowId wid);

    // Entity-owned jobs may post their final completion while the entities are being released.
    std::shared_ptr<Platform> platform_;
    EntitySlotMap entities_;
    std::unordered_map<std::uint64_t, std::shared_ptr<Window>> managed_windows_;
    std::vector<std::shared_ptr<Window>> retired_windows_;
    std::uint64_t next_window_id_ = 0;
    bool quit_when_all_windows_closed_ = true;
    std::unordered_map<EntityId, std::vector<ObserverEntry>, EntityIdHash> observers_;
    std::unordered_map<EventKey, std::vector<SubscriberEntry>, EventKeyHash> subscribers_;
    struct GlobalSlot {
        std::shared_ptr<void> value;
        std::uint64_t revision = 0;
    };
    std::unordered_map<std::type_index, GlobalSlot> globals_;
    std::unordered_map<std::type_index, std::vector<ObserverEntry>> global_observers_;
    std::deque<std::function<void()>> pending_effects_;
    std::unordered_set<EntityId, EntityIdHash> pending_notifications_;
    std::unordered_set<std::type_index> pending_globals_;
    detail::FrameDependencies dependencies_;
    std::uint64_t next_sub_id_ = 0;
    std::uint32_t effect_depth_ = 0;
    bool flushing_ = false;
    std::shared_ptr<bool> alive_flag_;
};

template <typename T>
class Context {
public:
    Context(App& app, const Entity<T>& entity) noexcept : app_(app), entity_(entity) {}
    Context(App& app, std::shared_ptr<detail::EntityToken> token) noexcept : app_(app), entity_(std::move(token)) {}

    App& app() noexcept { return app_; }
    const App& app() const noexcept { return app_; }

    EntityId entity_id() const noexcept { return entity_.entity_id(); }
    Entity<T> entity() const noexcept { return entity_; }
    WeakEntity<T> weak_entity() const noexcept { return entity_.downgrade(); }

    void notify() { app_.queue_notify(entity_.entity_id()); }

    template <typename Event>
    void emit(Event&& event) {
        app_.queue_emit<std::remove_cvref_t<Event>>(entity_.entity_id(), std::forward<Event>(event));
    }

    template <typename G>
    const G& global() const {
        return app_.global<G>();
    }

    template <typename Target, typename Fn>
    Subscription observe(const Entity<Target>& target, Fn&& fn) {
        return app_.observe(target, std::forward<Fn>(fn));
    }

    template <typename Event, typename Target, typename Fn>
    Subscription subscribe(const Entity<Target>& target, Fn&& fn) {
        return app_.subscribe<Event>(target, std::forward<Fn>(fn));
    }

    template <typename G, typename Fn>
    Subscription observe_global(Fn&& fn) {
        return app_.observe_global<G>(std::forward<Fn>(fn));
    }

    // GPUI `cx.listener(|this, event, window, cx| ...)` equivalent.
    // Captures only a `WeakEntity<T>` (no cycle, no raw `App*`), automatically upgrading
    // and opening an `entity.update(app, ...)` transaction when the event fires.
    template <typename Fn>
        requires (!std::is_member_function_pointer_v<std::remove_cvref_t<Fn>>)
    auto listener(Fn&& fn) const {
        WeakEntity<T> weak = weak_entity();
        return [weak, fn = std::forward<Fn>(fn)](const auto& event, Window& window, App& app) mutable {
            if (auto entity = weak.upgrade()) {
                entity->update(app, [&](T& self, Context<T>& cx) {
                    fn(self, event, window, cx);
                });
            }
        };
    }

    template <typename Ev>
    auto listener(void (T::*method)(const Ev&, Window&, Context<T>&)) const {
        WeakEntity<T> weak = weak_entity();
        return [weak, method](const Ev& event, Window& window, App& app) {
            if (auto entity = weak.upgrade()) {
                entity->update(app, [&](T& self, Context<T>& cx) {
                    (self.*method)(event, window, cx);
                });
            }
        };
    }

    auto listener(void (T::*method)(bool, Window&, Context<T>&)) const {
        WeakEntity<T> weak = weak_entity();
        return [weak, method](bool flag, Window& window, App& app) {
            if (auto entity = weak.upgrade()) {
                entity->update(app, [&](T& self, Context<T>& cx) {
                    (self.*method)(flag, window, cx);
                });
            }
        };
    }

private:
    App& app_;
    Entity<T> entity_;
};

template <typename T>
const T& Entity<T>::read(const App& app) const {
    return app.read(*this);
}

template <typename T>
template <typename Fn>
decltype(auto) Entity<T>::update(App& app, Fn&& fn) const {
    return app.update(*this, std::forward<Fn>(fn));
}

} // namespace cgui
