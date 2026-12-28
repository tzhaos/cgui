export module cgui:platform;

import std;

import :geometry;

export namespace cgui {

enum class MouseButton : std::uint8_t {
    Left,
    Right,
    Middle,
    Back,
    Forward,
};

struct Modifiers {
    bool shift = false;
    bool control = false;
    bool alt = false;
    bool platform = false; // Win / Cmd

    constexpr bool operator==(const Modifiers&) const noexcept = default;
};

enum class CursorStyle : std::uint8_t {
    Arrow,
    IBeam,
    PointingHand,
    ResizeLeftRight,
    ResizeUpDown,
    ResizeNwSe,
    ResizeNeSw,
    Move,
    NotAllowed,
};

enum class HitTestArea : std::uint8_t {
    Client,
    Caption,
    MinimizeButton,
    MaximizeButton,
    CloseButton,
};

struct MouseMoveEvent {
    Point<Pixels> position{};
    Modifiers modifiers{};
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct MouseDownEvent {
    MouseButton button = MouseButton::Left;
    Point<Pixels> position{};
    Modifiers modifiers{};
    std::uint32_t click_count = 1;
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct MouseUpEvent {
    MouseButton button = MouseButton::Left;
    Point<Pixels> position{};
    Modifiers modifiers{};
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct ClickEvent {
    MouseButton button = MouseButton::Left;
    Point<Pixels> position{};
    Modifiers modifiers{};
    std::uint32_t click_count = 1;
    Bounds<Pixels> target_bounds{};
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct ScrollWheelEvent {
    Point<Pixels> position{};
    Point<Pixels> delta{};
    Modifiers modifiers{};
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct KeyDownEvent {
    std::string key;
    std::string text;
    std::uint32_t key_code = 0;
    Modifiers modifiers{};
    bool is_repeat = false;
    mutable bool propagation_stopped = false;

    void stop_propagation() const noexcept { propagation_stopped = true; }
};

struct KeyUpEvent {
    std::string key;
    std::uint32_t key_code = 0;
    Modifiers modifiers{};
};

enum class ImeEventKind : std::uint8_t {
    CompositionUpdate,
    CompositionCommit,
    CompositionEnd,
};

struct ImeEvent {
    ImeEventKind kind = ImeEventKind::CompositionUpdate;
    std::string text;
};

enum class WindowAppearance : std::uint8_t {
    Dark,
    Light,
};

enum class RendererBackend : std::uint8_t { Auto, Vulkan, D3D11, D3D12, OpenGL, Cpu };

struct BgraFrame {
    Size<DevicePixels> size{};
    std::uint32_t stride = 0;
    const std::uint8_t* pixels = nullptr;
    std::optional<Bounds<DevicePixels>> damage;
};

struct SafeArea {
    Pixels top = px(0.0f);
    Pixels right = px(0.0f);
    Pixels bottom = px(0.0f);
    Pixels left = px(0.0f);

    constexpr bool operator==(const SafeArea&) const noexcept = default;
};

struct ViewportMetrics {
    Size<DevicePixels> physical_size{};
    float device_pixel_ratio = 1.0f;
    SafeArea safe_area{};

    constexpr bool operator==(const ViewportMetrics&) const noexcept = default;
};

enum class TouchAction : std::uint8_t {
    Down,
    Move,
    Up,
    Cancel,
};

struct TouchEvent {
    std::int32_t pointer_id = 0;
    TouchAction action = TouchAction::Down;
    Point<Pixels> position{};
    Modifiers modifiers{};
};

struct HostEmbedderHooks {
    std::function<void()> request_vsync_frame;
    std::function<void(std::uint32_t delay_ms)> schedule_timer;
    std::function<void(std::function<void()>)> post_to_main_thread;
    std::function<void(std::string_view)> set_clipboard;
    std::function<std::optional<std::string>()> get_clipboard;
};

} // namespace cgui

namespace cgui::detail {

inline std::mutex& host_hooks_mutex() {
    static std::mutex m;
    return m;
}

inline HostEmbedderHooks& host_hooks_storage() {
    static HostEmbedderHooks hooks;
    return hooks;
}

} // namespace cgui::detail

export namespace cgui {

inline void set_host_embedder_hooks(HostEmbedderHooks hooks) {
    std::lock_guard lock(detail::host_hooks_mutex());
    detail::host_hooks_storage() = std::move(hooks);
}

inline HostEmbedderHooks get_host_embedder_hooks() {
    std::lock_guard lock(detail::host_hooks_mutex());
    return detail::host_hooks_storage();
}

struct WindowOptions {
    std::string title = "cgui";
    Size<Pixels> size{px(1024.0f), px(680.0f)};
    Size<Pixels> min_size{px(320.0f), px(240.0f)};
    bool borderless = true;
    bool resizable = true;
    bool visible = true;
    bool center = true;
    // Application UI zoom applied at window creation (keeps logical content size while
    // scaling physical pixels uniformly).
    float ui_scale = 1.0f;
    std::string window_class_name;
    std::uint16_t icon_resource_id = 0;
    std::string app_user_model_id;
    RendererBackend renderer = RendererBackend::Auto;
};

struct FileDialogFilter {
    std::string name;
    std::string spec;
};

struct PathPromptOptions {
    std::string title;
    std::string initial_directory;
    bool files = true;
    bool directories = false;
    bool multiple = false;
    std::vector<FileDialogFilter> filters;
    void* owner_hwnd = nullptr;
};

struct SavePathPromptOptions {
    std::string title;
    std::string initial_directory;
    std::string default_filename;
    std::string default_extension;
    std::vector<FileDialogFilter> filters;
    void* owner_hwnd = nullptr;
};

struct WindowCallbacks {
    std::function<void()> on_request_frame;
    std::function<void()> on_timer;
    std::function<void(Size<Pixels>, float)> on_resize;
    std::function<void(bool)> on_active_changed;
    std::function<bool()> on_should_close;
    std::function<void()> on_close;
    std::function<bool(std::uintptr_t, const void*, std::size_t)> on_copy_data;
    std::function<void(const MouseMoveEvent&)> on_mouse_move;
    std::function<void(const MouseDownEvent&)> on_mouse_down;
    std::function<void(const MouseUpEvent&)> on_mouse_up;
    std::function<void(const ScrollWheelEvent&)> on_scroll_wheel;
    std::function<void(const KeyDownEvent&)> on_key_down;
    std::function<void(const KeyUpEvent&)> on_key_up;
    std::function<void(const ImeEvent&)> on_ime;
    std::function<HitTestArea(Point<Pixels>)> on_hit_test;
};

class PlatformWindow {
public:
    explicit PlatformWindow(RendererBackend renderer = RendererBackend::Auto) : renderer_(renderer) {}
    virtual ~PlatformWindow() = default;

    RendererBackend renderer_preference() const noexcept { return renderer_; }
    void set_renderer_preference(RendererBackend renderer) noexcept { renderer_ = renderer; }
    virtual void present_cpu_frame(BgraFrame) {}
    virtual void reset_cpu_surface() {}

    virtual void* native_handle() const noexcept = 0;
    virtual Size<Pixels> content_size() const noexcept = 0;
    virtual Size<DevicePixels> drawable_size() const noexcept = 0;
    virtual float scale_factor() const noexcept = 0;
    virtual bool is_maximized() const noexcept = 0;
    virtual bool is_focused() const noexcept = 0;
    virtual bool is_in_live_resize() const noexcept { return false; }
    virtual SafeArea safe_area() const noexcept { return {}; }
    virtual void set_native_surface(void* native_surface, ViewportMetrics metrics) {
        (void)native_surface;
        (void)metrics;
    }
    virtual void dispatch_touch(const TouchEvent& event) { (void)event; }
    virtual void on_vsync_frame() {}
    virtual void on_timer_fired() {}

    virtual void set_title(std::string_view title) = 0;
    virtual void set_cursor(CursorStyle style) = 0;
    virtual void set_ime_cursor_bounds(Bounds<Pixels> bounds) = 0;
    virtual void set_clipboard_text(std::string_view text) = 0;
    virtual std::optional<std::string> clipboard_text() const = 0;
    virtual void set_callbacks(WindowCallbacks callbacks) = 0;

    // Application-level UI zoom (0.90..1.50). Multiplies the effective DPI scale so every
    // layout length, font metric, hit box and rendered primitive scales uniformly.
    virtual void set_ui_scale(float scale) { (void)scale; }

    virtual void request_frame() = 0;
    virtual void schedule_timer(std::uint32_t delay_ms) = 0;
    virtual void activate() = 0;
    virtual void minimize() = 0;
    virtual void toggle_maximize() = 0;
    virtual void close() = 0;

private:
    RendererBackend renderer_;
};

class Platform {
public:
    virtual ~Platform() = default;

    virtual std::unique_ptr<PlatformWindow> open_window(const WindowOptions& options) = 0;
    virtual WindowAppearance appearance() const noexcept = 0;
    virtual bool animations_enabled() const noexcept { return true; }
    virtual void set_clipboard_text(std::string_view text) = 0;
    virtual std::optional<std::string> clipboard_text() const = 0;
    virtual std::vector<std::string> prompt_for_paths(const PathPromptOptions& options) = 0;
    virtual std::optional<std::string> prompt_for_new_path(const SavePathPromptOptions& options) = 0;
    virtual void run() = 0;
    virtual void quit() = 0;
    virtual void post_to_foreground(std::function<void()> task) = 0;
};

std::unique_ptr<Platform> create_platform();

} // namespace cgui
