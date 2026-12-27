export module cgui:div;

import std;

import :geometry;
import :color;
import :app;
import :platform;
import :style;
import :layout;
import :hitbox;
import :focus;
import :scene;
import :text;
import :element;
import :text_element;
import :scroll;
import :animation;

export namespace cgui {

class ParentElement {
public:
    template <typename Self, IntoElement E>
    Self&& child(this Self&& self, E&& element) {
        self.children_mut().push_back(into_any_element(std::forward<E>(element)));
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& child(this Self&& self, std::string_view str) {
        self.children_mut().push_back(into_any_element(text(str)));
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& child(this Self&& self, const char* str) {
        self.children_mut().push_back(into_any_element(text(str ? std::string_view{str} : std::string_view{})));
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& child(this Self&& self, std::string str) {
        self.children_mut().push_back(into_any_element(TextElement{std::move(str)}));
        return std::forward<Self>(self);
    }

    template <typename Self, std::ranges::input_range R>
    Self&& children(this Self&& self, R&& range) {
        for (auto&& item : range) {
            self.children_mut().push_back(into_any_element(std::forward<decltype(item)>(item)));
        }
        return std::forward<Self>(self);
    }
};

class Div;

template <typename E = Div>
class Stateful;

} // namespace cgui

namespace cgui::detail {

struct DivData {
    struct ActionBinding {
        std::type_index type;
        std::function<bool(Window&, App&)> invoke;
    };

    struct GroupHoverStyle {
        std::string group_name;
        StyleRefinement style;
    };

    struct PhaseMouseDown {
        DispatchPhase phase = DispatchPhase::Bubble;
        std::function<void(const MouseDownEvent&, Window&, App&)> handler;
    };

    struct PhaseMouseUp {
        DispatchPhase phase = DispatchPhase::Bubble;
        std::function<void(const MouseUpEvent&, Window&, App&)> handler;
    };

    struct DropSpec {
        std::type_index payload_type = std::type_index(typeid(void));
        std::function<bool(const std::any&, Point<Pixels>, Window&, App&)> can_drop;
        std::function<void(const std::any&, Point<Pixels>, Window&, App&)> on_drop;
        std::optional<StyleRefinement> drag_over_style;
    };

    DropSpec& ensure_drop_spec(std::type_index tid) {
        for (auto& s : drop_specs) {
            if (s.payload_type == tid) {
                return s;
            }
        }
        drop_specs.push_back(DropSpec{tid, {}, {}, std::nullopt});
        return drop_specs.back();
    }

    Style style{};
    ElementId element_id{};
    HitboxId hitbox_id{};
    bool opaque_hitbox = false;

    std::optional<std::string> group_name;
    std::vector<GroupHoverStyle> group_hover_styles;
    std::optional<StyleRefinement> hover_style;
    std::optional<StyleRefinement> active_style;
    std::optional<StyleRefinement> focus_style;
    std::optional<StyleRefinement> focus_visible_style;
    std::optional<StyleRefinement> focus_within_style;

    std::vector<PhaseMouseDown> mouse_down_handlers;
    std::function<void(const MouseDownEvent&, Window&, App&)> on_mouse_down_out;
    std::vector<PhaseMouseUp> mouse_up_handlers;
    std::function<void(const MouseMoveEvent&, Window&, App&)> on_mouse_move;
    std::function<void(const ScrollWheelEvent&, Window&, App&)> on_scroll_wheel;

    // Stateful-only capabilities (populated exclusively through `Stateful<Div>`):
    std::function<void(const ClickEvent&, Window&, App&)> on_click;
    std::function<void(bool, Window&, App&)> on_hover;
    std::function<void(const MouseDownEvent&, Bounds<Pixels>, Window&, App&)> on_mouse_down_bounds;
    std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> on_pointer_drag;
    std::function<AnyElement(Window&, App&)> tooltip_builder;
    std::function<TypedDragSession(ElementId, Point<Pixels>)> drag_source_init;
    std::vector<DropSpec> drop_specs;

    std::optional<ScrollHandle> explicit_scroll_handle;
    std::optional<ScrollHandle> resolved_scroll_handle;
    bool show_scrollbar = true;
    Pixels scrollbar_gutter = Pixels{0.0f};
    std::optional<Hsla> scrollbar_color;
    TextStyle inherited_text_style{};
    LayoutId prebuilt_scroll_inner{};
    HitboxId v_scrollbar_hitbox{};
    HitboxId h_scrollbar_hitbox{};

    FocusHandle focus_handle{};
    bool tab_stop = false;
    std::int32_t tab_index = 0;
    std::shared_ptr<TextInputHandler> input_handler;
    std::vector<std::string> key_contexts;
    std::vector<ActionBinding> action_bindings;
    std::vector<AnyElement> children;

    Point<Pixels> paint_offset{};
    bool animate_layout_bounds = false;
    std::chrono::milliseconds animate_layout_duration{175};
    Point<Pixels> resolved_flip_offset{};

    bool is_scroll_container() const noexcept {
        return style.overflow_x == Overflow::Scroll || style.overflow_y == Overflow::Scroll;
    }

    LayoutId request_layout(FrameContext& cx) {
        if (is_scroll_container()) {
            inherited_text_style = cx.current_text_style();
            if (style.text_color) inherited_text_style.color = *style.text_color;
            if (style.font_size) inherited_text_style.font_size = *style.font_size;
            if (style.font_weight) inherited_text_style.font.weight = *style.font_weight;

            Style outer = style;
            outer.padding = Edges<Length>::all(Length::px(0.0f));
            outer.gap_row = Length::px(0.0f);
            outer.gap_column = Length::px(0.0f);

            const bool scroll_x = style.overflow_x == Overflow::Scroll;
            const bool scroll_y = style.overflow_y == Overflow::Scroll;
            const bool intrinsic_x = scroll_x && style.width.unit == LengthUnit::Auto && style.flex_grow == 0.0f &&
                                     style.flex_basis.unit == LengthUnit::Auto;
            const bool intrinsic_y = scroll_y && style.height.unit == LengthUnit::Auto && style.flex_grow == 0.0f &&
                                     style.flex_basis.unit == LengthUnit::Auto;
            if (!intrinsic_x && !intrinsic_y) {
                prebuilt_scroll_inner = LayoutId{};
                return cx.layout().request_layout(outer, {});
            }

            Style content_style;
            content_style.display = Display::Flex;
            content_style.flex_direction = style.flex_direction;
            content_style.flex_wrap = style.flex_wrap;
            content_style.align_items = style.align_items;
            content_style.justify_content = style.justify_content;
            content_style.padding = style.padding;
            content_style.gap_row = style.gap_row;
            content_style.gap_column = style.gap_column;
            if (!scroll_x) {
                content_style.width = Length::percent(100.0f);
            }
            if (!scroll_y) {
                content_style.height = Length::percent(100.0f);
            }

            cx.push_resolved_text_style(inherited_text_style);
            std::vector<LayoutId> child_ids;
            child_ids.reserve(children.size());
            for (auto& ch : children) {
                const LayoutId cid = ch.request_layout(cx);
                if (cid.valid()) {
                    child_ids.push_back(cid);
                }
            }
            cx.pop_text_style();

            const LayoutId inner_id = cx.layout().request_layout(content_style, child_ids);
            prebuilt_scroll_inner = inner_id;
            return cx.layout().request_measured_layout(
                outer,
                [layout = &cx.layout(), inner_id, scroll_x, scroll_y](
                    Size<AvailableSpace> available) -> Size<Pixels> {
                    const auto space_x = scroll_x
                                             ? AvailableSpace::max_content()
                                             : (available.width.kind == AvailableSpaceKind::Definite
                                                    ? AvailableSpace::definite(
                                                          px(std::max(1.0f, available.width.value.value)))
                                                    : AvailableSpace::max_content());
                    const auto space_y = scroll_y
                                             ? AvailableSpace::max_content()
                                             : (available.height.kind == AvailableSpaceKind::Definite
                                                    ? AvailableSpace::definite(
                                                          px(std::max(1.0f, available.height.value.value)))
                                                    : AvailableSpace::max_content());
                    layout->compute_layout(inner_id, Size<AvailableSpace>{space_x, space_y});
                    return layout->layout_bounds(inner_id).size;
                });
        }

        cx.push_text_style(style);
        std::vector<LayoutId> child_ids;
        child_ids.reserve(children.size());
        for (auto& ch : children) {
            const LayoutId cid = ch.request_layout(cx);
            if (cid.valid()) {
                child_ids.push_back(cid);
            }
        }
        cx.pop_text_style();
        return cx.layout().request_layout(style, child_ids);
    }

    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style.display == Display::None) {
            return;
        }

        resolved_flip_offset = {};
        if (animate_layout_bounds && element_id.valid()) {
            const ElementId flip_id = detail::derive_anim_id(element_id, 0x464C49505F424E44ull);
            auto& st = cx.element_state<detail::BoundsFlipState>(flip_id);
            const auto now = cx.frame_time();
            if (!st.initialized || !detail::window_animations_enabled(cx.window())) {
                st.initialized = true;
                st.prev_bounds = bounds;
                st.offset = {};
                st.vel_x = 0.0f;
                st.vel_y = 0.0f;
                st.last_time = now;
            } else {
                float dx = st.prev_bounds.origin.x.value - bounds.origin.x.value;
                float dy = st.prev_bounds.origin.y.value - bounds.origin.y.value;
                st.prev_bounds = bounds;

                // Anti-Jelly Live Resize Filter: ignore pure horizontal stretch/shift during live drag
                // unless the element actually wrapped across rows (|dy| >= 8px).
                if (detail::window_is_live_resizing(cx.window()) && std::abs(dy) < 8.0f) {
                    dx = 0.0f;
                    dy = 0.0f;
                }

                const bool triggered = (std::abs(dx) > 0.5f || std::abs(dy) > 0.5f);
                const bool was_at_rest =
                    std::abs(st.offset.x.value) <= 0.35f && std::abs(st.offset.y.value) <= 0.35f &&
                    std::abs(st.vel_x) <= 1.0f && std::abs(st.vel_y) <= 1.0f;
                if (triggered) {
                    st.offset.x.value = std::clamp(st.offset.x.value + dx, -600.0f, 600.0f);
                    st.offset.y.value = std::clamp(st.offset.y.value + dy, -600.0f, 600.0f);
                }

                const double raw_dt = std::chrono::duration<double>(now - st.last_time).count();
                if (raw_dt > 0.0) {
                    const float dt = (raw_dt > 0.25 && triggered && was_at_rest)
                                         ? 0.016f
                                         : static_cast<float>(std::clamp(raw_dt, 0.0005, 0.050));
                    const float dur_sec =
                        std::max(0.016f, static_cast<float>(animate_layout_duration.count()) * 0.001f);
                    detail::step_critically_damped_spring(st.offset.x.value, st.vel_x, 0.0f, dur_sec, dt);
                    detail::step_critically_damped_spring(st.offset.y.value, st.vel_y, 0.0f, dur_sec, dt);
                    st.last_time = now;
                }

                if (std::abs(st.offset.x.value) > 0.35f || std::abs(st.offset.y.value) > 0.35f ||
                    std::abs(st.vel_x) > 1.0f || std::abs(st.vel_y) > 1.0f) {
                    resolved_flip_offset = st.offset;
                    cx.request_next_animation_frame();
                } else {
                    st.offset = {};
                    st.vel_x = 0.0f;
                    st.vel_y = 0.0f;
                }
            }
        }

        const bool pushed_z = (style.z_index != 0) && (cx.input() != nullptr);
        if (pushed_z) {
            cx.input()->hitboxes.push_layer(style.z_index);
        }

        const bool scroll_x = style.overflow_x == Overflow::Scroll;
        const bool scroll_y = style.overflow_y == Overflow::Scroll;
        const bool is_scroll = scroll_x || scroll_y;

        if (FrameInput* inp = cx.input()) {
            const bool interactive =
                element_id.valid() || opaque_hitbox || is_scroll || group_name.has_value() ||
                style.cursor.has_value() || hover_style.has_value() || active_style.has_value() ||
                !mouse_down_handlers.empty() || static_cast<bool>(on_mouse_down_out) ||
                !mouse_up_handlers.empty() || static_cast<bool>(on_mouse_move) ||
                static_cast<bool>(on_scroll_wheel) || static_cast<bool>(on_click) ||
                static_cast<bool>(on_hover) || static_cast<bool>(on_mouse_down_bounds) ||
                static_cast<bool>(on_pointer_drag) || static_cast<bool>(tooltip_builder) ||
                static_cast<bool>(drag_source_init) || !drop_specs.empty() || focus_handle.valid();

            if (interactive) {
                hitbox_id = inp->hitboxes.insert(bounds, opaque_hitbox, style.cursor);

                for (const auto& md : mouse_down_handlers) {
                    if (md.handler) {
                        inp->mouse_down_listeners.push_back(MouseDownListener{hitbox_id, md.phase, md.handler});
                    }
                }

                if (on_mouse_down_bounds || on_pointer_drag || drag_source_init || focus_handle.valid() || on_click) {
                    auto md_bounds = on_mouse_down_bounds;
                    auto drag_fn = on_pointer_drag;
                    auto typed_drag_fn = drag_source_init;
                    const std::optional<CursorStyle> drag_cursor = style.cursor;
                    const FocusHandle fh = focus_handle;
                    FocusTree* ft = inp->focus_tree;
                    const ElementId eid = element_id;
                    const HitboxId hid = hitbox_id;
                    const bool claims_click =
                        static_cast<bool>(on_click) || static_cast<bool>(on_pointer_drag) ||
                        static_cast<bool>(drag_source_init);
                    inp->mouse_down_listeners.push_back(MouseDownListener{
                        hitbox_id,
                        DispatchPhase::Bubble,
                        [md_bounds = std::move(md_bounds),
                         drag_fn = std::move(drag_fn),
                         typed_drag_fn = std::move(typed_drag_fn),
                         drag_cursor,
                         bounds,
                         fh,
                         ft,
                         inp,
                         eid,
                         hid,
                         claims_click](const MouseDownEvent& ev, Window& win, App& app) {
                            if (fh.valid() && ft && !inp->focus_claimed_this_click) {
                                ft->focus(fh, false);
                                inp->focus_claimed_this_click = true;
                            }
                            if (ev.button == MouseButton::Left && claims_click && !inp->click_target_claimed) {
                                inp->click_target_claimed = true;
                                inp->active_element_id = eid;
                                inp->pressed_hitbox_id = hid;
                                inp->pressed_click_count = ev.click_count;
                                if (drag_fn) {
                                    inp->begin_drag(bounds, drag_cursor, drag_fn);
                                }
                                if (typed_drag_fn) {
                                    inp->pending_typed_drag = typed_drag_fn(eid, ev.position);
                                }
                            }
                            if (md_bounds) {
                                md_bounds(ev, bounds, win, app);
                            }
                        }});
                }

                if (on_mouse_down_out) {
                    inp->mouse_down_out_listeners.push_back(MouseDownOutListener{hitbox_id, on_mouse_down_out});
                }

                for (const auto& mu : mouse_up_handlers) {
                    if (mu.handler) {
                        inp->mouse_up_listeners.push_back(MouseUpListener{hitbox_id, mu.phase, mu.handler});
                    }
                }

                if (on_click) {
                    auto clk = on_click;
                    const ElementId eid = element_id;
                    const HitboxId hid = hitbox_id;
                    inp->mouse_up_listeners.push_back(MouseUpListener{
                        hitbox_id,
                        DispatchPhase::Bubble,
                        [clk = std::move(clk), inp, eid, hid, bounds](const MouseUpEvent& ev, Window& win, App& app) {
                            if (ev.button != MouseButton::Left) {
                                return;
                            }
                            const bool matched =
                                eid.valid() ? (inp->active_element_id == eid) : (inp->pressed_hitbox_id == hid);
                            if (!matched) {
                                return;
                            }
                            ClickEvent cev;
                            cev.button = ev.button;
                            cev.position = ev.position;
                            cev.modifiers = ev.modifiers;
                            cev.click_count = inp->pressed_click_count;
                            cev.target_bounds = bounds;
                            clk(cev, win, app);
                            if (cev.propagation_stopped) {
                                ev.stop_propagation();
                            }
                        }});
                }

                if (on_mouse_move) {
                    inp->mouse_move_listeners.push_back(
                        MouseMoveListener{hitbox_id, DispatchPhase::Bubble, on_mouse_move});
                }

                if (on_hover && element_id.valid()) {
                    inp->hover_listeners.push_back(HoverListener{hitbox_id, element_id, on_hover});
                }

                if (on_scroll_wheel) {
                    inp->scroll_listeners.push_back(
                        ScrollWheelListener{hitbox_id, DispatchPhase::Bubble, on_scroll_wheel});
                }

                if (tooltip_builder && element_id.valid()) {
                    inp->tooltips.push_back(TooltipEntry{
                        hitbox_id,
                        element_id,
                        bounds,
                        cx.current_text_style(),
                        tooltip_builder});
                }

                for (const auto& ds : drop_specs) {
                    if (ds.on_drop || ds.can_drop || ds.drag_over_style.has_value()) {
                        inp->drop_targets.push_back(
                            DropTargetEntry{hitbox_id, ds.payload_type, ds.can_drop, ds.on_drop});
                    }
                }
            }

            if (focus_handle.valid() && inp->focus_tree) {
                inp->focus_tree->push_node(focus_handle);
                if (tab_stop) {
                    inp->focus_tree->register_tab_stop(focus_handle, tab_index);
                }
                if (input_handler) {
                    inp->input_handlers.push_back(InputHandlerEntry{focus_handle, input_handler});
                }
                if (!key_contexts.empty()) {
                    auto& dst = inp->focus_contexts[focus_handle];
                    dst.insert(dst.end(), key_contexts.begin(), key_contexts.end());
                }
                for (const auto& ab : action_bindings) {
                    inp->action_handlers.push_back(ActionHandlerEntry{focus_handle, ab.type, ab.invoke});
                }
            }
        }

        const bool clip_children = style.clips_content() && cx.input();
        if (clip_children) cx.input()->hitboxes.push_clip(bounds);
        if (is_scroll) {
            ScrollHandle active_scroll = explicit_scroll_handle.has_value()
                                             ? *explicit_scroll_handle
                                             : cx.element_state<ScrollHandle>(element_id);
            resolved_scroll_handle = active_scroll;

            if (FrameInput* inp = cx.input(); inp && hitbox_id.valid()) {
                inp->scroll_listeners.push_back(ScrollWheelListener{
                    hitbox_id,
                    DispatchPhase::Bubble,
                    [active_scroll, scroll_x, scroll_y](const ScrollWheelEvent& ev, Window&, App&) mutable {
                        Point<Pixels> delta{px(0.0f), px(0.0f)};
                        if (scroll_x && !scroll_y) {
                            delta.x = (std::abs(ev.delta.x.value) > 0.01f) ? ev.delta.x : ev.delta.y;
                        } else if (scroll_y && !scroll_x) {
                            delta.y = ev.delta.y;
                        } else {
                            if (ev.modifiers.shift && std::abs(ev.delta.x.value) <= 0.01f) {
                                delta.x = ev.delta.y;
                            } else {
                                delta = ev.delta;
                            }
                        }
                        const auto before = active_scroll.offset();
                        active_scroll.scroll_by(delta);
                        if (active_scroll.offset() != before) {
                            ev.stop_propagation();
                        }
                    }});
            }

            const float avail_w = std::max(1.0f, bounds.size.width.value);
            const float avail_h = std::max(1.0f, bounds.size.height.value);

            LayoutId inner_id = prebuilt_scroll_inner;
            if (!inner_id.valid()) {
                Style content_style;
                content_style.display = Display::Flex;
                content_style.flex_direction = style.flex_direction;
                content_style.flex_wrap = style.flex_wrap;
                content_style.align_items = style.align_items;
                content_style.justify_content = style.justify_content;
                content_style.padding = style.padding;
                content_style.gap_row = style.gap_row;
                content_style.gap_column = style.gap_column;
                if (!scroll_x) {
                    content_style.width = Length::px(avail_w);
                }
                if (!scroll_y) {
                    content_style.height = Length::px(avail_h);
                }

                cx.push_resolved_text_style(inherited_text_style);
                std::vector<LayoutId> child_ids;
                child_ids.reserve(children.size());
                for (auto& ch : children) {
                    const LayoutId cid = ch.request_layout(cx);
                    if (cid.valid()) {
                        child_ids.push_back(cid);
                    }
                }
                cx.pop_text_style();

                inner_id = cx.layout().request_layout(content_style, child_ids);
            }
            const Size<AvailableSpace> space{
                scroll_x ? AvailableSpace::max_content() : AvailableSpace::definite(Pixels{avail_w}),
                scroll_y ? AvailableSpace::max_content() : AvailableSpace::definite(Pixels{avail_h})};

            const Point<Pixels> init_off = active_scroll.offset();
            cx.layout().compute_layout(
                inner_id,
                space,
                Point<Pixels>{
                    Pixels{bounds.origin.x.value - (scroll_x ? init_off.x.value : 0.0f)},
                    Pixels{bounds.origin.y.value - (scroll_y ? init_off.y.value : 0.0f)}});

            const Bounds<Pixels> content_bounds = cx.layout().layout_bounds(inner_id);
            active_scroll.update_metrics(bounds.size, content_bounds.size, cx.input());
            const Point<Pixels> clamped = active_scroll.offset();
            if (std::abs(clamped.x.value - init_off.x.value) > 0.5f ||
                std::abs(clamped.y.value - init_off.y.value) > 0.5f) {
                cx.layout().compute_layout(
                    inner_id,
                    space,
                    Point<Pixels>{
                        Pixels{bounds.origin.x.value - (scroll_x ? clamped.x.value : 0.0f)},
                        Pixels{bounds.origin.y.value - (scroll_y ? clamped.y.value : 0.0f)}});
            }

            for (auto& ch : children) {
                ch.prepaint(cx);
            }

            if (show_scrollbar) {
                if (FrameInput* inp = cx.input()) {
                    if (scroll_y) {
                        v_scrollbar_hitbox = detail::register_scrollbar_drag(*inp, bounds, active_scroll);
                    }
                    if (scroll_x) {
                        h_scrollbar_hitbox =
                            detail::register_horizontal_scrollbar_drag(*inp, bounds, active_scroll);
                    }
                }
            }
        } else {
            for (auto& ch : children) {
                ch.prepaint(cx);
            }
        }

        if (clip_children) cx.input()->hitboxes.pop_clip();
        if (focus_handle.valid() && cx.input() && cx.input()->focus_tree) {
            cx.input()->focus_tree->pop_node();
        }
        if (pushed_z) {
            cx.input()->hitboxes.pop_layer();
        }
    }

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style.display == Display::None) {
            return;
        }

        std::optional<Style> refined;
        std::optional<Hsla> dynamic_text_color;
        auto apply_refinement = [&](const StyleRefinement& r) {
            if (!refined) refined.emplace(style);
            refined->refine(r);
            if (r.data().text_color.has_value()) {
                dynamic_text_color = *r.data().text_color;
            }
        };

        for (const auto& gh : group_hover_styles) {
            if (cx.is_group_hovered(gh.group_name)) {
                apply_refinement(gh.style);
            }
        }

        if (FrameInput* inp = cx.input()) {
            if (focus_handle.valid() && inp->focus_tree) {
                if (focus_within_style && inp->focus_tree->contains_focused(focus_handle)) {
                    apply_refinement(*focus_within_style);
                }
                if (focus_style && inp->focus_tree->is_focused(focus_handle)) {
                    apply_refinement(*focus_style);
                }
                if (focus_visible_style && inp->focus_tree->is_focus_visible(focus_handle)) {
                    apply_refinement(*focus_visible_style);
                }
            }

            if (hitbox_id.valid()) {
                const bool hovered = cx.is_hitbox_hovered(hitbox_id);
                if (hovered && hover_style) {
                    apply_refinement(*hover_style);
                }
                const bool active_match =
                    hovered && inp->left_mouse_down &&
                    (!element_id.valid() || !inp->active_element_id.valid() || inp->active_element_id == element_id);
                if (active_match && active_style) {
                    apply_refinement(*active_style);
                }
                if (hovered && inp->active_typed_drag.has_value()) {
                    for (const auto& ds : drop_specs) {
                        if (ds.drag_over_style.has_value() &&
                            ds.payload_type == inp->active_typed_drag->payload_type &&
                            inp->can_drop_on(hitbox_id, inp->mouse_position, cx.window(), cx.app())) {
                            apply_refinement(*ds.drag_over_style);
                        }
                    }
                }
            }
        }

        const auto& effective = refined ? *refined : style;
        if (effective.display == Display::None || effective.opacity <= 0.0f) {
            return;
        }

        const bool pushed_group = group_name.has_value();
        if (pushed_group) {
            cx.push_group_hover(*group_name, cx.is_hitbox_hovered(hitbox_id));
        }

        const bool pushed_z = effective.z_index != 0;
        if (pushed_z) {
            cx.scene().push_layer(effective.z_index);
        }

        const float scale = cx.scale_factor();
        const Point<Pixels> total_offset{
            px(paint_offset.x.value + resolved_flip_offset.x.value),
            px(paint_offset.y.value + resolved_flip_offset.y.value)};
        const bool pushed_offset =
            std::abs(total_offset.x.value) > 0.05f || std::abs(total_offset.y.value) > 0.05f;
        if (pushed_offset) {
            cx.scene().push_offset(total_offset.scale(scale));
        }

        const bool pushed_opacity = effective.opacity < 0.9999f;
        if (pushed_opacity) {
            cx.scene().push_opacity(effective.opacity);
        }

        const Bounds<ScaledPixels> scaled_bounds = bounds.scale(scale);
        const Corners<ScaledPixels> scaled_radii =
            effective.corner_radii.scale(scale).clamp_radii_for_quad_size(scaled_bounds.size);

        for (const auto& bs : effective.box_shadows) {
            Shadow sh;
            Bounds<Pixels> sb = bounds.dilate(bs.spread_radius);
            sb.origin += bs.offset;
            sh.bounds = sb.scale(scale);
            sh.corner_radii = scaled_radii;
            sh.blur_radius = bs.blur_radius.scale(scale);
            sh.color = bs.color.to_rgba();
            cx.scene().insert_shadow(sh);
        }

        const bool has_bg = effective.background.has_value() && !effective.background->is_transparent();
        const bool has_border = effective.border_widths.any_positive() && effective.border_color.has_value();
        const bool clipped = effective.clips_content();
        const bool split_border = clipped && has_border;

        if (has_bg || (has_border && !split_border)) {
            Quad q;
            q.bounds = scaled_bounds;
            q.corner_radii = scaled_radii;
            q.background = Rgba{0.0f, 0.0f, 0.0f, 0.0f};
            if (has_bg) {
                q.background = effective.background->to_rgba();
                if (effective.background_end.has_value()) {
                    q.background_end = effective.background_end->to_rgba();
                    q.has_gradient = true;
                    q.gradient_angle_rad = effective.gradient_angle_rad;
                }
            }
            if (has_border && !split_border) {
                q.border_color = effective.border_color->to_rgba();
                q.border_widths = effective.border_widths.scale(scale);
            }
            cx.scene().insert_quad(q);
        }

        if (clipped) {
            Bounds<ScaledPixels> clip_bounds = scaled_bounds;
            Corners<ScaledPixels> clip_radii = scaled_radii;
            if (effective.border_widths.any_positive()) {
                const Edges<ScaledPixels> bw = effective.border_widths.scale(scale);
                clip_bounds = Bounds<ScaledPixels>::from_corners(
                    {scaled_bounds.left() + bw.left, scaled_bounds.top() + bw.top},
                    {scaled_bounds.right() - bw.right, scaled_bounds.bottom() - bw.bottom});
                clip_radii = Corners<ScaledPixels>{
                    ScaledPixels{std::max(0.0f, scaled_radii.top_left.value - std::max(bw.left.value, bw.top.value))},
                    ScaledPixels{std::max(0.0f, scaled_radii.top_right.value - std::max(bw.right.value, bw.top.value))},
                    ScaledPixels{std::max(0.0f, scaled_radii.bottom_right.value - std::max(bw.right.value, bw.bottom.value))},
                    ScaledPixels{std::max(0.0f, scaled_radii.bottom_left.value - std::max(bw.left.value, bw.bottom.value))},
                }.clamp_radii_for_quad_size(clip_bounds.size);
            }
            cx.scene().push_content_mask(ContentMask{clip_bounds, clip_radii});
        }
        if (dynamic_text_color.has_value()) {
            cx.push_paint_text_color(*dynamic_text_color);
        }
        for (auto& ch : children) {
            ch.paint(cx);
        }
        if (dynamic_text_color.has_value()) {
            cx.pop_paint_text_color();
        }
        if (is_scroll_container() && show_scrollbar && resolved_scroll_handle.has_value()) {
            if (style.overflow_y == Overflow::Scroll) {
                detail::paint_vertical_scrollbar(
                    bounds, *resolved_scroll_handle, v_scrollbar_hitbox, scrollbar_color, cx);
            }
            if (style.overflow_x == Overflow::Scroll) {
                detail::paint_horizontal_scrollbar(
                    bounds, *resolved_scroll_handle, h_scrollbar_hitbox, scrollbar_color, cx);
            }
        }
        if (clipped) {
            cx.scene().pop_content_mask();
        }
        if (split_border) {
            Quad bq;
            bq.bounds = scaled_bounds;
            bq.corner_radii = scaled_radii;
            bq.background = Rgba{0.0f, 0.0f, 0.0f, 0.0f};
            bq.border_color = effective.border_color->to_rgba();
            bq.border_widths = effective.border_widths.scale(scale);
            cx.scene().insert_quad(bq);
        }
        if (pushed_opacity) {
            cx.scene().pop_opacity();
        }
        if (pushed_offset) {
            cx.scene().pop_offset();
        }
        if (pushed_z) {
            cx.scene().pop_layer();
        }
        if (pushed_group) {
            cx.pop_group_hover();
        }
    }
};

} // namespace cgui::detail

export namespace cgui {

class DivCommon : public Styled, public ParentElement {
public:
    template <typename Self>
    Self&& occlude(this Self&& self, bool value = true) noexcept {
        self.div_data().opaque_hitbox = value;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& paint_offset(this Self&& self, Point<Pixels> delta) noexcept {
        self.div_data().paint_offset = delta;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& group(this Self&& self, std::string name) {
        self.div_data().group_name = std::move(name);
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& group_hover(this Self&& self, std::string group_name, Fn&& fn) {
        self.div_data().group_hover_styles.push_back(
            detail::DivData::GroupHoverStyle{std::move(group_name), make_style_refinement(std::forward<Fn>(fn))});
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& hover(this Self&& self, Fn&& fn) {
        self.div_data().hover_style = make_style_refinement(std::forward<Fn>(fn));
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& active(this Self&& self, Fn&& fn) {
        self.div_data().active_style = make_style_refinement(std::forward<Fn>(fn));
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& focus(this Self&& self, Fn&& fn) {
        self.div_data().focus_style = make_style_refinement(std::forward<Fn>(fn));
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& focus_visible(this Self&& self, Fn&& fn) {
        self.div_data().focus_visible_style = make_style_refinement(std::forward<Fn>(fn));
        return std::forward<Self>(self);
    }

    template <typename Self, StyleRefinementBuilder Fn>
    Self&& focus_within(this Self&& self, Fn&& fn) {
        self.div_data().focus_within_style = make_style_refinement(std::forward<Fn>(fn));
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseDownEvent&, Window&, App&>
    Self&& on_mouse_down(
        this Self&& self,
        Fn&& fn,
        DispatchPhase phase = DispatchPhase::Bubble) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                return std::forward<Self>(self);
            }
        }
        self.div_data().mouse_down_handlers.push_back(
            detail::DivData::PhaseMouseDown{phase, std::forward<Fn>(fn)});
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseDownEvent&, Window&, App&>
    Self&& on_mouse_down_capture(this Self&& self, Fn&& fn) {
        return std::forward<Self>(self).on_mouse_down(std::forward<Fn>(fn), DispatchPhase::Capture);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseDownEvent&, Window&, App&>
    Self&& on_mouse_down_out(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.div_data().on_mouse_down_out = {};
                return std::forward<Self>(self);
            }
        }
        self.div_data().on_mouse_down_out = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseUpEvent&, Window&, App&>
    Self&& on_mouse_up(
        this Self&& self,
        Fn&& fn,
        DispatchPhase phase = DispatchPhase::Bubble) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                return std::forward<Self>(self);
            }
        }
        self.div_data().mouse_up_handlers.push_back(
            detail::DivData::PhaseMouseUp{phase, std::forward<Fn>(fn)});
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseUpEvent&, Window&, App&>
    Self&& on_mouse_up_capture(this Self&& self, Fn&& fn) {
        return std::forward<Self>(self).on_mouse_up(std::forward<Fn>(fn), DispatchPhase::Capture);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseMoveEvent&, Window&, App&>
    Self&& on_mouse_move(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.div_data().on_mouse_move = {};
                return std::forward<Self>(self);
            }
        }
        self.div_data().on_mouse_move = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const ScrollWheelEvent&, Window&, App&>
    Self&& on_scroll_wheel(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.div_data().on_scroll_wheel = {};
                return std::forward<Self>(self);
            }
        }
        self.div_data().on_scroll_wheel = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& track_focus(this Self&& self, FocusHandle handle) noexcept {
        self.div_data().focus_handle = handle;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& tab_stop(this Self&& self, bool enabled = true) noexcept {
        self.div_data().tab_stop = enabled;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& tab_index(this Self&& self, std::int32_t index) noexcept {
        self.div_data().tab_index = index;
        if (index >= 0) {
            self.div_data().tab_stop = true;
        }
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& handle_input(this Self&& self, std::shared_ptr<TextInputHandler> handler) {
        self.div_data().input_handler = std::move(handler);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
    AnimationElement<std::remove_cvref_t<Self>> with_animation(
        this Self&& self,
        ElementId anim_id,
        Animation anim,
        Fn&& fn) {
        return cgui::with_animation(std::forward<Self>(self), anim_id, std::move(anim), std::forward<Fn>(fn));
    }

    template <typename Self, typename Fn>
    AnimationElement<std::remove_cvref_t<Self>> with_animation(
        this Self&& self,
        std::string_view anim_name,
        Animation anim,
        Fn&& fn) {
        return cgui::with_animation(std::forward<Self>(self), anim_name, std::move(anim), std::forward<Fn>(fn));
    }

    template <typename Self>
    Self&& key_context(this Self&& self, std::string tag) {
        self.div_data().key_contexts.push_back(std::move(tag));
        return std::forward<Self>(self);
    }

    template <typename Action, typename Self>
    Self&& on_action(this Self&& self, std::function<void(const Action&, Window&, App&)> fn) {
        self.div_data().action_bindings.push_back(detail::DivData::ActionBinding{
            std::type_index(typeid(Action)),
            [cb = std::move(fn)](Window& win, App& app) {
                if (cb) {
                    const Action action{};
                    cb(action, win, app);
                    return true;
                }
                return false;
            }});
        return std::forward<Self>(self);
    }

    template <typename Payload, typename Self, typename DropFn>
    Self&& on_drop(this Self&& self, DropFn&& fn) {
        using RawP = std::remove_cvref_t<Payload>;
        auto& spec = self.div_data().ensure_drop_spec(std::type_index(typeid(RawP)));
        spec.on_drop = [cb = std::forward<DropFn>(fn)](
                           const std::any& any_val, Point<Pixels> pos, Window& w, App& a) mutable {
            const auto& val = std::any_cast<const RawP&>(any_val);
            if constexpr (std::is_invocable_v<DropFn&, const RawP&, Point<Pixels>, Window&, App&>) {
                cb(val, pos, w, a);
            } else {
                cb(val, w, a);
            }
        };
        return std::forward<Self>(self);
    }

    template <typename Payload, typename Self, typename PredFn>
    Self&& can_drop(this Self&& self, PredFn&& pred) {
        using RawP = std::remove_cvref_t<Payload>;
        auto& spec = self.div_data().ensure_drop_spec(std::type_index(typeid(RawP)));
        spec.can_drop = [cb = std::forward<PredFn>(pred)](
                            const std::any& any_val, Point<Pixels> pos, Window& w, App& a) mutable -> bool {
            const auto& val = std::any_cast<const RawP&>(any_val);
            if constexpr (std::is_invocable_v<PredFn&, const RawP&, Point<Pixels>, Window&, App&>) {
                return cb(val, pos, w, a);
            } else if constexpr (std::is_invocable_v<PredFn&, const RawP&, Window&, App&>) {
                return cb(val, w, a);
            } else {
                return cb(val);
            }
        };
        return std::forward<Self>(self);
    }

    template <typename Payload, typename Self, StyleRefinementBuilder StyleFn>
    Self&& drag_over(this Self&& self, StyleFn&& style_fn) {
        using RawP = std::remove_cvref_t<Payload>;
        auto& spec = self.div_data().ensure_drop_spec(std::type_index(typeid(RawP)));
        spec.drag_over_style = make_style_refinement(std::forward<StyleFn>(style_fn));
        return std::forward<Self>(self);
    }
};

class Div : public DivCommon {
public:
    Div() = default;

    Style& style() noexcept { return data_.style; }
    const Style& style() const noexcept { return data_.style; }

    std::vector<AnyElement>& children_mut() noexcept { return data_.children; }
    const std::vector<AnyElement>& children() const noexcept { return data_.children; }

    detail::DivData& div_data() noexcept { return data_; }
    const detail::DivData& div_data() const noexcept { return data_; }

    Stateful<Div> id(ElementId eid) && noexcept;
    Stateful<Div> id(std::string_view name) && noexcept;
    Stateful<Div> id(std::string_view name, std::uint64_t index) && noexcept;

    LayoutId request_layout(FrameContext& cx) { return data_.request_layout(cx); }
    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) { data_.prepaint(bounds, cx); }
    void paint(Bounds<Pixels> bounds, FrameContext& cx) { data_.paint(bounds, cx); }

private:
    template <typename E>
    friend class Stateful;

    detail::DivData data_{};
};

template <>
class Stateful<Div> : public DivCommon {
public:
    Stateful(detail::DivData data, ElementId eid) noexcept : data_(std::move(data)) {
        data_.element_id = eid;
    }

    ElementId element_id() const noexcept { return data_.element_id; }

    Style& style() noexcept { return data_.style; }
    const Style& style() const noexcept { return data_.style; }

    std::vector<AnyElement>& children_mut() noexcept { return data_.children; }
    const std::vector<AnyElement>& children() const noexcept { return data_.children; }

    detail::DivData& div_data() noexcept { return data_; }
    const detail::DivData& div_data() const noexcept { return data_; }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const ClickEvent&, Window&, App&>
    Self&& on_click(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.data_.on_click = {};
                return std::forward<Self>(self);
            }
        }
        self.data_.on_click = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, bool, Window&, App&>
    Self&& on_hover(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.data_.on_hover = {};
                return std::forward<Self>(self);
            }
        }
        self.data_.on_hover = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseDownEvent&, Bounds<Pixels>, Window&, App&>
    Self&& on_mouse_down_bounds(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.data_.on_mouse_down_bounds = {};
                return std::forward<Self>(self);
            }
        }
        self.data_.on_mouse_down_bounds = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires std::is_invocable_v<Fn&, const MouseMoveEvent&, Bounds<Pixels>, Window&, App&>
    Self&& on_pointer_drag(this Self&& self, Fn&& fn) {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!fn) {
                self.data_.on_pointer_drag = {};
                return std::forward<Self>(self);
            }
        }
        self.data_.on_pointer_drag = std::forward<Fn>(fn);
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& overflow_y_scroll(this Self&& self) noexcept {
        self.data_.style.overflow_y = Overflow::Scroll;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& overflow_x_scroll(this Self&& self) noexcept {
        self.data_.style.overflow_x = Overflow::Scroll;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& overflow_scroll(this Self&& self) noexcept {
        self.data_.style.overflow_x = Overflow::Scroll;
        self.data_.style.overflow_y = Overflow::Scroll;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& track_scroll(this Self&& self, ScrollHandle handle) noexcept {
        self.data_.explicit_scroll_handle = std::move(handle);
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& show_scrollbar(this Self&& self, bool show = true) noexcept {
        self.data_.show_scrollbar = show;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& scrollbar_gutter(this Self&& self, Pixels gutter) noexcept {
        self.data_.scrollbar_gutter = Pixels{std::max(0.0f, gutter.value)};
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& scrollbar_color(this Self&& self, Hsla color) noexcept {
        self.data_.scrollbar_color = color;
        return std::forward<Self>(self);
    }

    template <typename Self>
    Self&& animate_bounds(
        this Self&& self,
        std::chrono::milliseconds dur = std::chrono::milliseconds{175}) noexcept {
        self.data_.animate_layout_bounds = true;
        self.data_.animate_layout_duration = dur;
        return std::forward<Self>(self);
    }

    template <typename Self, typename Fn>
        requires requires(Fn& f, Window& w, App& a) {
            { f(w, a) } -> IntoElement;
        }
    Self&& tooltip(this Self&& self, Fn&& fn) {
        self.data_.tooltip_builder = [cb = std::forward<Fn>(fn)](Window& w, App& a) mutable -> AnyElement {
            return into_any_element(cb(w, a));
        };
        return std::forward<Self>(self);
    }

    template <typename Payload, typename Self, typename PreviewFn>
    Self&& on_drag(this Self&& self, Payload payload, PreviewFn&& preview_fn) {
        using RawP = std::remove_cvref_t<Payload>;
        auto shared_payload = std::make_shared<RawP>(std::move(payload));
        self.data_.drag_source_init =
            [shared_payload, cb = std::forward<PreviewFn>(preview_fn)](
                ElementId source_id, Point<Pixels> start_pos) mutable -> TypedDragSession {
                TypedDragSession session;
                session.source_element_id = source_id;
                session.start_position = start_pos;
                session.current_position = start_pos;
                session.payload_type = std::type_index(typeid(RawP));
                session.payload = *shared_payload;
                session.build_preview =
                    [shared_payload, cb](Point<Pixels> pos, Window& w, App& a) mutable -> AnyElement {
                        if constexpr (std::is_invocable_v<PreviewFn&, const RawP&, Point<Pixels>, Window&, App&>) {
                            return into_any_element(cb(*shared_payload, pos, w, a));
                        } else {
                            return into_any_element(cb(*shared_payload, w, a));
                        }
                    };
                return session;
            };
        return std::forward<Self>(self);
    }

    LayoutId request_layout(FrameContext& cx) { return data_.request_layout(cx); }
    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) { data_.prepaint(bounds, cx); }
    void paint(Bounds<Pixels> bounds, FrameContext& cx) { data_.paint(bounds, cx); }

private:
    detail::DivData data_{};
};

inline Stateful<Div> Div::id(ElementId eid) && noexcept {
    return Stateful<Div>{std::move(data_), eid};
}

inline Stateful<Div> Div::id(std::string_view name) && noexcept {
    return Stateful<Div>{std::move(data_), ElementId::from_string(name)};
}

inline Stateful<Div> Div::id(std::string_view name, std::uint64_t index) && noexcept {
    return Stateful<Div>{std::move(data_), ElementId::indexed(name, index)};
}

inline Div div() {
    return Div{};
}

} // namespace cgui
