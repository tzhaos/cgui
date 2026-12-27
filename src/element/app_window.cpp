module cgui;

import std;

namespace cgui {

Platform& App::platform() {
    if (!platform_) platform_ = create_platform();
    return *platform_;
}

void App::retire_managed_window(WindowId wid) {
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

void App::close_window(WindowId id) {
    if (Window* win = find_window(id)) win->close();
}

std::pair<WindowId, std::shared_ptr<Window>> App::create_window(const WindowOptions& options) {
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

WindowHandle<void> App::open_window(
    const WindowOptions& options,
    std::function<AnyElement(Window&)> render_fn) {
    auto [wid, win] = create_window(options);
    if (render_fn) {
        win->set_root_render(std::move(render_fn));
    }
    return WindowHandle<void>{wid};
}

std::vector<std::string> App::prompt_for_paths(const PathPromptOptions& options) {
    return platform().prompt_for_paths(options);
}

std::optional<std::string> App::prompt_for_new_path(const SavePathPromptOptions& options) {
    return platform().prompt_for_new_path(options);
}

void App::run() {
    platform().run();
    retired_windows_.clear();
}

void App::quit() {
    if (platform_) {
        platform().quit();
    }
}

namespace detail {

bool window_animations_enabled(const Window& window) noexcept {
    return window.animations_enabled();
}

bool window_is_live_resizing(const Window& window) noexcept {
    return window.is_live_resizing();
}

} // namespace detail

float animate_float(
    Window& window,
    ElementId id,
    float target,
    std::chrono::milliseconds duration) {
    const ElementId state_id = detail::derive_anim_id(id, 0x414E494D5F464C54ull);
    const auto now = window.current_frame_time();
    float result = target;
    bool keep_animating = false;

    window.with_element_state<detail::FloatSpringState>(state_id, [&](detail::FloatSpringState& st) {
        if (!st.initialized || !window.animations_enabled()) {
            st.initialized = true;
            st.current = target;
            st.start_value = target;
            st.target = target;
            st.velocity = 0.0f;
            st.last_time = now;
            result = target;
            return;
        }

        const bool target_changed = std::abs(target - st.target) > 1e-5f;
        const float span_prev = std::abs(st.target - st.start_value);
        const float rest_pos_eps = std::min(0.15f, std::max(0.001f, span_prev * 0.005f));
        const float rest_vel_eps = std::min(1.0f, std::max(0.01f, span_prev * 0.05f));
        const bool was_at_rest =
            std::abs(st.target - st.current) <= rest_pos_eps && std::abs(st.velocity) <= rest_vel_eps;

        if (target_changed) {
            st.start_value = st.current;
            st.target = target;
        }

        const double raw_dt = std::chrono::duration<double>(now - st.last_time).count();
        if (raw_dt > 0.0) {
            const float dt = (raw_dt > 0.25 && target_changed && was_at_rest)
                                 ? 0.016f
                                 : static_cast<float>(std::clamp(raw_dt, 0.0005, 0.050));
            const float dur_sec = std::max(0.016f, static_cast<float>(duration.count()) * 0.001f);
            detail::step_critically_damped_spring(st.current, st.velocity, target, dur_sec, dt);
            st.last_time = now;
        }

        const float span = std::abs(st.target - st.start_value);
        const float pos_eps = std::min(0.15f, std::max(0.001f, span * 0.005f));
        const float vel_eps = std::min(1.0f, std::max(0.01f, span * 0.05f));
        if (std::abs(target - st.current) > pos_eps || std::abs(st.velocity) > vel_eps) {
            keep_animating = true;
        } else {
            st.current = target;
            st.velocity = 0.0f;
        }
        result = st.current;
    });

    if (keep_animating) {
        window.request_render_at(now + std::chrono::milliseconds{8});
    }
    return result;
}

float animate_float(
    Window& window,
    std::string_view id,
    float target,
    std::chrono::milliseconds duration) {
    return animate_float(window, ElementId::from_string(id), target, duration);
}

Hsla animate_color(
    Window& window,
    ElementId id,
    Hsla target,
    std::chrono::milliseconds duration) {
    const ElementId state_id = detail::derive_anim_id(id, 0x414E494D5F434F4Cull);
    const auto now = window.current_frame_time();
    Hsla result = target;
    bool keep_animating = false;

    window.with_element_state<detail::ColorAnimState>(state_id, [&](detail::ColorAnimState& st) {
        if (!st.initialized || !window.animations_enabled()) {
            st.initialized = true;
            st.current = target;
            st.from = target;
            st.target = target;
            st.progress = 1.0f;
            st.start_time = now;
            result = target;
            return;
        }

        if (target != st.target) {
            st.from = st.current;
            st.target = target;
            st.start_time = now;
            st.progress = 0.0f;
        }

        if (st.progress < 1.0f) {
            const double elapsed_ms =
                std::max(0.0, std::chrono::duration<double, std::milli>(now - st.start_time).count());
            const double dur_ms = std::max(1.0, static_cast<double>(duration.count()));
            const float raw_t = static_cast<float>(std::clamp(elapsed_ms / dur_ms, 0.0, 1.0));
            st.progress = raw_t;
            if (raw_t < 1.0f) {
                st.current = st.from.mix(st.target, easing::ease_out_cubic(raw_t));
                keep_animating = true;
            } else {
                st.current = st.target;
                st.progress = 1.0f;
            }
        }
        result = st.current;
    });

    if (keep_animating) {
        window.request_render_at(now + std::chrono::milliseconds{8});
    }
    return result;
}

float animate_presence(
    Window& window,
    ElementId id,
    std::uint64_t key,
    std::chrono::milliseconds duration) {
    const ElementId state_id = detail::derive_anim_id(id, 0x414E494D5F505253ull);
    const auto now = window.current_frame_time();
    float result = 1.0f;
    bool keep_animating = false;

    window.with_element_state<detail::PresenceAnimState>(state_id, [&](detail::PresenceAnimState& st) {
        if (!st.initialized || !window.animations_enabled()) {
            st.initialized = true;
            st.last_key = key;
            st.progress = 1.0f;
            st.start_time = now;
            result = 1.0f;
            return;
        }

        if (key != st.last_key) {
            st.last_key = key;
            st.start_time = now;
            st.progress = 0.0f;
            keep_animating = true;
            result = 0.0f;
            return;
        }

        if (st.progress < 1.0f) {
            const double elapsed_ms =
                std::max(0.0, std::chrono::duration<double, std::milli>(now - st.start_time).count());
            const double dur_ms = std::max(1.0, static_cast<double>(duration.count()));
            const float raw_t = static_cast<float>(std::clamp(elapsed_ms / dur_ms, 0.0, 1.0));
            st.progress = raw_t;
            if (raw_t < 1.0f) {
                result = easing::ease_out_quart(raw_t);
                keep_animating = true;
            } else {
                st.progress = 1.0f;
                result = 1.0f;
            }
        } else {
            result = 1.0f;
        }
    });

    if (keep_animating) {
        window.request_render_at(now + std::chrono::milliseconds{8});
    }
    return result;
}

} // namespace cgui
