export module cgui:canvas_element;

import std;

import :geometry;
import :color;
import :app;
import :platform;
import :style;
import :layout;
import :hitbox;
import :text;
import :scene;
import :atlas;
import :element;

export namespace cgui {

class PaintLayer {
public:
    void invalidate() noexcept { key_.reset(); }

private:
    friend class PaintContext;
    struct Key {
        Bounds<Pixels> bounds;
        ContentMask clip;
        std::int32_t layer = 0;
        float scale = 1.0f;
        Pixels rem;
        std::uint64_t atlas_generation = 0;
        std::optional<Hsla> text_color;
        bool operator==(const Key&) const = default;
    };
    std::optional<Key> key_;
    Scene commands_;
};

class PaintContext {
public:
    PaintContext(Bounds<Pixels> bounds, FrameContext& cx) noexcept : bounds_(bounds), cx_(cx) {}

    Bounds<Pixels> bounds() const noexcept { return bounds_; }
    float scale_factor() const noexcept { return cx_.scale_factor(); }
    FrameContext& frame_context() noexcept { return cx_; }

    template <typename Fn>
    void cached(PaintLayer& layer, Fn&& paint) {
        auto& target = cx_.scene();
        const PaintLayer::Key key{bounds_, target.current_content_mask(), target.current_layer(), cx_.scale_factor(),
                                  cx_.rem_size(), cx_.atlas() ? cx_.atlas()->generation() : 0, cx_.paint_text_color_override()};
        const bool reuse = layer.key_ == key;
        if (!reuse) {
            layer.key_.reset();
            layer.commands_.clear();
            layer.commands_.push_override_content_mask(key.clip);
            layer.commands_.push_absolute_layer(key.layer);
            const bool reusable = cx_.paint_into(layer.commands_, std::forward<Fn>(paint));
            layer.commands_.pop_layer();
            layer.commands_.pop_content_mask();
            if (reusable) layer.key_ = key;
        }
        target.append_layer(layer.commands_, reuse);
    }

    void push_clip(Bounds<Pixels> rect, Pixels radius = px(0.0f)) {
        const float scale = cx_.scale_factor();
        cx_.scene().push_content_mask(
            ContentMask{rect.scale(scale), Corners<Pixels>::all(radius).scale(scale)});
    }

    void pop_clip() noexcept { cx_.scene().pop_content_mask(); }

    void fill_rect(Bounds<Pixels> rect, Hsla color, Pixels radius = px(0.0f)) {
        const float scale = cx_.scale_factor();
        Quad q;
        q.bounds = rect.scale(scale);
        q.corner_radii = Corners<Pixels>::all(radius).scale(scale);
        q.background = color.to_rgba();
        cx_.scene().insert_quad(q);
    }

    void fill_rect_bordered(
        Bounds<Pixels> rect,
        Hsla fill_color,
        Hsla border_color,
        Pixels border_width = px(1.0f),
        Pixels radius = px(0.0f)) {
        const float scale = cx_.scale_factor();
        Quad q;
        q.bounds = rect.scale(scale);
        q.corner_radii = Corners<Pixels>::all(radius).scale(scale);
        q.background = fill_color.to_rgba();
        q.border_color = border_color.to_rgba();
        q.border_widths = Edges<Pixels>::all(border_width).scale(scale);
        cx_.scene().insert_quad(q);
    }

    void stroke_rect(
        Bounds<Pixels> rect,
        Hsla border_color,
        Pixels border_width = px(1.0f),
        Pixels radius = px(0.0f)) {
        const float scale = cx_.scale_factor();
        Quad q;
        q.bounds = rect.scale(scale);
        q.corner_radii = Corners<Pixels>::all(radius).scale(scale);
        q.background = Rgba{0.0f, 0.0f, 0.0f, 0.0f};
        q.border_color = border_color.to_rgba();
        q.border_widths = Edges<Pixels>::all(border_width).scale(scale);
        cx_.scene().insert_quad(q);
    }

    void stroke_line(Point<Pixels> a, Point<Pixels> b, Pixels thickness, Hsla color) {
        const std::array<Point<Pixels>, 2> pts{a, b};
        stroke_polyline(pts, thickness, color);
    }

    void stroke_dashed_line(
        Point<Pixels> a,
        Point<Pixels> b,
        Pixels thickness,
        Hsla color,
        Pixels dash_len = px(4.0f),
        Pixels gap_len = px(3.0f)) {
        const float dx = b.x.value - a.x.value;
        const float dy = b.y.value - a.y.value;
        const float total = std::hypot(dx, dy);
        if (total < 1e-4f) {
            return;
        }
        const float ux = dx / total;
        const float uy = dy / total;
        const float step = std::max(1.0f, dash_len.value + gap_len.value);
        for (float d = 0.0f; d < total; d += step) {
            const float end_d = std::min(total, d + std::max(0.5f, dash_len.value));
            stroke_line(
                Point<Pixels>{px(a.x.value + ux * d), px(a.y.value + uy * d)},
                Point<Pixels>{px(a.x.value + ux * end_d), px(a.y.value + uy * end_d)},
                thickness,
                color);
        }
    }

    void stroke_polyline(std::span<const Point<Pixels>> points, Pixels thickness, Hsla color) {
        if (points.size() < 2) {
            return;
        }
        const float scale = cx_.scale_factor();
        const float stroke_px = std::max(0.05f, thickness.value * scale);
        constexpr float kAaWidth = 1.0f;

        Rgba core_col = color.to_rgba();
        float core_half = 0.0f;
        float outer_half = 0.0f;
        if (stroke_px >= kAaWidth) {
            core_half = (stroke_px - kAaWidth) * 0.5f;
            outer_half = core_half + kAaWidth;
        } else {
            core_half = 0.0f;
            outer_half = 0.5f * (stroke_px + kAaWidth);
            core_col.a *= std::clamp(stroke_px / kAaWidth, 0.0f, 1.0f);
        }
        if (core_col.a <= 1e-4f) {
            return;
        }
        const Rgba zero_col{core_col.r, core_col.g, core_col.b, 0.0f};

        struct Vec2 {
            float x = 0.0f;
            float y = 0.0f;
        };
        std::vector<Vec2> pts;
        pts.reserve(points.size());
        for (const auto& pt : points) {
            const Vec2 v{pt.x.value * scale, pt.y.value * scale};
            if (!pts.empty()) {
                const float dx = v.x - pts.back().x;
                const float dy = v.y - pts.back().y;
                if (dx * dx + dy * dy < 1e-4f) {
                    continue;
                }
            }
            pts.push_back(v);
        }
        if (pts.size() < 2) {
            return;
        }

        const std::size_t seg_count = pts.size() - 1;
        std::vector<Vec2> normals;
        normals.reserve(seg_count);
        for (std::size_t i = 0; i < seg_count; ++i) {
            const float dx = pts[i + 1].x - pts[i].x;
            const float dy = pts[i + 1].y - pts[i].y;
            const float len = std::hypot(dx, dy);
            normals.push_back(len > 1e-5f ? Vec2{-dy / len, dx / len} : Vec2{0.0f, 1.0f});
        }

        auto make_v = [](Vec2 p, Rgba c) noexcept -> PathVertex {
            return PathVertex{{ScaledPixels{p.x}, ScaledPixels{p.y}}, c};
        };

        Path path;
        const bool has_core = core_half > 1e-3f;
        path.vertices.reserve(seg_count * (has_core ? 18u : 12u) + 96u);

        auto push_quad = [&](Vec2 a, Rgba ca, Vec2 b, Rgba cb, Vec2 c, Rgba cc, Vec2 d, Rgba cd) {
            const PathVertex va = make_v(a, ca);
            const PathVertex vb = make_v(b, cb);
            const PathVertex vc = make_v(c, cc);
            const PathVertex vd = make_v(d, cd);
            path.vertices.insert(path.vertices.end(), {va, vb, vc, va, vc, vd});
        };

        auto push_cap = [&](Vec2 center, Vec2 dir_out, Vec2 nrm) {
            constexpr int kCapSteps = 6;
            const float step_ang = std::numbers::pi_v<float> / static_cast<float>(kCapSteps);
            auto cap_dir = [&](int k) noexcept -> Vec2 {
                const float ang = -0.5f * std::numbers::pi_v<float> + step_ang * static_cast<float>(k);
                const float ca = std::cos(ang);
                const float sa = std::sin(ang);
                return Vec2{dir_out.x * ca + nrm.x * sa, dir_out.y * ca + nrm.y * sa};
            };
            Vec2 d0 = cap_dir(0);
            for (int k = 1; k <= kCapSteps; ++k) {
                const Vec2 d1 = cap_dir(k);
                const Vec2 c0{center.x + d0.x * core_half, center.y + d0.y * core_half};
                const Vec2 c1{center.x + d1.x * core_half, center.y + d1.y * core_half};
                const Vec2 o0{center.x + d0.x * outer_half, center.y + d0.y * outer_half};
                const Vec2 o1{center.x + d1.x * outer_half, center.y + d1.y * outer_half};
                if (has_core) {
                    path.vertices.insert(path.vertices.end(),
                                         {make_v(center, core_col), make_v(c0, core_col), make_v(c1, core_col)});
                }
                push_quad(c0, core_col, o0, zero_col, o1, zero_col, c1, core_col);
                d0 = d1;
            }
        };

        // Precompute miter/bevel vertex offsets at each polyline point.
        struct JoinOffsets {
            Vec2 in_core_l{};
            Vec2 in_core_r{};
            Vec2 in_out_l{};
            Vec2 in_out_r{};
            Vec2 out_core_l{};
            Vec2 out_core_r{};
            Vec2 out_out_l{};
            Vec2 out_out_r{};
            bool beveled = false;
        };
        std::vector<JoinOffsets> joins(pts.size());
        auto set_straight = [&](JoinOffsets& j, Vec2 p, Vec2 n) noexcept {
            j.in_core_l = j.out_core_l = {p.x + n.x * core_half, p.y + n.y * core_half};
            j.in_core_r = j.out_core_r = {p.x - n.x * core_half, p.y - n.y * core_half};
            j.in_out_l = j.out_out_l = {p.x + n.x * outer_half, p.y + n.y * outer_half};
            j.in_out_r = j.out_out_r = {p.x - n.x * outer_half, p.y - n.y * outer_half};
        };

        set_straight(joins.front(), pts.front(), normals.front());
        set_straight(joins.back(), pts.back(), normals.back());

        constexpr float kMinMiterDot = -0.35f; // Bevel only on sharp bends (> ~110 deg)
        for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
            const Vec2 p = pts[i];
            const Vec2 n0 = normals[i - 1];
            const Vec2 n1 = normals[i];
            const float dot = n0.x * n1.x + n0.y * n1.y;
            if (dot >= kMinMiterDot) {
                const float inv = 1.0f / (1.0f + dot);
                const Vec2 m{(n0.x + n1.x) * inv, (n0.y + n1.y) * inv};
                joins[i].in_core_l = joins[i].out_core_l = {p.x + m.x * core_half, p.y + m.y * core_half};
                joins[i].in_core_r = joins[i].out_core_r = {p.x - m.x * core_half, p.y - m.y * core_half};
                joins[i].in_out_l = joins[i].out_out_l = {p.x + m.x * outer_half, p.y + m.y * outer_half};
                joins[i].in_out_r = joins[i].out_out_r = {p.x - m.x * outer_half, p.y - m.y * outer_half};
            } else {
                joins[i].beveled = true;
                joins[i].in_core_l = {p.x + n0.x * core_half, p.y + n0.y * core_half};
                joins[i].in_core_r = {p.x - n0.x * core_half, p.y - n0.y * core_half};
                joins[i].in_out_l = {p.x + n0.x * outer_half, p.y + n0.y * outer_half};
                joins[i].in_out_r = {p.x - n0.x * outer_half, p.y - n0.y * outer_half};
                joins[i].out_core_l = {p.x + n1.x * core_half, p.y + n1.y * core_half};
                joins[i].out_core_r = {p.x - n1.x * core_half, p.y - n1.y * core_half};
                joins[i].out_out_l = {p.x + n1.x * outer_half, p.y + n1.y * outer_half};
                joins[i].out_out_r = {p.x - n1.x * outer_half, p.y - n1.y * outer_half};
            }
        }

        // Emit continuous AA ribbon for each segment plus bevel bridges where needed.
        for (std::size_t i = 0; i < seg_count; ++i) {
            const auto& a = joins[i];
            const auto& b = joins[i + 1];
            if (has_core) {
                push_quad(a.out_core_l, core_col, a.out_core_r, core_col, b.in_core_r, core_col, b.in_core_l, core_col);
            }
            push_quad(a.out_out_l, zero_col, a.out_core_l, core_col, b.in_core_l, core_col, b.in_out_l, zero_col);
            push_quad(a.out_core_r, core_col, a.out_out_r, zero_col, b.in_out_r, zero_col, b.in_core_r, core_col);

            if (i + 1 < seg_count && joins[i + 1].beveled) {
                const auto& j = joins[i + 1];
                const Vec2 p = pts[i + 1];
                const Vec2 n0 = normals[i];
                const Vec2 n1 = normals[i + 1];
                const float cross = n0.x * n1.y - n0.y * n1.x;
                if (cross > 0.0f) {
                    if (has_core) {
                        path.vertices.insert(path.vertices.end(),
                                             {make_v(p, core_col), make_v(j.in_core_r, core_col), make_v(j.out_core_r, core_col)});
                    }
                    push_quad(j.in_core_r, core_col, j.in_out_r, zero_col, j.out_out_r, zero_col, j.out_core_r, core_col);
                } else {
                    if (has_core) {
                        path.vertices.insert(path.vertices.end(),
                                             {make_v(p, core_col), make_v(j.in_core_l, core_col), make_v(j.out_core_l, core_col)});
                    }
                    push_quad(j.in_out_l, zero_col, j.in_core_l, core_col, j.out_core_l, core_col, j.out_out_l, zero_col);
                }
            }
        }

        // Round AA end caps at start and end.
        const Vec2 n_start = normals.front();
        const Vec2 dir_start{-n_start.y, n_start.x}; // points backward along -tangent
        push_cap(pts.front(), dir_start, n_start);

        const Vec2 n_end = normals.back();
        const Vec2 dir_end{n_end.y, -n_end.x}; // points forward along +tangent
        push_cap(pts.back(), dir_end, n_end);

        cx_.scene().insert_path(std::move(path));
    }

    void stroke_arc(
        Point<Pixels> center,
        Pixels radius,
        float start_rad,
        float sweep_rad,
        Pixels thickness,
        Hsla color,
        int segments = 0) {
        const float r = radius.value;
        if (r <= 0.25f || std::abs(sweep_rad) < 1e-4f) {
            return;
        }
        const float scale = cx_.scale_factor();
        const float arc_len_px = std::abs(sweep_rad) * r * scale;
        const int steps = (segments > 0)
                              ? std::clamp(segments, 4, 128)
                              : std::clamp(static_cast<int>(std::ceil(arc_len_px / 2.5f)), 12, 72);
        std::vector<Point<Pixels>> pts;
        pts.reserve(static_cast<std::size_t>(steps) + 1u);
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float ang = start_rad + sweep_rad * t;
            pts.push_back(Point<Pixels>{
                px(center.x.value + std::cos(ang) * r),
                px(center.y.value + std::sin(ang) * r)});
        }
        stroke_polyline(pts, thickness, color);
    }

    void fill_area_under_polyline(
        std::span<const Point<Pixels>> points,
        Pixels baseline_y,
        Hsla top_color,
        Hsla bottom_color) {
        if (points.size() < 2) {
            return;
        }
        const float scale = cx_.scale_factor();
        const float base_y = baseline_y.value * scale;
        const Rgba c_top = top_color.to_rgba();
        const Rgba c_top_zero{c_top.r, c_top.g, c_top.b, 0.0f};
        const Rgba c_bot = bottom_color.to_rgba();

        Path path;
        path.vertices.reserve((points.size() - 1) * 12);
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const float x0 = points[i].x.value * scale;
            const float y0 = points[i].y.value * scale;
            const float x1 = points[i + 1].x.value * scale;
            const float y1 = points[i + 1].y.value * scale;

            const PathVertex t0{{ScaledPixels{x0}, ScaledPixels{y0}}, c_top};
            const PathVertex t1{{ScaledPixels{x1}, ScaledPixels{y1}}, c_top};
            const PathVertex b0{{ScaledPixels{x0}, ScaledPixels{base_y}}, c_bot};
            const PathVertex b1{{ScaledPixels{x1}, ScaledPixels{base_y}}, c_bot};
            path.vertices.insert(path.vertices.end(), {t0, t1, b1, t0, b1, b0});

            // 1px vertical AA feather above the top contour for smooth curve fills.
            const PathVertex f0{{ScaledPixels{x0}, ScaledPixels{y0 - 1.0f}}, c_top_zero};
            const PathVertex f1{{ScaledPixels{x1}, ScaledPixels{y1 - 1.0f}}, c_top_zero};
            path.vertices.insert(path.vertices.end(), {f0, f1, t1, f0, t1, t0});
        }
        cx_.scene().insert_path(std::move(path));
    }

    void fill_circle(Point<Pixels> center, Pixels radius, Hsla color) {
        const float r = radius.value;
        fill_rect(
            Bounds<Pixels>{
                Point<Pixels>{px(center.x.value - r), px(center.y.value - r)},
                Size<Pixels>{px(r * 2.0f), px(r * 2.0f)}},
            color,
            radius);
    }

    Size<Pixels> measure_text(std::string_view text_str, const TextStyle& style) {
        if (!cx_.text_system() || !cx_.atlas() || text_str.empty()) {
            return Size<Pixels>{px(0.0f), style.font_size};
        }
        return cx_.text_system()->layout_text(text_str, style, std::nullopt, cx_.scale_factor(), *cx_.atlas()).size;
    }

    void draw_text(
        Point<Pixels> origin,
        std::string_view text_str,
        const TextStyle& style,
        std::optional<Pixels> max_width = std::nullopt) {
        if (!cx_.text_system() || !cx_.atlas() || text_str.empty()) {
            return;
        }
        if (max_width.has_value() && max_width->value <= 4.0f) {
            return;
        }
        TextStyle effective = style;
        if (max_width.has_value()) {
            effective.ellipsis = true;
        }
        const float scale = cx_.scale_factor();
        const auto& shaped = cx_.text_system()->layout_text(text_str, effective, max_width, scale, *cx_.atlas());
        const Point<ScaledPixels> base{
            ScaledPixels{std::round(origin.x.value * scale)},
            ScaledPixels{std::round(origin.y.value * scale)}};
        const Rgba fg = effective.color.to_rgba();
        for (const auto& g : shaped.glyphs) {
            const Bounds<ScaledPixels> glyph_bounds{{base.x + g.position.x, base.y + g.position.y}, g.size};
            if (g.tile.kind == AtlasKind::Subpixel) {
                SubpixelSprite sp;
                sp.bounds = glyph_bounds;
                sp.tile = g.tile;
                sp.color = fg;
                sp.inv_gamma = g.inv_gamma;
                cx_.scene().insert_subpixel_sprite(sp);
            } else {
                MonochromeSprite sp;
                sp.bounds = glyph_bounds;
                sp.tile = g.tile;
                sp.color = fg;
                cx_.scene().insert_monochrome_sprite(sp);
            }
        }
    }

private:
    Bounds<Pixels> bounds_{};
    FrameContext& cx_;
};

class Canvas : public Styled {
public:
    using PaintFn = std::function<void(PaintContext&)>;

    explicit Canvas(PaintFn paint_fn) : paint_fn_(std::move(paint_fn)) {}

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    Canvas&& id(ElementId eid) && noexcept {
        element_id_ = eid;
        return std::move(*this);
    }

    Canvas&& id(std::string_view name) && noexcept {
        element_id_ = ElementId::from_string(name);
        return std::move(*this);
    }

    Canvas&& on_click(std::function<void(const ClickEvent&, Window&, App&)> fn) && {
        on_click_ = std::move(fn);
        return std::move(*this);
    }

    Canvas&& on_mouse_down(std::function<void(const MouseDownEvent&, Bounds<Pixels>, Window&, App&)> fn) && {
        on_mouse_down_ = std::move(fn);
        return std::move(*this);
    }

    Canvas&& on_mouse_up(std::function<void(const MouseUpEvent&, Bounds<Pixels>, Window&, App&)> fn) && {
        on_mouse_up_ = std::move(fn);
        return std::move(*this);
    }

    Canvas&& on_mouse_move(std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> fn) && {
        on_mouse_move_ = std::move(fn);
        return std::move(*this);
    }

    Canvas&& on_pointer_drag(std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> fn) && {
        on_pointer_drag_ = std::move(fn);
        return std::move(*this);
    }

    Canvas&& on_scroll_wheel(std::function<void(const ScrollWheelEvent&, Bounds<Pixels>, Window&, App&)> fn) && {
        on_scroll_wheel_ = std::move(fn);
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) { return cx.layout().request_layout(style_, {}); }

    void prepaint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style_.display == Display::None) {
            return;
        }
        FrameInput* inp = cx.input();
        if (!inp) {
            return;
        }
        const bool interactive =
            element_id_.valid() || style_.cursor.has_value() || static_cast<bool>(on_click_) ||
            static_cast<bool>(on_mouse_down_) || static_cast<bool>(on_mouse_up_) ||
            static_cast<bool>(on_mouse_move_) || static_cast<bool>(on_pointer_drag_) ||
            static_cast<bool>(on_scroll_wheel_);
        if (!interactive) {
            return;
        }

        const HitboxId hid = inp->hitboxes.insert(bounds, false, style_.cursor);

        if (on_mouse_down_ || on_pointer_drag_ || on_click_) {
            auto md = on_mouse_down_;
            auto drag_fn = on_pointer_drag_;
            const std::optional<CursorStyle> drag_cursor = style_.cursor;
            const ElementId eid = element_id_;
            const bool claims_click = static_cast<bool>(on_click_) || static_cast<bool>(on_pointer_drag_);
            inp->mouse_down_listeners.push_back(MouseDownListener{
                hid,
                DispatchPhase::Bubble,
                [md = std::move(md), drag_fn = std::move(drag_fn), drag_cursor, bounds, inp, eid, hid, claims_click](
                    const MouseDownEvent& ev, Window& win, App& app) {
                    if (ev.button == MouseButton::Left && claims_click && !inp->click_target_claimed) {
                        inp->click_target_claimed = true;
                        inp->active_element_id = eid;
                        inp->pressed_hitbox_id = hid;
                        inp->pressed_click_count = ev.click_count;
                        if (drag_fn) {
                            inp->begin_drag(bounds, drag_cursor, drag_fn);
                        }
                    }
                    if (md) {
                        md(ev, bounds, win, app);
                    }
                }});
        }

        if (on_mouse_up_ || on_click_) {
            auto mu = on_mouse_up_;
            auto clk = on_click_;
            const ElementId eid = element_id_;
            inp->mouse_up_listeners.push_back(MouseUpListener{
                hid,
                DispatchPhase::Bubble,
                [mu = std::move(mu), clk = std::move(clk), bounds, inp, eid, hid](
                    const MouseUpEvent& ev, Window& win, App& app) {
                    if (mu) {
                        mu(ev, bounds, win, app);
                    }
                    if (clk && ev.button == MouseButton::Left) {
                        const bool matched =
                            eid.valid() ? (inp->active_element_id == eid) : (inp->pressed_hitbox_id == hid);
                        if (matched) {
                            ClickEvent cev{ev.button, ev.position, ev.modifiers, inp->pressed_click_count, bounds};
                            clk(cev, win, app);
                            if (cev.propagation_stopped) {
                                ev.stop_propagation();
                            }
                        }
                    }
                }});
        }

        if (on_mouse_move_) {
            auto mm = on_mouse_move_;
            inp->mouse_move_listeners.push_back(MouseMoveListener{
                hid,
                DispatchPhase::Bubble,
                [mm = std::move(mm), bounds](const MouseMoveEvent& ev, Window& win, App& app) {
                    mm(ev, bounds, win, app);
                }});
        }

        if (on_scroll_wheel_) {
            auto sw = on_scroll_wheel_;
            inp->scroll_listeners.push_back(ScrollWheelListener{
                hid,
                DispatchPhase::Bubble,
                [sw = std::move(sw), bounds](const ScrollWheelEvent& ev, Window& win, App& app) {
                    sw(ev, bounds, win, app);
                }});
        }
    }

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (style_.display == Display::None || !paint_fn_) {
            return;
        }
        const float scale = cx.scale_factor();
        const Bounds<ScaledPixels> scaled = bounds.scale(scale);
        const Corners<ScaledPixels> radii = style_.corner_radii.scale(scale);
        if (style_.background.has_value() || (style_.border_widths.any_positive() && style_.border_color.has_value())) {
            Quad bg;
            bg.bounds = scaled;
            bg.corner_radii = radii;
            bg.background = style_.background.has_value() ? style_.background->opacity(style_.opacity).to_rgba()
                                                          : Rgba{0.0f, 0.0f, 0.0f, 0.0f};
            if (style_.border_color.has_value()) {
                bg.border_color = style_.border_color->opacity(style_.opacity).to_rgba();
                bg.border_widths = style_.border_widths.scale(scale);
            }
            cx.scene().insert_quad(bg);
        }
        if (style_.clips_content()) {
            cx.scene().push_content_mask(ContentMask{scaled, radii});
        }
        PaintContext paint_cx(bounds, cx);
        paint_fn_(paint_cx);
        if (style_.clips_content()) {
            cx.scene().pop_content_mask();
        }
    }

private:
    Style style_{};
    ElementId element_id_{};
    PaintFn paint_fn_;
    std::function<void(const ClickEvent&, Window&, App&)> on_click_;
    std::function<void(const MouseDownEvent&, Bounds<Pixels>, Window&, App&)> on_mouse_down_;
    std::function<void(const MouseUpEvent&, Bounds<Pixels>, Window&, App&)> on_mouse_up_;
    std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> on_mouse_move_;
    std::function<void(const MouseMoveEvent&, Bounds<Pixels>, Window&, App&)> on_pointer_drag_;
    std::function<void(const ScrollWheelEvent&, Bounds<Pixels>, Window&, App&)> on_scroll_wheel_;
};

inline Canvas canvas(Canvas::PaintFn paint_fn) {
    return Canvas{std::move(paint_fn)};
}

} // namespace cgui
