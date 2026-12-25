export module cgui:scroll;

import std;

import :geometry;
import :color;
import :app;
import :platform;
import :hitbox;
import :scene;
import :element;

export namespace cgui {

class ScrollHandle {
public:
    ScrollHandle() : state_(std::make_shared<State>()) {}

    Point<Pixels> offset() const noexcept { return state_->offset; }
    Size<Pixels> viewport_size() const noexcept { return state_->viewport_size; }
    Size<Pixels> content_size() const noexcept { return state_->content_size; }

    Point<Pixels> max_offset() const noexcept {
        return Point<Pixels>{
            px(std::max(0.0f, state_->content_size.width.value - state_->viewport_size.width.value)),
            px(std::max(0.0f, state_->content_size.height.value - state_->viewport_size.height.value))};
    }

    void set_offset(Point<Pixels> next) noexcept {
        const auto limit = max_offset();
        next.x = px(std::clamp(next.x.value, 0.0f, limit.x.value));
        next.y = px(std::clamp(next.y.value, 0.0f, limit.y.value));
        if (next == state_->offset) return;
        state_->offset = next;
        for (const auto& watcher : state_->watchers) {
            if (auto window = watcher.window.lock(); window && window->frame == watcher.frame) window->refresh();
        }
    }

    void scroll_by(Point<Pixels> delta) noexcept {
        set_offset(Point<Pixels>{
            state_->offset.x - delta.x,
            state_->offset.y - delta.y});
    }

    void scroll_to_item(std::size_t index, Pixels item_height) noexcept {
        const float y = static_cast<float>(index) * item_height.value;
        set_offset(Point<Pixels>{state_->offset.x, px(y)});
    }

    void update_metrics(Size<Pixels> viewport, Size<Pixels> content, FrameInput* input = nullptr) {
        state_->viewport_size = viewport;
        state_->content_size = content;
        set_offset(state_->offset);
        if (!input || !input->scroll_target) return;
        const auto& target = input->scroll_target;
        for (auto& watcher : state_->watchers) {
            if (watcher.window.lock() == target) {
                watcher.frame = target->frame;
                return;
            }
        }
        std::erase_if(state_->watchers, [](const auto& watcher) { return watcher.window.expired(); });
        state_->watchers.push_back({target, target->frame});
    }

private:
    struct Watcher {
        std::weak_ptr<FrameInput::ScrollTarget> window;
        std::uint64_t frame = 0;
    };

    struct State {
        std::vector<Watcher> watchers;
        Point<Pixels> offset{px(0.0f), px(0.0f)};
        Size<Pixels> viewport_size{};
        Size<Pixels> content_size{};
    };

    std::shared_ptr<State> state_;
};

namespace scroll_detail {

struct ScrollbarGeometry {
    bool visible = false;
    float thumb_size = 0.0f;
    float track_size = 1.0f;
    float max_scroll = 1.0f;
    float thumb_pos = 0.0f;
    Bounds<Pixels> track_bounds{};
};

inline ScrollbarGeometry compute_vertical_scrollbar(Bounds<Pixels> viewport, const ScrollHandle& handle) noexcept {
    ScrollbarGeometry g{};
    const float content_h = handle.content_size().height.value;
    const float view_h = viewport.size.height.value;
    if (content_h <= view_h + 1.0f || view_h <= 12.0f) {
        return g;
    }
    g.visible = true;
    const float ratio = view_h / content_h;
    g.thumb_size = std::max(24.0f, view_h * ratio);
    g.max_scroll = std::max(1.0f, content_h - view_h);
    g.track_size = std::max(1.0f, view_h - g.thumb_size - 8.0f);
    g.thumb_pos = viewport.origin.y.value + 4.0f + (handle.offset().y.value / g.max_scroll) * g.track_size;
    const float hit_w = 12.0f;
    g.track_bounds = Bounds<Pixels>{
        Point<Pixels>{Pixels{viewport.right().value - hit_w}, viewport.origin.y},
        Size<Pixels>{Pixels{hit_w}, viewport.size.height}};
    return g;
}

inline ScrollbarGeometry compute_horizontal_scrollbar(Bounds<Pixels> viewport, const ScrollHandle& handle) noexcept {
    ScrollbarGeometry g{};
    const float content_w = handle.content_size().width.value;
    const float view_w = viewport.size.width.value;
    if (content_w <= view_w + 1.0f || view_w <= 12.0f) {
        return g;
    }
    g.visible = true;
    const float ratio = view_w / content_w;
    g.thumb_size = std::max(24.0f, view_w * ratio);
    g.max_scroll = std::max(1.0f, content_w - view_w);
    g.track_size = std::max(1.0f, view_w - g.thumb_size - 8.0f);
    g.thumb_pos = viewport.origin.x.value + 4.0f + (handle.offset().x.value / g.max_scroll) * g.track_size;
    const float hit_h = 12.0f;
    g.track_bounds = Bounds<Pixels>{
        Point<Pixels>{viewport.origin.x, Pixels{viewport.bottom().value - hit_h}},
        Size<Pixels>{viewport.size.width, Pixels{hit_h}}};
    return g;
}

inline HitboxId register_scrollbar_drag(
    FrameInput& inp,
    Bounds<Pixels> viewport,
    ScrollHandle handle) {
    const auto g = compute_vertical_scrollbar(viewport, handle);
    if (!g.visible) {
        return {};
    }
    const HitboxId track_hit = inp.hitboxes.insert(g.track_bounds, true, CursorStyle::PointingHand);
    inp.mouse_down_listeners.push_back(MouseDownListener{
        track_hit,
        DispatchPhase::Bubble,
        [handle, viewport, g, &inp](const MouseDownEvent& ev, Window&, App&) mutable {
            if (ev.button != MouseButton::Left) {
                return;
            }
            ev.stop_propagation();
            inp.click_target_claimed = true;
            const float click_y = ev.position.y.value;
            const bool on_thumb = click_y >= g.thumb_pos && click_y <= (g.thumb_pos + g.thumb_size);
            const float grab_offset = on_thumb ? (click_y - g.thumb_pos) : (g.thumb_size * 0.5f);
            auto apply_y = [handle, viewport, g, grab_offset](float pointer_y) mutable {
                const float desired_top = pointer_y - grab_offset - (viewport.origin.y.value + 4.0f);
                const float t = std::clamp(desired_top / g.track_size, 0.0f, 1.0f);
                handle.set_offset(Point<Pixels>{handle.offset().x, Pixels{t * g.max_scroll}});
            };
            if (!on_thumb) {
                apply_y(click_y);
            }
            inp.begin_drag(
                g.track_bounds,
                CursorStyle::PointingHand,
                [apply_y](const MouseMoveEvent& mev, Bounds<Pixels>, Window&, App&) mutable {
                    apply_y(mev.position.y.value);
                });
        }});
    return track_hit;
}

inline HitboxId register_horizontal_scrollbar_drag(
    FrameInput& inp,
    Bounds<Pixels> viewport,
    ScrollHandle handle) {
    const auto g = compute_horizontal_scrollbar(viewport, handle);
    if (!g.visible) {
        return {};
    }
    const HitboxId track_hit = inp.hitboxes.insert(g.track_bounds, true, CursorStyle::PointingHand);
    inp.mouse_down_listeners.push_back(MouseDownListener{
        track_hit,
        DispatchPhase::Bubble,
        [handle, viewport, g, &inp](const MouseDownEvent& ev, Window&, App&) mutable {
            if (ev.button != MouseButton::Left) {
                return;
            }
            ev.stop_propagation();
            inp.click_target_claimed = true;
            const float click_x = ev.position.x.value;
            const bool on_thumb = click_x >= g.thumb_pos && click_x <= (g.thumb_pos + g.thumb_size);
            const float grab_offset = on_thumb ? (click_x - g.thumb_pos) : (g.thumb_size * 0.5f);
            auto apply_x = [handle, viewport, g, grab_offset](float pointer_x) mutable {
                const float desired_left = pointer_x - grab_offset - (viewport.origin.x.value + 4.0f);
                const float t = std::clamp(desired_left / g.track_size, 0.0f, 1.0f);
                handle.set_offset(Point<Pixels>{Pixels{t * g.max_scroll}, handle.offset().y});
            };
            if (!on_thumb) {
                apply_x(click_x);
            }
            inp.begin_drag(
                g.track_bounds,
                CursorStyle::PointingHand,
                [apply_x](const MouseMoveEvent& mev, Bounds<Pixels>, Window&, App&) mutable {
                    apply_x(mev.position.x.value);
                });
        }});
    return track_hit;
}

inline void paint_vertical_scrollbar(
    Bounds<Pixels> viewport,
    const ScrollHandle& handle,
    HitboxId track_hitbox,
    std::optional<Hsla> custom_color,
    FrameContext& cx) {
    const auto g = compute_vertical_scrollbar(viewport, handle);
    if (!g.visible) {
        return;
    }
    bool hovered = false;
    if (FrameInput* inp = cx.input(); inp && track_hitbox.valid()) {
        hovered = cx.is_hitbox_hovered(track_hitbox) || inp->is_dragging();
    }
    const float scale = cx.scale_factor();
    const float thumb_w = hovered ? 6.0f : 5.0f;
    Quad thumb;
    thumb.bounds = Bounds<Pixels>{
        Point<Pixels>{Pixels{viewport.right().value - thumb_w - 3.0f}, Pixels{g.thumb_pos}},
        Size<Pixels>{Pixels{thumb_w}, Pixels{g.thumb_size}}}
                       .scale(scale);
    thumb.corner_radii = Corners<ScaledPixels>::all(Pixels{thumb_w * 0.5f}.scale(scale));
    if (custom_color.has_value()) {
        const float alpha = hovered ? std::min(1.0f, custom_color->a * 1.45f) : custom_color->a;
        thumb.background = custom_color->alpha(alpha).to_rgba();
    } else {
        thumb.background = hovered ? Rgba{0.58f, 0.62f, 0.70f, 0.62f} : Rgba{0.58f, 0.62f, 0.70f, 0.38f};
    }
    cx.scene().insert_quad(thumb);
}

inline void paint_horizontal_scrollbar(
    Bounds<Pixels> viewport,
    const ScrollHandle& handle,
    HitboxId track_hitbox,
    std::optional<Hsla> custom_color,
    FrameContext& cx) {
    const auto g = compute_horizontal_scrollbar(viewport, handle);
    if (!g.visible) {
        return;
    }
    bool hovered = false;
    if (FrameInput* inp = cx.input(); inp && track_hitbox.valid()) {
        hovered = cx.is_hitbox_hovered(track_hitbox) || inp->is_dragging();
    }
    const float scale = cx.scale_factor();
    const float thumb_h = hovered ? 6.0f : 5.0f;
    Quad thumb;
    thumb.bounds = Bounds<Pixels>{
        Point<Pixels>{Pixels{g.thumb_pos}, Pixels{viewport.bottom().value - thumb_h - 3.0f}},
        Size<Pixels>{Pixels{g.thumb_size}, Pixels{thumb_h}}}
                       .scale(scale);
    thumb.corner_radii = Corners<ScaledPixels>::all(Pixels{thumb_h * 0.5f}.scale(scale));
    if (custom_color.has_value()) {
        const float alpha = hovered ? std::min(1.0f, custom_color->a * 1.45f) : custom_color->a;
        thumb.background = custom_color->alpha(alpha).to_rgba();
    } else {
        thumb.background = hovered ? Rgba{0.58f, 0.62f, 0.70f, 0.62f} : Rgba{0.58f, 0.62f, 0.70f, 0.38f};
    }
    cx.scene().insert_quad(thumb);
}

} // namespace scroll_detail

} // namespace cgui
