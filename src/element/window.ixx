export module cgui:window;

import std;

import :geometry;
import :color;
import :arena;
import :slot_map;
import :app;
import :frame;
import :platform;
import :style;
import :layout;
import :atlas;
import :text;
import :hitbox;
import :focus;
import :scene;
import :element;
import :renderer;

export namespace cgui {

class Window;

template <typename V>
concept RenderableView = requires(V& view, Window& window, Context<V>& cx) {
    { view.render(window, cx) } -> IntoElement;
};

class Window {
    using FrameRequest = detail::FrameRequest;

public:
    using RootRenderFn = std::function<AnyElement(Window&)>;

    Window(std::unique_ptr<PlatformWindow> platform_window, App& app)
        : platform_window_(std::move(platform_window)),
          renderer_(create_renderer(*platform_window_)),
          text_system_(create_text_system()),
          app_(app),
          window_active_(platform_window_->is_focused()) {
        input_.focus_tree = &focus_tree_;
        input_.scroll_target = std::make_shared<FrameInput::ScrollTarget>();
        input_.scroll_target->refresh = [this] { refresh(); };
        render_inputs_ = app_.dependencies_.watch([this](FrameRequest reason) { request(reason); });
        install_callbacks();
    }

    ~Window() = default;

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] App& app() noexcept { return app_; }

    ElementStateStore& element_states() noexcept { return state_store_; }

    template <typename S, typename Fn>
    decltype(auto) with_element_state(ElementId id, Fn&& fn) {
        return state_store_.with_state<S>(id, std::forward<Fn>(fn));
    }

    FocusTree& focus_tree() noexcept { return focus_tree_; }
    void set_focus_trap(FocusHandle handle) noexcept { focus_tree_.set_focus_trap(handle); }
    Keymap& keymap() noexcept { return keymap_; }
    FocusHandle create_focus_handle() noexcept { return focus_tree_.create_handle(); }
    void focus(FocusHandle handle, bool visible = false) {
        focus_tree_.focus(handle, visible);
        refresh();
    }

    template <RenderableView V>
    void set_root_view(Entity<V> view) {
        set_root_render([view](Window&) -> AnyElement { return into_any_element(view); });
    }

    PlatformWindow& platform_window() noexcept { return *platform_window_; }
    const PlatformWindow& platform_window() const noexcept { return *platform_window_; }
    TextSystem& text_system() noexcept { return *text_system_; }
    const TextSystem& text_system() const noexcept { return *text_system_; }
    RendererBackend renderer_backend() const noexcept {
        return renderer_ ? renderer_->backend() : platform_window_->renderer_preference();
    }
    RendererBackend renderer_preference() const noexcept { return platform_window_->renderer_preference(); }
    std::string_view renderer_fallback_reason() const noexcept {
        return renderer_ ? renderer_->fallback_reason() : std::string_view{};
    }
    bool set_renderer_backend(RendererBackend backend) {
        if (platform_window_->renderer_preference() == backend && renderer_) {
            return backend == RendererBackend::Automatic || renderer_->backend() == backend;
        }
        platform_window_->set_renderer_preference(backend);
        renderer_.reset();
        if (backend != RendererBackend::Cpu) {
            platform_window_->reset_cpu_surface();
        }
        renderer_ = create_renderer(*platform_window_);
        refresh();
        return renderer_ && (backend == RendererBackend::Automatic || renderer_->backend() == backend);
    }
    bool read_frame(const FrameReader& reader) { return renderer_ && renderer_->read_frame(reader); }
    void* native_gpu_device() const noexcept { return renderer_ ? renderer_->native_device() : nullptr; }
    void* native_gpu_context() const noexcept { return renderer_ ? renderer_->native_device_context() : nullptr; }

    bool is_window_active() const noexcept { return window_active_; }
    void set_clipboard_text(std::string_view text) { platform_window_->set_clipboard_text(text); }
    std::optional<std::string> clipboard_text() const { return platform_window_->clipboard_text(); }

    void activate() { platform_window_->activate(); }
    void minimize() { platform_window_->minimize(); }
    void toggle_maximize() { platform_window_->toggle_maximize(); }
    void close() { platform_window_->close(); }

    std::vector<std::string> prompt_for_paths(PathPromptOptions options) {
        if (!options.owner_hwnd) {
            options.owner_hwnd = platform_window_->native_handle();
        }
        return app_.prompt_for_paths(options);
    }

    std::optional<std::string> prompt_for_new_path(SavePathPromptOptions options) {
        if (!options.owner_hwnd) {
            options.owner_hwnd = platform_window_->native_handle();
        }
        return app_.prompt_for_new_path(options);
    }

    std::chrono::steady_clock::time_point current_frame_time() const noexcept {
        return std::chrono::steady_clock::now();
    }

    // A service deadline runs on the UI thread without invalidating the view.
    void schedule_at(std::chrono::steady_clock::time_point deadline, std::function<void()> task) {
        callbacks_.push_back({deadline, std::move(task)});
        update_timer();
    }

    // Views declare their next structural update during render. Paint-only frames preserve it.
    void request_render_at(std::chrono::steady_clock::time_point deadline) noexcept {
        if (!render_deadline_ || deadline < *render_deadline_) render_deadline_ = deadline;
    }

    Size<Pixels> viewport_size() const noexcept { return platform_window_->content_size(); }
    float scale_factor() const noexcept { return platform_window_->scale_factor(); }
    Pixels rem_size() const noexcept { return rem_size_; }

    void set_rem_size(Pixels rem) noexcept {
        if (rem_size_ == rem) return;
        rem_size_ = rem;
        refresh();
    }

    void set_tooltip_delay(std::chrono::milliseconds delay) noexcept { input_.tooltip_delay = delay; }
    std::chrono::milliseconds tooltip_delay() const noexcept { return input_.tooltip_delay; }

    void set_clear_color(Rgba color) noexcept { clear_color_ = color; }

    void set_root_render(RootRenderFn fn) {
        root_render_ = std::move(fn);
        refresh();
    }

    void set_on_should_close(std::function<bool()> fn) { on_should_close_ = std::move(fn); }
    void set_on_close(std::function<void()> fn) { on_close_ = std::move(fn); }
    void set_on_copy_data(std::function<bool(std::uintptr_t, const void*, std::size_t)> fn) {
        on_copy_data_ = std::move(fn);
    }
    void set_on_hit_test(std::function<HitTestArea(Point<Pixels>)> fn) { on_hit_test_ = std::move(fn); }

    HitTestResult hit_test(Point<Pixels> point) const { return input_.hitboxes.hit_test(point); }

    bool is_client_interactive_at(Point<Pixels> point) const {
        const auto hit = input_.hitboxes.hit_test(point);
        if (hit.cursor.has_value()) {
            return true;
        }
        const auto& items = input_.hitboxes.items();
        for (const HitboxId hid : hit.hit_ids) {
            if (hid.valid() && hid.value <= items.size()) {
                const auto& hb = items[hid.value - 1];
                if (hb.opaque || hb.z_order > 0) {
                    return true;
                }
            }
            for (const auto& mu : input_.mouse_up_listeners) {
                if (mu.hitbox == hid) {
                    return true;
                }
            }
        }
        return false;
    }
    void set_on_mouse_down(std::function<void(const MouseDownEvent&)> fn) { on_mouse_down_ = std::move(fn); }
    void set_on_key_down(std::function<void(const KeyDownEvent&)> fn) { on_key_down_ = std::move(fn); }
    void set_on_ime(std::function<void(const ImeEvent&)> fn) { on_ime_ = std::move(fn); }
    void set_ime_cursor_bounds(Bounds<Pixels> bounds) { platform_window_->set_ime_cursor_bounds(bounds); }
    void set_on_frame_presented(std::function<void(std::uint64_t, const RenderStats&)> fn) {
        on_frame_presented_ = std::move(fn);
    }

    void refresh() { request(FrameRequest::Render); }
    void repaint() { request(FrameRequest::Paint); }

    void draw_frame() {
        if (scheduler_.drawing()) {
            refresh();
            return;
        }
        const auto requested = scheduler_.begin();
        struct EndFrame {
            Window& window;
            ~EndFrame() {
                if (window.scheduler_.finish()) window.platform_window_->request_frame();
            }
        } end_frame{*this};

        const float scale = platform_window_->scale_factor();
        const auto vp = platform_window_->content_size();
        const bool paint_only = requested == FrameRequest::Paint && can_repaint_ &&
                                (!render_deadline_ || *render_deadline_ > current_frame_time()) &&
                                scale == prepared_scale_ && vp == prepared_size_;
        can_repaint_ = false;
        scene_.clear();
        if (!paint_only) {
            render_deadline_.reset();
            prepared_root_ = {};
            input_.clear();
            layout_.clear();
            arena_.reset();
            atlas_.begin_frame();
            focus_tree_.begin_frame();
            state_store_.begin_frame();
            layout_.set_rem_size(rem_size_);
            layout_.set_scale_factor(scale);
            prepared_size_ = vp;
            prepared_scale_ = scale;
        }

        {
            auto& dependencies = app_.dependencies_;
            ScopedFrameArena scope(arena_);
            FrameContext cx(
                arena_,
                layout_,
                scene_,
                vp,
                scale,
                rem_size_,
                &atlas_,
                text_system_.get(),
                &input_,
                *this,
                app_,
                state_store_,
                current_frame_time());
            if (!paint_only) {
                detail::FrameDependencies::Recording structure(dependencies, render_inputs_->structure);
                if (root_render_) {
                    prepared_root_ = root_render_(*this);
                    prepared_root_.prepare(cx);
                }
            }
            {
                detail::FrameDependencies::Recording paint(dependencies, render_inputs_->paint);
                cx.invalidate_paint_hit_cache();
                prepared_root_.paint(cx);
                cx.paint_deferred();
            }
            if (paint_only) ++paint_only_count_;
            arm_timer(cx);
            can_repaint_ = prepared_root_.valid() && !cx.needs_animation_frame() && !cx.has_deferred_draws() &&
                           !input_.active_tooltip_element.valid() && !input_.is_dragging() && !input_.has_active_typed_drag() &&
                           (!paint_only || arena_.bytes_used() == last_arena_bytes_);
        }

        if (!paint_only) input_.index_listeners();

        // Sync IME candidate window bounds from focused TextInputHandler if present.
        if (const FocusHandle fh = focus_tree_.focused(); !paint_only && fh.valid()) {
            for (const auto& entry : input_.input_handlers) {
                if (entry.focus_handle == fh && entry.handler) {
                    if (const auto bounds = entry.handler->caret_bounds(*this, app_)) {
                        platform_window_->set_ime_cursor_bounds(*bounds);
                    }
                    break;
                }
            }
        }

        if (!paint_only && !input_.is_dragging() && !input_.has_active_typed_drag()) {
            const auto hit = input_.hitboxes.hit_test(input_.mouse_position);
            last_hit_ids_ = hit.hit_ids;
            if (update_hover(hit)) refresh();
        }
        if (!paint_only) state_store_.end_frame();
        last_layout_ = paint_only ? LayoutStats{} : layout_.stats();
        last_arena_bytes_ = arena_.bytes_used();
        scene_.finish();
        if (!renderer_) return;
        renderer_->draw(scene_, &atlas_, clear_color_);
        ++frame_count_;

        if (on_frame_presented_) {
            on_frame_presented_(frame_count_, renderer_->last_stats());
        }
    }

    void dispatch_mouse_move(const MouseMoveEvent& ev) {
        ev.propagation_stopped = false;
        input_.mouse_position = ev.position;

        if (input_.active_drag_handler) {
            const CursorStyle desired = input_.active_drag_cursor.value_or(CursorStyle::Arrow);
            if (!last_cursor_.has_value() || *last_cursor_ != desired) {
                last_cursor_ = desired;
                platform_window_->set_cursor(desired);
            }
            auto handler = input_.active_drag_handler;
            handler(ev, input_.active_drag_bounds, *this, app_);
            refresh();
            return;
        }

        if (input_.pending_typed_drag.has_value() && !input_.active_typed_drag.has_value()) {
            const float dx = ev.position.x.value - input_.pending_typed_drag->start_position.x.value;
            const float dy = ev.position.y.value - input_.pending_typed_drag->start_position.y.value;
            if (std::hypot(dx, dy) >= 4.0f) {
                input_.active_typed_drag = std::move(input_.pending_typed_drag);
                input_.pending_typed_drag.reset();
                input_.active_element_id = {};
                input_.pressed_hitbox_id = {};
            }
        }

        if (input_.active_typed_drag.has_value()) {
            input_.active_typed_drag->current_position = ev.position;
            const auto hit = input_.hitboxes.hit_test(ev.position);
            bool valid_drop = false;
            for (const HitboxId hid : hit.hit_ids) {
                if (input_.can_drop_on(hid, ev.position, *this, app_)) {
                    valid_drop = true;
                    break;
                }
            }
            const CursorStyle desired = valid_drop ? CursorStyle::Move : CursorStyle::NotAllowed;
            if (!last_cursor_.has_value() || *last_cursor_ != desired) {
                last_cursor_ = desired;
                platform_window_->set_cursor(desired);
            }
            last_hit_ids_ = hit.hit_ids;
            refresh();
            return;
        }

        const auto hit = input_.hitboxes.hit_test(ev.position);
        dispatch_pointer(ev, hit, input_.mouse_move_listeners);
        if (hit.hit_ids == last_hit_ids_) return;
        last_hit_ids_ = hit.hit_ids;
        const bool hover_changed = update_hover(hit);
        const bool tooltip = std::ranges::any_of(hit.hit_ids, [&](HitboxId id) {
            return !FrameInput::for_hitbox(input_.tooltips, id).empty();
        });
        if (hover_changed || tooltip || input_.left_mouse_down) refresh();
        else repaint();
    }

    void dispatch_mouse_down(const MouseDownEvent& ev) {
        ev.propagation_stopped = false;
        input_.mouse_position = ev.position;
        input_.focus_claimed_this_click = false;
        input_.click_target_claimed = false;
        if (ev.button == MouseButton::Left) {
            input_.left_mouse_down = true;
            input_.active_element_id = {};
            input_.pressed_hitbox_id = {};
            input_.pressed_click_count = ev.click_count;
            input_.end_drag();
            input_.end_typed_drag();
        }

        const auto hit = input_.hitboxes.hit_test(ev.position);
        last_hit_ids_ = hit.hit_ids;

        // 1. Dismiss / outside listeners (`on_mouse_down_out`).
        const auto out_listeners = input_.mouse_down_out_listeners;
        for (const auto& out_l : out_listeners) {
            if (!hit.contains(out_l.hitbox) && out_l.handler) {
                out_l.handler(ev, *this, app_);
                if (ev.propagation_stopped) {
                    refresh();
                    return;
                }
            }
        }

        dispatch_pointer(ev, hit, input_.mouse_down_listeners);
        if (!ev.propagation_stopped && on_mouse_down_) {
            on_mouse_down_(ev);
        }
        refresh();
    }

    void dispatch_mouse_up(const MouseUpEvent& ev) {
        ev.propagation_stopped = false;
        input_.mouse_position = ev.position;
        if (ev.button == MouseButton::Left) {
            input_.left_mouse_down = false;
        }

        const auto hit = input_.hitboxes.hit_test(ev.position);
        last_hit_ids_ = hit.hit_ids;

        if (ev.button == MouseButton::Left) {
            input_.pending_typed_drag.reset();
            if (input_.active_typed_drag.has_value()) {
                TypedDragSession session = std::move(*input_.active_typed_drag);
                input_.active_typed_drag.reset();
                const auto drop_targets = input_.drop_targets;
                for (const HitboxId hid : hit.hit_ids) {
                    bool dropped = false;
                    for (const auto& dt : drop_targets) {
                        if (dt.hitbox == hid && dt.payload_type == session.payload_type &&
                            (!dt.can_drop || dt.can_drop(session.payload, ev.position, *this, app_))) {
                            if (dt.on_drop) {
                                dt.on_drop(session.payload, ev.position, *this, app_);
                            }
                            dropped = true;
                            break;
                        }
                    }
                    if (dropped) {
                        break;
                    }
                }
                input_.active_element_id = {};
                input_.pressed_hitbox_id = {};
                input_.end_drag();
                refresh();
                return;
            }
        }

        dispatch_pointer(ev, hit, input_.mouse_up_listeners);
        if (ev.button == MouseButton::Left) {
            input_.active_element_id = {};
            input_.pressed_hitbox_id = {};
            input_.end_drag();
        }
        refresh();
    }

    void dispatch_scroll_wheel(const ScrollWheelEvent& ev) {
        ev.propagation_stopped = false;
        input_.mouse_position = ev.position;
        const auto hit = input_.hitboxes.hit_test(ev.position);
        dispatch_pointer(ev, hit, input_.scroll_listeners);
    }

    void dispatch_key_down(const KeyDownEvent& ev) {
        ev.propagation_stopped = false;
        const auto chain = focus_tree_.active_bubble_chain();
        KeyContext ctx;
        for (const auto fh : chain) {
            if (const auto it = input_.focus_contexts.find(fh); it != input_.focus_contexts.end()) {
                for (const auto& tag : it->second) {
                    ctx.add(tag);
                }
            }
        }

        const KeyStroke stroke = KeyStroke::from_event(ev);
        if (const auto action_type = keymap_.match(stroke, ctx)) {
            const auto handlers = input_.action_handlers;
            for (const auto fh : chain) {
                for (const auto& entry : handlers) {
                    if (entry.focus_handle == fh && entry.action_type == *action_type && entry.invoke &&
                        entry.invoke(*this, app_)) {
                        refresh();
                        return;
                    }
                }
            }
        }

        // 2. Focused TextInputHandler (`EntityInputHandler` protocol).
        const FocusHandle focused_fh = focus_tree_.focused();
        if (focused_fh.valid()) {
            const auto input_handlers = input_.input_handlers;
            for (const auto& entry : input_handlers) {
                if (entry.focus_handle == focused_fh && entry.handler) {
                    const bool is_tab_nav =
                        (stroke.key == "tab" && !ev.modifiers.control && !ev.modifiers.alt && !ev.modifiers.platform);
                    if (!is_tab_nav || entry.handler->accepts_tab()) {
                        if (entry.handler->handle_key_down(ev, *this, app_)) {
                            refresh();
                            return;
                        }
                    }
                    break;
                }
            }
        }

        // 3. Keyboard Tab / Shift+Tab focus ring traversal (scoped to an active modal focus trap).
        if (stroke.key == "tab" && !ev.modifiers.control && !ev.modifiers.alt && !ev.modifiers.platform) {
            const bool moved = ev.modifiers.shift ? focus_tree_.focus_prev() : focus_tree_.focus_next();
            if (moved) {
                refresh();
                return;
            }
            if (focus_tree_.focus_trap().valid()) {
                focus_tree_.focus(focus_tree_.focus_trap(), true);
                refresh();
                return;
            }
        }

        if (on_key_down_) {
            on_key_down_(ev);
        }
    }

    void dispatch_ime(const ImeEvent& ev) {
        const FocusHandle focused_fh = focus_tree_.focused();
        if (focused_fh.valid()) {
            const auto input_handlers = input_.input_handlers;
            for (const auto& entry : input_handlers) {
                if (entry.focus_handle == focused_fh && entry.handler) {
                    entry.handler->handle_ime(ev, *this, app_);
                    refresh();
                    return;
                }
            }
        }
        if (on_ime_) {
            on_ime_(ev);
            refresh();
        }
    }

    bool is_dirty() const noexcept { return scheduler_.dirty(); }
    std::uint64_t paint_only_count() const noexcept { return paint_only_count_; }
    std::uint64_t frame_count() const noexcept { return frame_count_; }
    std::size_t last_arena_bytes() const noexcept { return last_arena_bytes_; }
    LayoutStats layout_stats() const noexcept { return last_layout_; }
    RenderStats last_stats() const noexcept { return renderer_ ? renderer_->last_stats() : RenderStats{}; }

private:
    void arm_timer(const FrameContext& frame) {
        auto delay = frame.render_delay();
        if (render_deadline_) {
            const auto until = std::chrono::ceil<std::chrono::milliseconds>(*render_deadline_ - frame.frame_time());
            if (!delay || until < *delay) delay = until;
        }
        if (frame.needs_animation_frame() && (!delay || *delay > std::chrono::milliseconds(16))) {
            delay = std::chrono::milliseconds(16);
        }
        auto reason = FrameRequest::Render;
        if (const auto paint = frame.repaint_delay(); paint && (!delay || *paint < *delay)) {
            reason = FrameRequest::Paint;
            delay = paint;
        }
        timer_request_ = delay ? reason : FrameRequest::Idle;
        if (delay) frame_due_ = frame.frame_time() + *delay;
        update_timer();
    }

    void update_timer() {
        auto due = timer_request_ == FrameRequest::Idle ? Clock::time_point::max() : frame_due_;
        for (const auto& item : callbacks_) due = std::min(due, item.deadline);
        if (due == armed_due_) return;
        armed_due_ = due;
        if (due == Clock::time_point::max()) {
            platform_window_->schedule_timer(0);
            return;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(due - current_frame_time());
        platform_window_->schedule_timer(static_cast<std::uint32_t>(std::max<std::int64_t>(1, remaining.count())));
    }

    void run_due_tasks() {
        armed_due_ = Clock::time_point::max();
        const auto now = current_frame_time();
        if (timer_request_ != FrameRequest::Idle && frame_due_ <= now) {
            request(std::exchange(timer_request_, FrameRequest::Idle));
        }
        // Callbacks may schedule more work or open a modal message loop.
        std::vector<std::function<void()>> ready;
        std::erase_if(callbacks_, [&](ScheduledTask& item) {
            if (item.deadline > now) return false;
            ready.push_back(std::move(item.run));
            return true;
        });
        update_timer();
        for (auto& run : ready) run();
    }

    void request(FrameRequest reason) {
        if (scheduler_.request(reason)) platform_window_->request_frame();
    }

    template <typename Event, typename Listener>
    void dispatch_pointer(const Event& event, const HitTestResult& hit, const std::vector<Listener>& entries) {
        if (entries.empty()) return;
        std::vector<Listener> handlers;
        auto collect = [&](HitboxId id, DispatchPhase phase) {
            for (const auto& listener : FrameInput::for_hitbox(entries, id)) {
                if (listener.phase == phase && listener.handler) handlers.push_back(listener);
            }
        };
        for (auto iter = hit.hit_ids.rbegin(); iter != hit.hit_ids.rend(); ++iter) collect(*iter, DispatchPhase::Capture);
        for (auto id : hit.hit_ids) collect(id, DispatchPhase::Bubble);
        for (const auto& listener : handlers) {
            listener.handler(event, *this, app_);
            if (event.propagation_stopped) break;
        }
    }

    bool update_hover(const HitTestResult& hit) {
        const auto cursor = hit.cursor.value_or(CursorStyle::Arrow);
        if (last_cursor_ != cursor) {
            last_cursor_ = cursor;
            platform_window_->set_cursor(cursor);
        }
        if (hovered_.empty() && input_.hover_listeners.empty()) return false;
        std::vector<HoverListener> next;
        for (auto iter = hit.hit_ids.rbegin(); iter != hit.hit_ids.rend(); ++iter) {
            const auto entries = FrameInput::for_hitbox(input_.hover_listeners, *iter);
            next.insert(next.end(), entries.begin(), entries.end());
        }
        const auto contains = [](const auto& entries, ElementId element_id) {
            return std::ranges::any_of(entries, [element_id](const auto& entry) { return entry.element_id == element_id; });
        };
        bool changed = false;
        auto previous = std::exchange(hovered_, next);
        for (const auto& entry : previous) {
            if (!contains(next, entry.element_id)) {
                changed = true;
                if (entry.handler) entry.handler(false, *this, app_);
            }
        }
        for (const auto& entry : next) {
            if (!contains(previous, entry.element_id)) {
                changed = true;
                if (entry.handler) entry.handler(true, *this, app_);
            }
        }
        return changed;
    }

    void install_callbacks() {
        WindowCallbacks cb;
        cb.on_request_frame = [this]() {
            if (!renderer_) return;
            if (is_dirty() || frame_count_ == 0) {
                draw_frame();
            } else if (renderer_->backend() == RendererBackend::Cpu) {
                renderer_->read_frame([this](BgraFrame frame) {
                    platform_window_->present_cpu_frame(frame);
                    return true;
                });
            }
        };
        cb.on_timer = [this] { run_due_tasks(); };
        cb.on_resize = [this](Size<Pixels>, float) {
            if (!renderer_) return;
            renderer_->resize(platform_window_->drawable_size());
            refresh();
        };
        cb.on_active_changed = [this](bool active) {
            if (window_active_ != active) {
                window_active_ = active;
                refresh();
            }
        };
        cb.on_hit_test = [this](Point<Pixels> p) -> HitTestArea {
            if (on_hit_test_) {
                return on_hit_test_(p);
            }
            return HitTestArea::Client;
        };
        cb.on_mouse_move = [this](const MouseMoveEvent& ev) { dispatch_mouse_move(ev); };
        cb.on_mouse_down = [this](const MouseDownEvent& ev) { dispatch_mouse_down(ev); };
        cb.on_mouse_up = [this](const MouseUpEvent& ev) { dispatch_mouse_up(ev); };
        cb.on_scroll_wheel = [this](const ScrollWheelEvent& ev) { dispatch_scroll_wheel(ev); };
        cb.on_key_down = [this](const KeyDownEvent& ev) { dispatch_key_down(ev); };
        cb.on_ime = [this](const ImeEvent& ev) { dispatch_ime(ev); };
        cb.on_should_close = [this]() -> bool {
            if (on_should_close_) {
                return on_should_close_();
            }
            return true;
        };
        cb.on_copy_data = [this](std::uintptr_t id, const void* ptr, std::size_t bytes) -> bool {
            if (on_copy_data_) {
                return on_copy_data_(id, ptr, bytes);
            }
            return false;
        };
        cb.on_close = [this]() {
            // Release GPU swapchains/surfaces while the native HWND is still alive during WM_DESTROY.
            renderer_.reset();
            if (on_close_) {
                on_close_();
            }
            if (managed_close_hook_) {
                auto hook = std::exchange(managed_close_hook_, nullptr);
                hook();
            }
        };
        platform_window_->set_callbacks(std::move(cb));
    }

    friend class App;

    void set_managed_close_hook(std::function<void()> fn) { managed_close_hook_ = std::move(fn); }

    std::unique_ptr<PlatformWindow> platform_window_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<TextSystem> text_system_;
    App& app_;
    std::shared_ptr<detail::FrameInputs> render_inputs_;
    ElementStateStore state_store_;
    FocusTree focus_tree_;
    Keymap keymap_;
    FrameInput input_;
    FrameArena arena_{256 * 1024};
    LayoutEngine layout_;
    TextureAtlas atlas_{1024};
    Scene scene_;
    Pixels rem_size_ = px(16.0f);
    Rgba clear_color_ = rgb(0x0D0F16);
    RootRenderFn root_render_;
    std::function<bool()> on_should_close_;
    std::function<void()> on_close_;
    std::function<void()> managed_close_hook_;
    std::function<bool(std::uintptr_t, const void*, std::size_t)> on_copy_data_;
    std::function<HitTestArea(Point<Pixels>)> on_hit_test_;
    std::function<void(const MouseDownEvent&)> on_mouse_down_;
    std::function<void(const KeyDownEvent&)> on_key_down_;
    std::function<void(const ImeEvent&)> on_ime_;
    std::function<void(std::uint64_t, const RenderStats&)> on_frame_presented_;
    detail::FrameScheduler scheduler_;
    using Clock = std::chrono::steady_clock;
    struct ScheduledTask {
        Clock::time_point deadline;
        std::function<void()> run;
    };
    std::vector<ScheduledTask> callbacks_;
    Clock::time_point armed_due_ = Clock::time_point::max();
    Clock::time_point frame_due_{};
    std::optional<Clock::time_point> render_deadline_;
    FrameRequest timer_request_ = FrameRequest::Idle;
    bool can_repaint_ = false;
    AnyElement prepared_root_;
    float prepared_scale_ = 0.0f;
    Size<Pixels> prepared_size_{};
    LayoutStats last_layout_{};
    std::uint64_t paint_only_count_ = 0;
    bool window_active_ = true;
    std::vector<HitboxId> last_hit_ids_;
    std::vector<HoverListener> hovered_;
    std::optional<CursorStyle> last_cursor_;
    std::uint64_t frame_count_ = 0;
    std::size_t last_arena_bytes_ = 0;
};

template <>
class WindowHandle<void> {
public:
    WindowHandle() noexcept = default;
    explicit WindowHandle(WindowId id) noexcept : id_(id) {}

    WindowId window_id() const noexcept { return id_; }
    bool valid() const noexcept { return id_.valid(); }

    bool is_open(const App& app) const noexcept { return app.find_window(id_) != nullptr; }

    Window* get(App& app) const noexcept { return app.find_window(id_); }

    template <typename Fn>
    bool with_window(App& app, Fn&& fn) const {
        if (Window* win = app.find_window(id_)) {
            std::forward<Fn>(fn)(*win);
            return true;
        }
        return false;
    }

    void close(App& app) const { app.close_window(id_); }

private:
    WindowId id_{};
};

template <typename V>
class WindowHandle {
public:
    WindowHandle() noexcept = default;
    WindowHandle(WindowId id, Entity<V> root_entity) noexcept : id_(id), root_(std::move(root_entity)) {}

    WindowId window_id() const noexcept { return id_; }
    bool valid() const noexcept { return id_.valid() && root_.valid(); }
    Entity<V> entity() const noexcept { return root_; }

    bool is_open(const App& app) const noexcept { return app.find_window(id_) != nullptr; }

    Window* get(App& app) const noexcept { return app.find_window(id_); }

    template <typename Fn>
    bool with_window(App& app, Fn&& fn) const {
        if (Window* win = app.find_window(id_)) {
            std::forward<Fn>(fn)(*win);
            return true;
        }
        return false;
    }

    template <typename Fn>
    bool update(App& app, Fn&& fn) const {
        Window* win = app.find_window(id_);
        if (!win || !root_.valid()) {
            return false;
        }
        root_.update(app, [&](V& view, Context<V>& cx) {
            std::forward<Fn>(fn)(view, *win, cx);
        });
        return true;
    }

    void close(App& app) const { app.close_window(id_); }

    operator WindowHandle<void>() const noexcept { return WindowHandle<void>{id_}; }

private:
    WindowId id_{};
    Entity<V> root_{};
};

inline Platform& App::platform() {
    if (!platform_) platform_ = create_platform();
    return *platform_;
}

inline void App::retire_managed_window(WindowId wid) {
    const auto it = managed_windows_.find(wid.id);
    if (it == managed_windows_.end()) {
        return;
    }
    retired_windows_.push_back(std::move(it->second));
    managed_windows_.erase(it);

    auto alive = alive_flag_;
    platform().post_to_foreground([this, alive]() {
        if (*alive) {
            retired_windows_.clear();
        }
    });

    if (managed_windows_.empty() && quit_when_all_windows_closed_) {
        platform().quit();
    }
}

inline void App::close_window(WindowId id) {
    if (Window* win = find_window(id)) win->close();
}

inline std::pair<WindowId, std::shared_ptr<Window>> App::create_window(const WindowOptions& options) {
    Platform& plat = platform();
    auto win = std::make_shared<Window>(plat.open_window(options), *this);
    const WindowId wid{++next_window_id_};
    managed_windows_.emplace(wid.id, win);
    auto alive = alive_flag_;
    win->set_managed_close_hook([this, alive, wid]() {
        if (*alive) {
            retire_managed_window(wid);
        }
    });
    return {wid, std::move(win)};
}

inline WindowHandle<void> App::open_window(
    const WindowOptions& options,
    std::function<AnyElement(Window&)> render_fn) {
    auto [wid, win] = create_window(options);
    if (render_fn) {
        win->set_root_render(std::move(render_fn));
    }
    return WindowHandle<void>{wid};
}

template <typename V, typename BuildFn>
WindowHandle<V> App::open_window(const WindowOptions& options, BuildFn&& build_root_view) {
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

    win->set_root_view(root);
    return WindowHandle<V>{wid, root};
}

inline std::vector<std::string> App::prompt_for_paths(const PathPromptOptions& options) {
    return platform().prompt_for_paths(options);
}

inline std::optional<std::string> App::prompt_for_new_path(const SavePathPromptOptions& options) {
    return platform().prompt_for_new_path(options);
}

inline void App::run() {
    platform().run();
    retired_windows_.clear();
}

inline void App::quit() {
    if (platform_) {
        platform().quit();
    }
}

} // namespace cgui
