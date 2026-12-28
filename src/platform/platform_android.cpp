module;

#include <android/log.h>
#include <android/native_window.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module cgui;

namespace cgui {
namespace {

class AndroidPlatform;

class AndroidWindow final : public PlatformWindow {
public:
    AndroidWindow(AndroidPlatform& platform, const WindowOptions& options);
    ~AndroidWindow() override {
        release_native_window();
    }

    void* native_handle() const noexcept override { return native_window_; }

    Size<Pixels> content_size() const noexcept override {
        const float s = scale_factor();
        if (metrics_.physical_size.is_empty()) {
            return logical_size_;
        }
        return {
            px(static_cast<float>(metrics_.physical_size.width.value) / s),
            px(static_cast<float>(metrics_.physical_size.height.value) / s),
        };
    }

    Size<DevicePixels> drawable_size() const noexcept override {
        if (!metrics_.physical_size.is_empty()) {
            return metrics_.physical_size;
        }
        const float s = scale_factor();
        return {
            DevicePixels{std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(logical_size_.width.value * s)))},
            DevicePixels{std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(logical_size_.height.value * s)))},
        };
    }

    float scale_factor() const noexcept override {
        const float dpr = metrics_.device_pixel_ratio > 0.0f ? metrics_.device_pixel_ratio : 1.0f;
        return std::clamp(dpr * ui_scale_, 0.5f, 8.0f);
    }

    bool is_maximized() const noexcept override { return true; }
    bool is_focused() const noexcept override { return focused_; }
    SafeArea safe_area() const noexcept override { return metrics_.safe_area; }

    void set_native_surface(void* native_surface, ViewportMetrics metrics) override {
        auto* next_window = static_cast<ANativeWindow*>(native_surface);
        if (next_window != native_window_) {
            if (next_window) {
                ANativeWindow_acquire(next_window);
            }
            release_native_window();
            native_window_ = next_window;
        }

        if (metrics.physical_size.is_empty() && native_window_) {
            const std::int32_t w = ANativeWindow_getWidth(native_window_);
            const std::int32_t h = ANativeWindow_getHeight(native_window_);
            if (w > 0 && h > 0) {
                metrics.physical_size = {DevicePixels{w}, DevicePixels{h}};
            }
        }
        if (metrics.device_pixel_ratio <= 0.0f) {
            metrics.device_pixel_ratio = metrics_.device_pixel_ratio > 0.0f ? metrics_.device_pixel_ratio : 1.0f;
        }

        const bool changed = (metrics != metrics_);
        metrics_ = metrics;

        if (native_window_ && !metrics_.physical_size.is_empty()) {
            ANativeWindow_setBuffersGeometry(
                native_window_,
                metrics_.physical_size.width.value,
                metrics_.physical_size.height.value,
                WINDOW_FORMAT_RGBA_8888);
        }

        if (changed && callbacks_.on_resize) {
            callbacks_.on_resize(content_size(), scale_factor());
        }
    }

    void present_cpu_frame(BgraFrame frame) override {
        if (!native_window_ || !frame.pixels || frame.size.is_empty()) {
            return;
        }
        const std::int32_t src_w = frame.size.width.value;
        const std::int32_t src_h = frame.size.height.value;
        ANativeWindow_setBuffersGeometry(native_window_, src_w, src_h, WINDOW_FORMAT_RGBA_8888);

        ANativeWindow_Buffer buffer{};
        if (ANativeWindow_lock(native_window_, &buffer, nullptr) != 0 || !buffer.bits) {
            __android_log_print(ANDROID_LOG_WARN, "cgui", "ANativeWindow_lock failed during CPU present");
            return;
        }

        const std::int32_t copy_w = std::min<std::int32_t>(src_w, buffer.width);
        const std::int32_t copy_h = std::min<std::int32_t>(src_h, buffer.height);
        auto* dst_base = static_cast<std::uint8_t*>(buffer.bits);

        if (buffer.format == WINDOW_FORMAT_RGBA_8888 || buffer.format == WINDOW_FORMAT_RGBX_8888) {
            const std::size_t dst_stride = static_cast<std::size_t>(buffer.stride) * 4u;
            for (std::int32_t y = 0; y < copy_h; ++y) {
                const auto* src_row = frame.pixels + static_cast<std::size_t>(y) * frame.stride;
                auto* dst_row = dst_base + static_cast<std::size_t>(y) * dst_stride;
                for (std::int32_t x = 0; x < copy_w; ++x) {
                    const std::size_t off = static_cast<std::size_t>(x) * 4u;
                    // BgraFrame is [B, G, R, A]; Android ANativeWindow RGBA_8888 is [R, G, B, A].
                    dst_row[off + 0] = src_row[off + 2];
                    dst_row[off + 1] = src_row[off + 1];
                    dst_row[off + 2] = src_row[off + 0];
                    dst_row[off + 3] = (buffer.format == WINDOW_FORMAT_RGBX_8888) ? 255u : src_row[off + 3];
                }
            }
        } else if (buffer.format == WINDOW_FORMAT_RGB_565) {
            const std::size_t dst_stride = static_cast<std::size_t>(buffer.stride);
            auto* dst16 = static_cast<std::uint16_t*>(buffer.bits);
            for (std::int32_t y = 0; y < copy_h; ++y) {
                const auto* src_row = frame.pixels + static_cast<std::size_t>(y) * frame.stride;
                auto* dst_row = dst16 + static_cast<std::size_t>(y) * dst_stride;
                for (std::int32_t x = 0; x < copy_w; ++x) {
                    const std::size_t off = static_cast<std::size_t>(x) * 4u;
                    const std::uint16_t b = static_cast<std::uint16_t>(src_row[off + 0] >> 3);
                    const std::uint16_t g = static_cast<std::uint16_t>(src_row[off + 1] >> 2);
                    const std::uint16_t r = static_cast<std::uint16_t>(src_row[off + 2] >> 3);
                    dst_row[x] = static_cast<std::uint16_t>((r << 11) | (g << 5) | b);
                }
            }
        }

        ANativeWindow_unlockAndPost(native_window_);
    }

    void dispatch_touch(const TouchEvent& event) override {
        if (event.pointer_id != 0 && primary_pointer_id_ != -1 && event.pointer_id != primary_pointer_id_) {
            return;
        }
        switch (event.action) {
            case TouchAction::Down: {
                primary_pointer_id_ = event.pointer_id;
                if (callbacks_.on_mouse_move) {
                    MouseMoveEvent mv;
                    mv.position = event.position;
                    mv.modifiers = event.modifiers;
                    callbacks_.on_mouse_move(mv);
                }
                if (callbacks_.on_mouse_down) {
                    MouseDownEvent md;
                    md.button = MouseButton::Left;
                    md.position = event.position;
                    md.modifiers = event.modifiers;
                    md.click_count = 1;
                    callbacks_.on_mouse_down(md);
                }
                break;
            }
            case TouchAction::Move: {
                if (callbacks_.on_mouse_move) {
                    MouseMoveEvent mv;
                    mv.position = event.position;
                    mv.modifiers = event.modifiers;
                    callbacks_.on_mouse_move(mv);
                }
                break;
            }
            case TouchAction::Up:
            case TouchAction::Cancel: {
                primary_pointer_id_ = -1;
                if (callbacks_.on_mouse_up) {
                    MouseUpEvent mu;
                    mu.button = MouseButton::Left;
                    mu.position = event.position;
                    mu.modifiers = event.modifiers;
                    callbacks_.on_mouse_up(mu);
                }
                break;
            }
        }
    }

    void on_vsync_frame() override;
    void on_timer_fired() override {
        if (callbacks_.on_timer) {
            callbacks_.on_timer();
        }
    }

    void set_title(std::string_view title) override { title_ = std::string{title}; }
    void set_cursor(CursorStyle) override {}
    void set_ime_cursor_bounds(Bounds<Pixels> bounds) override { ime_bounds_ = bounds; }
    void set_clipboard_text(std::string_view text) override;
    std::optional<std::string> clipboard_text() const override;
    void set_callbacks(WindowCallbacks callbacks) override { callbacks_ = std::move(callbacks); }

    void set_ui_scale(float scale) override {
        const float clamped = std::clamp(scale, 0.90f, 1.50f);
        if (std::abs(clamped - ui_scale_) < 1e-4f) return;
        ui_scale_ = clamped;
        if (callbacks_.on_resize) {
            callbacks_.on_resize(content_size(), scale_factor());
        }
    }

    void request_frame() override {
        frame_requested_.store(true, std::memory_order_release);
        const auto hooks = get_host_embedder_hooks();
        if (hooks.request_vsync_frame) {
            hooks.request_vsync_frame();
        }
    }

    void schedule_timer(std::uint32_t delay_ms) override {
        const auto hooks = get_host_embedder_hooks();
        if (hooks.schedule_timer) {
            hooks.schedule_timer(delay_ms);
        }
    }

    void activate() override {
        if (!focused_) {
            focused_ = true;
            if (callbacks_.on_active_changed) {
                callbacks_.on_active_changed(true);
            }
        }
    }

    void minimize() override {}
    void toggle_maximize() override {}

    void close() override {
        if (closed_) return;
        if (callbacks_.on_should_close && !callbacks_.on_should_close()) {
            return;
        }
        closed_ = true;
        if (callbacks_.on_close) {
            callbacks_.on_close();
        }
        release_native_window();
    }

private:
    void release_native_window() noexcept {
        if (native_window_) {
            ANativeWindow_release(native_window_);
            native_window_ = nullptr;
        }
    }

    AndroidPlatform& platform_;
    ANativeWindow* native_window_ = nullptr;
    Size<Pixels> logical_size_{px(360.0f), px(640.0f)};
    ViewportMetrics metrics_{};
    float ui_scale_ = 1.0f;
    std::string title_;
    Bounds<Pixels> ime_bounds_{};
    WindowCallbacks callbacks_{};
    std::atomic<bool> frame_requested_{false};
    std::int32_t primary_pointer_id_ = -1;
    bool focused_ = true;
    bool closed_ = false;
};

class AndroidPlatform final : public Platform {
public:
    std::unique_ptr<PlatformWindow> open_window(const WindowOptions& options) override {
        return std::make_unique<AndroidWindow>(*this, options);
    }

    WindowAppearance appearance() const noexcept override { return appearance_; }
    bool animations_enabled() const noexcept override { return true; }

    void set_clipboard_text(std::string_view text) override {
        const auto hooks = get_host_embedder_hooks();
        if (hooks.set_clipboard) {
            hooks.set_clipboard(text);
            return;
        }
        std::lock_guard lock(clipboard_mutex_);
        clipboard_ = std::string{text};
    }

    std::optional<std::string> clipboard_text() const override {
        const auto hooks = get_host_embedder_hooks();
        if (hooks.get_clipboard) {
            return hooks.get_clipboard();
        }
        std::lock_guard lock(clipboard_mutex_);
        return clipboard_;
    }

    std::vector<std::string> prompt_for_paths(const PathPromptOptions&) override { return {}; }
    std::optional<std::string> prompt_for_new_path(const SavePathPromptOptions&) override { return std::nullopt; }

    void run() override {
        running_.store(true, std::memory_order_release);
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(queue_mutex_);
                queue_cv_.wait(lock, [this] { return !running_.load(std::memory_order_acquire) || !tasks_.empty(); });
                if (!running_.load(std::memory_order_acquire) && tasks_.empty()) {
                    break;
                }
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            if (task) task();
        }
    }

    void quit() override {
        running_.store(false, std::memory_order_release);
        queue_cv_.notify_all();
    }

    void post_to_foreground(std::function<void()> task) override {
        if (!task) return;
        const auto hooks = get_host_embedder_hooks();
        if (hooks.post_to_main_thread) {
            hooks.post_to_main_thread(std::move(task));
            return;
        }
        {
            std::lock_guard lock(queue_mutex_);
            tasks_.push_back(std::move(task));
        }
        queue_cv_.notify_one();
    }

    void drain_foreground_tasks() {
        std::deque<std::function<void()>> pending;
        {
            std::lock_guard lock(queue_mutex_);
            pending.swap(tasks_);
        }
        for (auto& task : pending) {
            if (task) task();
        }
    }

private:
    WindowAppearance appearance_ = WindowAppearance::Dark;
    mutable std::mutex clipboard_mutex_;
    std::optional<std::string> clipboard_;
    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    std::deque<std::function<void()>> tasks_;
    std::atomic<bool> running_{false};
};

AndroidWindow::AndroidWindow(AndroidPlatform& platform, const WindowOptions& options)
    : PlatformWindow(options.renderer),
      platform_(platform),
      logical_size_(options.size),
      ui_scale_(std::clamp(options.ui_scale, 0.90f, 1.50f)),
      title_(options.title) {
    metrics_.device_pixel_ratio = 1.0f;
    metrics_.physical_size = {
        DevicePixels{std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(logical_size_.width.value * ui_scale_)))},
        DevicePixels{std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(logical_size_.height.value * ui_scale_)))},
    };
}

void AndroidWindow::on_vsync_frame() {
    platform_.drain_foreground_tasks();
    if (callbacks_.on_timer) {
        callbacks_.on_timer();
    }
    if (frame_requested_.exchange(false, std::memory_order_acq_rel) && callbacks_.on_request_frame) {
        callbacks_.on_request_frame();
    }
}

void AndroidWindow::set_clipboard_text(std::string_view text) {
    platform_.set_clipboard_text(text);
}

std::optional<std::string> AndroidWindow::clipboard_text() const {
    return platform_.clipboard_text();
}

} // namespace

std::unique_ptr<Platform> create_platform() {
    return std::make_unique<AndroidPlatform>();
}

} // namespace cgui
