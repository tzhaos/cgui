export module cgui:svg_element;

import std;

import :geometry;
import :color;
import :style;
import :platform;
import :layout;
import :atlas;
import :hitbox;
import :scene;
import :element;
import :animation;

export namespace cgui {

enum class SvgFillRule : std::uint8_t {
    NonZero = 0,
    EvenOdd = 1,
};

using SvgRasterizer = std::function<bool(
    std::string_view svg_xml,
    std::int32_t width,
    std::int32_t height,
    std::vector<std::uint8_t>& out_pbgra)>;

} // namespace cgui

namespace cgui::detail {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Segment {
    Vec2 a{};
    Vec2 b{};
};

struct ParsedSvgPath {
    std::vector<Segment> stroke_segments;
    std::vector<Segment> closed_fill_segments;
};

inline std::uint64_t hash_bytes(std::string_view s, std::uint64_t seed = 14695981039346656037ull) noexcept {
    std::uint64_t h = seed;
    for (const char c : s) {
        h ^= static_cast<std::uint8_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

inline void skip_sep(std::string_view s, std::size_t& i) noexcept {
    while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ',')) {
        ++i;
    }
}

inline bool parse_float(std::string_view s, std::size_t& i, float& out) noexcept {
    skip_sep(s, i);
    if (i >= s.size()) {
        return false;
    }
    const char* begin = s.data() + i;
    char* end = nullptr;
    out = std::strtof(begin, &end);
    if (end == begin) {
        return false;
    }
    i = static_cast<std::size_t>(end - s.data());
    return true;
}

inline bool parse_flag(std::string_view s, std::size_t& i, int& out) noexcept {
    skip_sep(s, i);
    if (i < s.size() && (s[i] == '0' || s[i] == '1')) {
        out = (s[i] == '1') ? 1 : 0;
        ++i;
        return true;
    }
    float f = 0.0f;
    if (!parse_float(s, i, f)) {
        return false;
    }
    out = (std::abs(f) > 0.5f) ? 1 : 0;
    return true;
}

inline void append_svg_arc(
    std::vector<Segment>& stroke_segs,
    std::vector<Segment>& fill_segs,
    Vec2 p0,
    float rx,
    float ry,
    float x_axis_rot_deg,
    int large_arc,
    int sweep,
    Vec2 p1) {
    rx = std::abs(rx);
    ry = std::abs(ry);
    if ((std::abs(p0.x - p1.x) < 1e-5f && std::abs(p0.y - p1.y) < 1e-5f) || rx < 1e-5f || ry < 1e-5f) {
        stroke_segs.push_back(Segment{p0, p1});
        fill_segs.push_back(Segment{p0, p1});
        return;
    }

    const float phi = x_axis_rot_deg * (std::numbers::pi_v<float> / 180.0f);
    const float cos_phi = std::cos(phi);
    const float sin_phi = std::sin(phi);

    const float dx2 = (p0.x - p1.x) * 0.5f;
    const float dy2 = (p0.y - p1.y) * 0.5f;
    const float x1p = cos_phi * dx2 + sin_phi * dy2;
    const float y1p = -sin_phi * dx2 + cos_phi * dy2;

    float rx_sq = rx * rx;
    float ry_sq = ry * ry;
    const float x1p_sq = x1p * x1p;
    const float y1p_sq = y1p * y1p;

    const float lambda = x1p_sq / rx_sq + y1p_sq / ry_sq;
    if (lambda > 1.0f) {
        const float root = std::sqrt(lambda);
        rx *= root;
        ry *= root;
        rx_sq = rx * rx;
        ry_sq = ry * ry;
    }

    const float num = std::max(0.0f, rx_sq * ry_sq - rx_sq * y1p_sq - ry_sq * x1p_sq);
    const float den = std::max(1e-8f, rx_sq * y1p_sq + ry_sq * x1p_sq);
    const float sign = (large_arc == sweep) ? -1.0f : 1.0f;
    const float coef = sign * std::sqrt(num / den);

    const float cxp = coef * ((rx * y1p) / ry);
    const float cyp = coef * (-(ry * x1p) / rx);

    const float cx = cos_phi * cxp - sin_phi * cyp + (p0.x + p1.x) * 0.5f;
    const float cy = sin_phi * cxp + cos_phi * cyp + (p0.y + p1.y) * 0.5f;

    auto vec_angle = [](Vec2 u, Vec2 v) noexcept -> float {
        const float dot = u.x * v.x + u.y * v.y;
        const float det = u.x * v.y - u.y * v.x;
        return std::atan2(det, dot);
    };

    const Vec2 u{(x1p - cxp) / rx, (y1p - cyp) / ry};
    const Vec2 v{(-x1p - cxp) / rx, (-y1p - cyp) / ry};
    const float theta1 = vec_angle(Vec2{1.0f, 0.0f}, u);
    float dtheta = vec_angle(u, v);
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    if (sweep == 0 && dtheta > 0.0f) {
        dtheta -= kTwoPi;
    } else if (sweep != 0 && dtheta < 0.0f) {
        dtheta += kTwoPi;
    }

    const int steps = std::max(6, static_cast<int>(std::ceil(std::abs(dtheta) / (std::numbers::pi_v<float> / 12.0f))));
    Vec2 prev = p0;
    for (int s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const float ang = theta1 + dtheta * t;
        const float ca = std::cos(ang);
        const float sa = std::sin(ang);
        const Vec2 pt = (s == steps)
                            ? p1
                            : Vec2{
                                  cos_phi * rx * ca - sin_phi * ry * sa + cx,
                                  sin_phi * rx * ca + cos_phi * ry * sa + cy};
        stroke_segs.push_back(Segment{prev, pt});
        fill_segs.push_back(Segment{prev, pt});
        prev = pt;
    }
}

inline ParsedSvgPath parse_svg_path(std::string_view d) {
    ParsedSvgPath out;
    std::size_t i = 0;
    char cmd = 0;
    Vec2 cur{0.0f, 0.0f};
    Vec2 sub_start{0.0f, 0.0f};
    bool has_open_subpath = false;

    auto close_subpath_for_fill = [&]() {
        if (has_open_subpath && (std::abs(cur.x - sub_start.x) > 1e-5f || std::abs(cur.y - sub_start.y) > 1e-5f)) {
            out.closed_fill_segments.push_back(Segment{cur, sub_start});
        }
        has_open_subpath = false;
    };

    auto push_seg = [&](Vec2 a, Vec2 b) {
        out.stroke_segments.push_back(Segment{a, b});
        out.closed_fill_segments.push_back(Segment{a, b});
        has_open_subpath = true;
    };

    while (i < d.size()) {
        skip_sep(d, i);
        if (i >= d.size()) {
            break;
        }
        if (std::isalpha(static_cast<unsigned char>(d[i]))) {
            cmd = d[i++];
        }
        if (cmd == 0) {
            break;
        }

        const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
        const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));

        if (upper == 'Z') {
            if (std::abs(cur.x - sub_start.x) > 1e-5f || std::abs(cur.y - sub_start.y) > 1e-5f) {
                push_seg(cur, sub_start);
                cur = sub_start;
            }
            has_open_subpath = false;
            cmd = 0;
            continue;
        }

        if (upper == 'M' || upper == 'L') {
            float x = 0.0f;
            float y = 0.0f;
            if (!parse_float(d, i, x) || !parse_float(d, i, y)) {
                break;
            }
            const Vec2 next = rel ? Vec2{cur.x + x, cur.y + y} : Vec2{x, y};
            if (upper == 'M') {
                close_subpath_for_fill();
                sub_start = next;
                cur = next;
                cmd = rel ? 'l' : 'L';
            } else {
                push_seg(cur, next);
                cur = next;
            }
        } else if (upper == 'H') {
            float x = 0.0f;
            if (!parse_float(d, i, x)) {
                break;
            }
            const Vec2 next{rel ? cur.x + x : x, cur.y};
            push_seg(cur, next);
            cur = next;
        } else if (upper == 'V') {
            float y = 0.0f;
            if (!parse_float(d, i, y)) {
                break;
            }
            const Vec2 next{cur.x, rel ? cur.y + y : y};
            push_seg(cur, next);
            cur = next;
        } else if (upper == 'Q') {
            float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (!parse_float(d, i, x1) || !parse_float(d, i, y1) ||
                !parse_float(d, i, x2) || !parse_float(d, i, y2)) {
                break;
            }
            const Vec2 p0 = cur;
            const Vec2 p1 = rel ? Vec2{cur.x + x1, cur.y + y1} : Vec2{x1, y1};
            const Vec2 p2 = rel ? Vec2{cur.x + x2, cur.y + y2} : Vec2{x2, y2};
            Vec2 prev = p0;
            constexpr int kQuadBezierSteps = 10;
            for (int s = 1; s <= kQuadBezierSteps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(kQuadBezierSteps);
                const float u = 1.0f - t;
                const Vec2 pt{
                    u * u * p0.x + 2.0f * u * t * p1.x + t * t * p2.x,
                    u * u * p0.y + 2.0f * u * t * p1.y + t * t * p2.y};
                push_seg(prev, pt);
                prev = pt;
            }
            cur = p2;
        } else if (upper == 'C') {
            float x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
            if (!parse_float(d, i, x1) || !parse_float(d, i, y1) ||
                !parse_float(d, i, x2) || !parse_float(d, i, y2) ||
                !parse_float(d, i, x3) || !parse_float(d, i, y3)) {
                break;
            }
            const Vec2 p0 = cur;
            const Vec2 p1 = rel ? Vec2{cur.x + x1, cur.y + y1} : Vec2{x1, y1};
            const Vec2 p2 = rel ? Vec2{cur.x + x2, cur.y + y2} : Vec2{x2, y2};
            const Vec2 p3 = rel ? Vec2{cur.x + x3, cur.y + y3} : Vec2{x3, y3};
            Vec2 prev = p0;
            constexpr int kCubicBezierSteps = 12;
            for (int s = 1; s <= kCubicBezierSteps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(kCubicBezierSteps);
                const float u = 1.0f - t;
                const Vec2 pt{
                    u * u * u * p0.x + 3.0f * u * u * t * p1.x + 3.0f * u * t * t * p2.x + t * t * t * p3.x,
                    u * u * u * p0.y + 3.0f * u * u * t * p1.y + 3.0f * u * t * t * p2.y + t * t * t * p3.y};
                push_seg(prev, pt);
                prev = pt;
            }
            cur = p3;
        } else if (upper == 'A') {
            float rx = 0, ry = 0, rot = 0, x = 0, y = 0;
            int large_arc = 0, sweep = 0;
            if (!parse_float(d, i, rx) || !parse_float(d, i, ry) || !parse_float(d, i, rot) ||
                !parse_flag(d, i, large_arc) || !parse_flag(d, i, sweep) ||
                !parse_float(d, i, x) || !parse_float(d, i, y)) {
                break;
            }
            const Vec2 next = rel ? Vec2{cur.x + x, cur.y + y} : Vec2{x, y};
            append_svg_arc(out.stroke_segments, out.closed_fill_segments, cur, rx, ry, rot, large_arc, sweep, next);
            has_open_subpath = true;
            cur = next;
        } else {
            ++i;
        }
    }

    close_subpath_for_fill();
    return out;
}

inline float dist_to_segment(Vec2 p, Vec2 a, Vec2 b) noexcept {
    const float vx = b.x - a.x;
    const float vy = b.y - a.y;
    const float wx = p.x - a.x;
    const float wy = p.y - a.y;
    const float c1 = vx * wx + vy * wy;
    if (c1 <= 0.0f) {
        return std::hypot(p.x - a.x, p.y - a.y);
    }
    const float c2 = vx * vx + vy * vy;
    if (c2 <= c1) {
        return std::hypot(p.x - b.x, p.y - b.y);
    }
    const float t = c1 / c2;
    return std::hypot(p.x - (a.x + t * vx), p.y - (a.y + t * vy));
}

inline bool point_in_closed_segments(Vec2 p, const std::vector<Segment>& segs, SvgFillRule rule) noexcept {
    int winding = 0;
    for (const auto& s : segs) {
        if (s.a.y <= p.y) {
            if (s.b.y > p.y) {
                const float cross = (s.b.x - s.a.x) * (p.y - s.a.y) - (p.x - s.a.x) * (s.b.y - s.a.y);
                if (cross > 0.0f) {
                    ++winding;
                }
            }
        } else {
            if (s.b.y <= p.y) {
                const float cross = (s.b.x - s.a.x) * (p.y - s.a.y) - (p.x - s.a.x) * (s.b.y - s.a.y);
                if (cross < 0.0f) {
                    --winding;
                }
            }
        }
    }
    if (rule == SvgFillRule::EvenOdd) {
        return (winding & 1) != 0;
    }
    return winding != 0;
}

inline std::vector<std::uint8_t> rasterize_svg_path(
    std::string_view d,
    float viewbox,
    bool do_fill,
    SvgFillRule fill_rule,
    float stroke_width,
    float angle_rad,
    std::int32_t w,
    std::int32_t h) {
    const ParsedSvgPath parsed = parse_svg_path(d);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0u);
    if ((parsed.stroke_segments.empty() && parsed.closed_fill_segments.empty()) || w <= 0 || h <= 0) {
        return buf;
    }

    const float sx = static_cast<float>(w) / std::max(1.0f, viewbox);
    const float sy = static_cast<float>(h) / std::max(1.0f, viewbox);
    const bool do_stroke = stroke_width > 0.01f;
    const float half_stroke = do_stroke ? std::max(0.45f, stroke_width * 0.5f * std::min(sx, sy)) : 0.0f;
    const float cx_vb = viewbox * 0.5f;
    const float cy_vb = viewbox * 0.5f;
    const float ca = std::cos(angle_rad);
    const float sa = std::sin(angle_rad);

    auto xform = [&](Vec2 v) noexcept -> Vec2 {
        if (std::abs(angle_rad) > 1e-5f) {
            const float dx = v.x - cx_vb;
            const float dy = v.y - cy_vb;
            v.x = cx_vb + dx * ca - dy * sa;
            v.y = cy_vb + dx * sa + dy * ca;
        }
        return Vec2{v.x * sx, v.y * sy};
    };

    std::vector<Segment> stroke_scaled;
    if (do_stroke) {
        stroke_scaled.reserve(parsed.stroke_segments.size());
        for (const auto& s : parsed.stroke_segments) {
            stroke_scaled.push_back(Segment{xform(s.a), xform(s.b)});
        }
    }

    std::vector<Segment> fill_scaled;
    if (do_fill) {
        fill_scaled.reserve(parsed.closed_fill_segments.size());
        for (const auto& s : parsed.closed_fill_segments) {
            fill_scaled.push_back(Segment{xform(s.a), xform(s.b)});
        }
    }

    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            float stroke_cov = 0.0f;
            if (do_stroke && !stroke_scaled.empty()) {
                const Vec2 p{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
                float min_d = 1e6f;
                for (const auto& s : stroke_scaled) {
                    min_d = std::min(min_d, dist_to_segment(p, s.a, s.b));
                }
                stroke_cov = std::clamp(half_stroke + 0.5f - min_d, 0.0f, 1.0f);
            }

            float fill_cov = 0.0f;
            if (do_fill && !fill_scaled.empty()) {
                int hits = 0;
                for (int sy_i = 0; sy_i < 4; ++sy_i) {
                    const float py = static_cast<float>(y) + (static_cast<float>(sy_i) + 0.5f) * 0.25f;
                    for (int sx_i = 0; sx_i < 4; ++sx_i) {
                        const float px_sub = static_cast<float>(x) + (static_cast<float>(sx_i) + 0.5f) * 0.25f;
                        if (point_in_closed_segments(Vec2{px_sub, py}, fill_scaled, fill_rule)) {
                            ++hits;
                        }
                    }
                }
                fill_cov = static_cast<float>(hits) / 16.0f;
            }

            const float cov = std::max(stroke_cov, fill_cov);
            buf[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::lround(cov * 255.0f));
        }
    }
    return buf;
}

inline std::mutex& svg_rasterizer_mutex() {
    static std::mutex m;
    return m;
}

inline SvgRasterizer& svg_rasterizer_storage() {
    static SvgRasterizer fn;
    return fn;
}

std::vector<std::uint8_t> rasterize_svg_document_polychrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h);

std::vector<std::uint8_t> rasterize_svg_document_monochrome(
    std::string_view svg_xml,
    std::int32_t w,
    std::int32_t h);

} // namespace cgui::detail

export namespace cgui {

inline void set_svg_rasterizer(SvgRasterizer rasterizer) {
    std::lock_guard lock(detail::svg_rasterizer_mutex());
    detail::svg_rasterizer_storage() = std::move(rasterizer);
}

inline SvgRasterizer get_svg_rasterizer() {
    std::lock_guard lock(detail::svg_rasterizer_mutex());
    return detail::svg_rasterizer_storage();
}

class SvgElement : public Styled {
public:
    explicit SvgElement(std::string path_d, float viewbox = 24.0f, float stroke_width = 2.0f)
        : path_d_(std::move(path_d)), viewbox_(viewbox), stroke_width_(stroke_width) {
        style_.width = Length::px(16.0f);
        style_.height = Length::px(16.0f);
    }

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    SvgElement&& stroke(float width) && noexcept {
        stroke_width_ = width;
        explicit_stroke_ = true;
        return std::move(*this);
    }

    SvgElement&& fill(bool enabled = true) && noexcept {
        filled_ = enabled;
        if (enabled && !explicit_stroke_) {
            stroke_width_ = 0.0f;
        }
        return std::move(*this);
    }

    SvgElement&& fill(Hsla color) && noexcept {
        filled_ = true;
        fill_color_ = color;
        if (!explicit_stroke_) {
            stroke_width_ = 0.0f;
        }
        return std::move(*this);
    }

    SvgElement&& fill_rule(SvgFillRule rule) && noexcept {
        fill_rule_ = rule;
        return std::move(*this);
    }

    SvgElement&& rotation_rad(float rad) && noexcept {
        rotation_rad_ = rad;
        return std::move(*this);
    }

    SvgElement&& rotate_turns(float turns) && noexcept {
        rotation_rad_ = turns * 2.0f * std::numbers::pi_v<float>;
        return std::move(*this);
    }

    template <typename Fn>
    AnimationElement<SvgElement> with_animation(ElementId anim_id, Animation anim, Fn&& fn) && {
        return cgui::with_animation(std::move(*this), anim_id, std::move(anim), std::forward<Fn>(fn));
    }

    template <typename Fn>
    AnimationElement<SvgElement> with_animation(std::string_view anim_name, Animation anim, Fn&& fn) && {
        return cgui::with_animation(std::move(*this), anim_name, std::move(anim), std::forward<Fn>(fn));
    }

    LayoutId request_layout(FrameContext& cx) {
        resolved_color_ = fill_color_.value_or(style_.text_color.value_or(cx.current_text_style().color));
        return cx.layout().request_layout(style_, {});
    }

    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (!cx.atlas() || bounds.is_empty()) {
            return;
        }
        const float scale = cx.scale_factor();
        const Bounds<ScaledPixels> scaled = bounds.scale(scale);
        const std::int32_t pw =
            std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(scaled.size.width.value)));
        const std::int32_t ph =
            std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(scaled.size.height.value)));

        constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
        float norm_turns = std::fmod(rotation_rad_ / kTwoPi, 1.0f);
        if (norm_turns < 0.0f) {
            norm_turns += 1.0f;
        }
        const std::uint32_t angle_step = static_cast<std::uint32_t>(std::lround(norm_turns * 60.0f)) % 60u;
        const float quantized_rad = (static_cast<float>(angle_step) / 60.0f) * kTwoPi;

        const std::uint64_t h1 = detail::hash_bytes(path_d_) ^ std::bit_cast<std::uint32_t>(viewbox_);
        const std::uint64_t fill_bits =
            (filled_ ? 0x8000000000000000ull : 0ull) ^
            (static_cast<std::uint64_t>(static_cast<std::uint8_t>(fill_rule_)) << 58);
        const std::uint64_t h2 =
            fill_bits ^
            (static_cast<std::uint64_t>(pw) << 40) ^
            (static_cast<std::uint64_t>(ph) << 20) ^
            (static_cast<std::uint64_t>(angle_step) << 12) ^
            static_cast<std::uint64_t>(std::lround(stroke_width_ * 100.0f));
        const AtlasKey key{h1 ^ 0x5356475F50415448ull, h2};

        AtlasTile tile;
        if (const auto existing = cx.atlas()->get(key)) {
            tile = *existing;
        } else {
            const auto pixels = detail::rasterize_svg_path(
                path_d_, viewbox_, filled_, fill_rule_, stroke_width_, quantized_rad, pw, ph);
            tile = cx.atlas()->insert(key, AtlasKind::Monochrome, {DevicePixels{pw}, DevicePixels{ph}}, pixels);
        }

        if (tile.valid()) {
            const Hsla effective_color = cx.paint_text_color_override().value_or(resolved_color_);
            MonochromeSprite sp;
            sp.bounds = scaled;
            sp.tile = tile;
            sp.color = effective_color.opacity(style_.opacity).to_rgba();
            cx.scene().insert_monochrome_sprite(sp);
        }
    }

private:
    std::string path_d_;
    float viewbox_ = 24.0f;
    float stroke_width_ = 2.0f;
    bool explicit_stroke_ = false;
    bool filled_ = false;
    SvgFillRule fill_rule_ = SvgFillRule::NonZero;
    std::optional<Hsla> fill_color_;
    float rotation_rad_ = 0.0f;
    Style style_{};
    Hsla resolved_color_ = white();
};

inline SvgElement svg_path(std::string_view d, float viewbox = 24.0f, float stroke_width = 2.0f) {
    return SvgElement{std::string{d}, viewbox, stroke_width};
}

inline SvgElement svg_filled(std::string_view d, float viewbox = 24.0f) {
    return SvgElement{std::string{d}, viewbox, 0.0f}.fill(true);
}

enum class SvgColorMode : std::uint8_t {
    Monochrome,
    Polychrome,
};

// Full SVG document element backed by native Direct2D SVG rasterization + permanent cgui Atlas caching.
// Monochrome mode rasterizes analytical alpha coverage and tints dynamically via text_color().
// Polychrome mode preserves multi-color SVG fills/strokes/rounded rects as straight-BGRA PolychromeSprite.
class SvgDocumentElement : public Styled {
public:
    explicit SvgDocumentElement(std::string_view svg_xml, SvgColorMode mode = SvgColorMode::Monochrome)
        : svg_xml_(svg_xml), mode_(mode) {
        style_.width = Length::px(16.0f);
        style_.height = Length::px(16.0f);
    }

    explicit SvgDocumentElement(std::string svg_xml, SvgColorMode mode = SvgColorMode::Monochrome)
        : owned_xml_(std::move(svg_xml)), svg_xml_(owned_xml_), mode_(mode) {
        style_.width = Length::px(16.0f);
        style_.height = Length::px(16.0f);
    }

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    SvgDocumentElement&& monochrome() && noexcept {
        mode_ = SvgColorMode::Monochrome;
        return std::move(*this);
    }

    SvgDocumentElement&& polychrome() && noexcept {
        mode_ = SvgColorMode::Polychrome;
        return std::move(*this);
    }

    SvgDocumentElement&& color(Hsla col) && noexcept {
        tint_color_ = col;
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        resolved_color_ = tint_color_.value_or(style_.text_color.value_or(cx.current_text_style().color));
        return cx.layout().request_layout(style_, {});
    }

    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (!cx.atlas() || bounds.is_empty() || svg_xml_.empty()) {
            return;
        }
        const float scale = cx.scale_factor();
        const Bounds<ScaledPixels> scaled = bounds.scale(scale);
        const std::int32_t pw =
            std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(scaled.size.width.value)));
        const std::int32_t ph =
            std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(scaled.size.height.value)));

        const std::uint64_t h1 = detail::hash_bytes(svg_xml_) ^ 0x5356475F444F435FuLL;
        const std::uint64_t mode_bit = (mode_ == SvgColorMode::Polychrome) ? (1ull << 62) : 0ull;
        const std::uint64_t h2 =
            mode_bit ^
            (static_cast<std::uint64_t>(pw) << 32) ^
            static_cast<std::uint64_t>(ph);
        const AtlasKey key{h1, h2};

        if (mode_ == SvgColorMode::Polychrome) {
            AtlasTile tile;
            if (const auto existing = cx.atlas()->get(key)) {
                tile = *existing;
            } else {
                const auto bgra = detail::rasterize_svg_document_polychrome(svg_xml_, pw, ph);
                if (!bgra.empty()) {
                    tile = cx.atlas()->insert(key, AtlasKind::Polychrome, {DevicePixels{pw}, DevicePixels{ph}}, bgra);
                }
            }
            if (tile.valid()) {
                PolychromeSprite sp;
                sp.bounds = scaled;
                sp.corner_radii = style_.corner_radii.scale(scale);
                sp.tile = tile;
                sp.opacity = style_.opacity;
                cx.scene().insert_polychrome_sprite(sp);
            }
        } else {
            AtlasTile tile;
            if (const auto existing = cx.atlas()->get(key)) {
                tile = *existing;
            } else {
                const auto alpha = detail::rasterize_svg_document_monochrome(svg_xml_, pw, ph);
                if (!alpha.empty()) {
                    tile = cx.atlas()->insert(key, AtlasKind::Monochrome, {DevicePixels{pw}, DevicePixels{ph}}, alpha);
                }
            }
            if (tile.valid()) {
                const Hsla effective_color = cx.paint_text_color_override().value_or(resolved_color_);
                MonochromeSprite sp;
                sp.bounds = scaled;
                sp.tile = tile;
                sp.color = effective_color.opacity(style_.opacity).to_rgba();
                cx.scene().insert_monochrome_sprite(sp);
            }
        }
    }

private:
    std::string owned_xml_;
    std::string_view svg_xml_;
    SvgColorMode mode_ = SvgColorMode::Monochrome;
    std::optional<Hsla> tint_color_;
    Hsla resolved_color_ = white();
    Style style_{};
};

inline SvgDocumentElement svg_document(std::string_view svg_xml, SvgColorMode mode = SvgColorMode::Monochrome) {
    return SvgDocumentElement{svg_xml, mode};
}

inline SvgDocumentElement svg_icon_doc(std::string_view svg_xml) {
    return SvgDocumentElement{svg_xml, SvgColorMode::Monochrome};
}

inline SvgDocumentElement svg_image(std::string_view svg_xml) {
    return SvgDocumentElement{svg_xml, SvgColorMode::Polychrome};
}

class ImageElement : public Styled {
public:
    ImageElement(AtlasKey cache_key, Size<DevicePixels> pixel_size, std::vector<std::uint8_t> bgra_pixels)
        : key_(cache_key), pixel_size_(pixel_size), pixels_(std::move(bgra_pixels)) {
        style_.width = Length::px(static_cast<float>(pixel_size.width.value));
        style_.height = Length::px(static_cast<float>(pixel_size.height.value));
    }

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    ImageElement&& grayscale(bool v = true) && noexcept {
        grayscale_ = v;
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) { return cx.layout().request_layout(style_, {}); }
    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (!cx.atlas() || bounds.is_empty()) {
            return;
        }
        AtlasTile tile;
        if (const auto existing = cx.atlas()->get(key_)) {
            tile = *existing;
        } else {
            tile = cx.atlas()->insert(key_, AtlasKind::Polychrome, pixel_size_, pixels_);
        }
        if (tile.valid()) {
            const float scale = cx.scale_factor();
            PolychromeSprite sp;
            sp.bounds = bounds.scale(scale);
            sp.corner_radii = style_.corner_radii.scale(scale);
            sp.tile = tile;
            sp.opacity = style_.opacity;
            sp.grayscale = grayscale_;
            cx.scene().insert_polychrome_sprite(sp);
        }
    }

private:
    AtlasKey key_{};
    Size<DevicePixels> pixel_size_{};
    std::vector<std::uint8_t> pixels_;
    Style style_{};
    bool grayscale_ = false;
};

using SharedBgraPixels = std::shared_ptr<const std::vector<std::uint8_t>>;

class ExternalTextureElement : public Styled {
public:
    explicit ExternalTextureElement(void* native_srv, RendererBackend backend = RendererBackend::D3D11,
                                    std::shared_ptr<void> owner = {}) noexcept
        : native_srv_(native_srv), native_backend_(backend), native_owner_(std::move(owner)) {
        style_.width = Length::percent(100.0f);
        style_.height = Length::percent(100.0f);
    }

    Style& style() noexcept { return style_; }
    const Style& style() const noexcept { return style_; }

    ExternalTextureElement&& fallback_bgra(AtlasKey key, Size<DevicePixels> size, std::vector<std::uint8_t> pixels) && {
        return std::move(*this).fallback_bgra(key, size, std::make_shared<const std::vector<std::uint8_t>>(std::move(pixels)));
    }

    ExternalTextureElement&& fallback_bgra(AtlasKey key, Size<DevicePixels> size, SharedBgraPixels pixels) && {
        fallback_key_ = key;
        fallback_size_ = size;
        fallback_pixels_ = std::move(pixels);
        return std::move(*this);
    }

    ExternalTextureElement&& uv_bounds(Bounds<float> uv) && noexcept {
        uv_bounds_ = uv;
        return std::move(*this);
    }

    ExternalTextureElement&& channel_mode(TextureChannelMode mode) && noexcept {
        channel_mode_ = mode;
        return std::move(*this);
    }

    ExternalTextureElement&& filter_mode(TextureFilterMode mode) && noexcept {
        filter_mode_ = mode;
        return std::move(*this);
    }

    ExternalTextureElement&& exposure(float exp_val) && noexcept {
        exposure_ = exp_val;
        return std::move(*this);
    }

    ExternalTextureElement&& checkerboard(bool enabled = true) && noexcept {
        checkerboard_ = enabled;
        return std::move(*this);
    }

    ExternalTextureElement&& preserve_aspect(bool enabled = true) && noexcept {
        preserve_aspect_ = enabled;
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) { return cx.layout().request_layout(style_, {}); }
    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if ((!native_srv_ && !fallback_pixels_) || bounds.is_empty() || style_.display == Display::None || style_.opacity <= 0.0f) {
            return;
        }
        const float scale = cx.scale_factor();
        Bounds<Pixels> draw_bounds = bounds;
        if (preserve_aspect_ && fallback_size_.width.value > 0 && fallback_size_.height.value > 0 &&
            bounds.size.width.value > 0.0f && bounds.size.height.value > 0.0f) {
            const float tex_ar = static_cast<float>(fallback_size_.width.value) /
                                 static_cast<float>(fallback_size_.height.value);
            const float box_ar = bounds.size.width.value / bounds.size.height.value;
            if (box_ar > tex_ar) {
                const float fit_w = bounds.size.height.value * tex_ar;
                draw_bounds.origin.x = Pixels{bounds.origin.x.value + (bounds.size.width.value - fit_w) * 0.5f};
                draw_bounds.size.width = Pixels{fit_w};
            } else if (box_ar < tex_ar) {
                const float fit_h = bounds.size.width.value / tex_ar;
                draw_bounds.origin.y = Pixels{bounds.origin.y.value + (bounds.size.height.value - fit_h) * 0.5f};
                draw_bounds.size.height = Pixels{fit_h};
            }
        }
        ExternalTextureQuad ext;
        ext.bounds = draw_bounds.scale(scale);
        ext.corner_radii = style_.corner_radii.scale(scale);
        ext.native_srv = native_srv_;
        ext.native_backend = native_backend_;
        ext.native_owner = native_owner_;
        if (fallback_pixels_ && cx.atlas()) {
            ext.fallback_tile = cx.atlas()->insert(fallback_key_, AtlasKind::Polychrome, fallback_size_, *fallback_pixels_);
        }
        ext.uv_bounds = uv_bounds_;
        ext.opacity = style_.opacity;
        ext.exposure = exposure_;
        ext.channel_mode = channel_mode_;
        ext.filter_mode = filter_mode_;
        ext.checkerboard_bg = checkerboard_;
        cx.scene().insert_external_texture(ext);
    }

private:
    void* native_srv_ = nullptr;
    RendererBackend native_backend_;
    std::shared_ptr<void> native_owner_;
    AtlasKey fallback_key_{};
    Size<DevicePixels> fallback_size_{};
    SharedBgraPixels fallback_pixels_;
    Bounds<float> uv_bounds_{Point<float>{0.0f, 0.0f}, Size<float>{1.0f, 1.0f}};
    TextureChannelMode channel_mode_ = TextureChannelMode::Rgba;
    TextureFilterMode filter_mode_ = TextureFilterMode::Linear;
    float exposure_ = 1.0f;
    bool checkerboard_ = false;
    bool preserve_aspect_ = false;
    Style style_{};
};

inline ExternalTextureElement external_texture(void* native_srv, RendererBackend backend = RendererBackend::D3D11,
                                               std::shared_ptr<void> owner = {}) noexcept {
    return ExternalTextureElement{native_srv, backend, std::move(owner)};
}

} // namespace cgui
