export module cgui:text_element;

import std;

import :geometry;
import :color;
import :style;
import :layout;
import :atlas;
import :text;
import :scene;
import :element;

export namespace cgui {

namespace text_paint_detail {

inline void paint_shaped_text(
    const ShapedText& shaped,
    const TextStyle& resolved_style,
    Bounds<Pixels> bounds,
    FrameContext& cx,
    bool ignore_parent_color_override_for_highlights = true) {
    const float scale = cx.scale_factor();
    const Point<ScaledPixels> origin{
        ScaledPixels{std::round(bounds.origin.x.value * scale)},
        ScaledPixels{std::round(bounds.origin.y.value * scale)}};
    const std::optional<Hsla> hover_override = cx.paint_text_color_override();
    const Hsla base_color = hover_override.value_or(resolved_style.color);
    const Rgba base_fg = base_color.to_rgba();

    for (const auto& bgq : shaped.background_quads) {
        Quad q;
        q.bounds = Bounds<ScaledPixels>{
            Point<ScaledPixels>{origin.x + bgq.bounds.origin.x, origin.y + bgq.bounds.origin.y},
            bgq.bounds.size};
        q.corner_radii = Corners<ScaledPixels>::all(ScaledPixels{2.0f * scale});
        q.background = bgq.color.to_rgba();
        cx.scene().insert_quad(q);
    }

    for (const auto& g : shaped.glyphs) {
        const Bounds<ScaledPixels> glyph_bounds{
            Point<ScaledPixels>{origin.x + g.position.x, origin.y + g.position.y},
            g.size};
        const Rgba glyph_color =
            (g.color_override.has_value() && (ignore_parent_color_override_for_highlights || !hover_override.has_value()))
                ? g.color_override->to_rgba()
                : base_fg;
        if (g.tile.kind == AtlasKind::Subpixel) {
            SubpixelSprite sp;
            sp.bounds = glyph_bounds;
            sp.tile = g.tile;
            sp.color = glyph_color;
            sp.inv_gamma = g.inv_gamma;
            cx.scene().insert_subpixel_sprite(sp);
        } else {
            MonochromeSprite sp;
            sp.bounds = glyph_bounds;
            sp.tile = g.tile;
            sp.color = glyph_color;
            cx.scene().insert_monochrome_sprite(sp);
        }
    }

    if (!shaped.underline_spans.empty()) {
        for (const auto& us : shaped.underline_spans) {
            Underline ul;
            ul.bounds = Bounds<ScaledPixels>{
                Point<ScaledPixels>{origin.x + us.bounds.origin.x, origin.y + us.bounds.origin.y},
                us.bounds.size};
            ul.thickness = ScaledPixels{std::max(1.0f, scale)};
            ul.color = us.color_override.has_value() ? us.color_override->to_rgba() : base_fg;
            ul.wavy = us.wavy;
            cx.scene().insert_underline(ul);
        }
    } else if (resolved_style.underline) {
        const Rgba ul_color =
            resolved_style.underline_color.has_value() ? resolved_style.underline_color->to_rgba() : base_fg;
        for (const auto& ub : shaped.underline_bounds) {
            Underline ul;
            ul.bounds = Bounds<ScaledPixels>{
                Point<ScaledPixels>{origin.x + ub.origin.x, origin.y + ub.origin.y},
                ub.size};
            ul.thickness = ScaledPixels{std::max(1.0f, scale)};
            ul.color = ul_color;
            ul.wavy = resolved_style.wavy_underline;
            cx.scene().insert_underline(ul);
        }
    }
}

} // namespace text_paint_detail

class TextElement {
public:
    explicit TextElement(std::string content) : text_(std::move(content)) {}

    TextElement&& color(Hsla c) && noexcept {
        color_override_ = c;
        return std::move(*this);
    }

    TextElement&& size(Pixels s) && noexcept {
        size_override_ = s;
        return std::move(*this);
    }

    TextElement&& weight(FontWeight w) && noexcept {
        weight_override_ = w;
        return std::move(*this);
    }

    TextElement&& font_family(std::string family) && {
        family_override_ = std::move(family);
        return std::move(*this);
    }

    TextElement&& italic(bool v = true) && noexcept {
        italic_override_ = v;
        return std::move(*this);
    }

    TextElement&& underline(std::optional<Hsla> c = std::nullopt) && noexcept {
        underline_ = true;
        underline_color_ = c;
        return std::move(*this);
    }

    TextElement&& wavy_underline(Hsla c) && noexcept {
        underline_ = true;
        wavy_ = true;
        underline_color_ = c;
        return std::move(*this);
    }

    TextElement&& no_wrap(bool v = true) && noexcept {
        wrap_ = !v;
        return std::move(*this);
    }

    TextElement&& ellipsis(bool v = true) && noexcept {
        ellipsis_ = v;
        if (v) {
            wrap_ = false;
        }
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        resolved_style_ = cx.current_text_style();
        if (color_override_) resolved_style_.color = *color_override_;
        if (size_override_) resolved_style_.font_size = *size_override_;
        if (weight_override_) resolved_style_.font.weight = *weight_override_;
        if (family_override_) resolved_style_.font.family = *family_override_;
        if (italic_override_) resolved_style_.font.italic = *italic_override_;
        if (underline_) {
            resolved_style_.underline = true;
            resolved_style_.wavy_underline = wavy_;
            resolved_style_.underline_color = underline_color_;
        }
        resolved_style_.ellipsis = ellipsis_;

        Style layout_style;
        layout_style.flex_shrink = (wrap_ || ellipsis_) ? 1.0f : 0.0f;
        if (ellipsis_) {
            layout_style.min_width = Length::px(0.0f);
        }

        TextSystem* ts = cx.text_system();
        TextureAtlas* atlas = cx.atlas();
        const float scale = cx.scale_factor();

        return cx.layout().request_measured_layout(
            layout_style,
            [this, ts, atlas, scale](Size<AvailableSpace> avail) -> Size<Pixels> {
                if (!ts || !atlas) {
                    return cgui::size(px(0.0f), resolved_style_.font_size);
                }
                std::optional<Pixels> wrap_w;
                if ((wrap_ || ellipsis_) && avail.width.kind == AvailableSpaceKind::Definite) {
                    wrap_w = avail.width.value;
                }
                const auto& shaped = ts->layout_text(text_, resolved_style_, wrap_w, scale, *atlas);
                return shaped.size;
            }, TextMeasureInput{text_, resolved_style_, wrap_});
    }

    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (!cx.text_system() || !cx.atlas()) {
            return;
        }
        const std::optional<Pixels> wrap_w =
            (wrap_ || ellipsis_) ? std::optional<Pixels>{bounds.size.width} : std::nullopt;
        const auto& shaped = cx.text_system()->layout_text(text_, resolved_style_, wrap_w, cx.scale_factor(), *cx.atlas());
        text_paint_detail::paint_shaped_text(shaped, resolved_style_, bounds, cx, false);
    }

private:
    std::string text_;
    std::optional<Hsla> color_override_;
    std::optional<Pixels> size_override_;
    std::optional<FontWeight> weight_override_;
    std::optional<std::string> family_override_;
    std::optional<bool> italic_override_;
    bool underline_ = false;
    bool wavy_ = false;
    std::optional<Hsla> underline_color_;
    bool wrap_ = true;
    bool ellipsis_ = false;

    TextStyle resolved_style_{};
};

inline TextElement text(std::string_view content) {
    return TextElement{std::string{content}};
}

// Multi-run rich text element with per-range foreground color, font weight, background pill,
// italic, and wavy/straight underline (GPUI `StyledText`).
class StyledText {
public:
    explicit StyledText(std::string content) : text_(std::move(content)) {}

    StyledText(std::string content, std::vector<TextHighlightRun> runs)
        : text_(std::move(content)), highlights_(std::move(runs)) {}

    StyledText&& highlights(std::vector<TextHighlightRun> runs) && {
        highlights_ = std::move(runs);
        return std::move(*this);
    }

    StyledText&& color(Hsla c) && noexcept {
        color_override_ = c;
        return std::move(*this);
    }

    StyledText&& size(Pixels s) && noexcept {
        size_override_ = s;
        return std::move(*this);
    }

    StyledText&& weight(FontWeight w) && noexcept {
        weight_override_ = w;
        return std::move(*this);
    }

    StyledText&& font_family(std::string family) && {
        family_override_ = std::move(family);
        return std::move(*this);
    }

    StyledText&& no_wrap(bool v = true) && noexcept {
        wrap_ = !v;
        return std::move(*this);
    }

    StyledText&& ellipsis(bool v = true) && noexcept {
        ellipsis_ = v;
        if (v) {
            wrap_ = false;
        }
        return std::move(*this);
    }

    LayoutId request_layout(FrameContext& cx) {
        resolved_style_ = cx.current_text_style();
        if (color_override_) resolved_style_.color = *color_override_;
        if (size_override_) resolved_style_.font_size = *size_override_;
        if (weight_override_) resolved_style_.font.weight = *weight_override_;
        if (family_override_) resolved_style_.font.family = *family_override_;
        resolved_style_.ellipsis = ellipsis_;

        Style layout_style;
        layout_style.flex_shrink = (wrap_ || ellipsis_) ? 1.0f : 0.0f;
        if (ellipsis_) {
            layout_style.min_width = Length::px(0.0f);
        }

        TextSystem* ts = cx.text_system();
        TextureAtlas* atlas = cx.atlas();
        const float scale = cx.scale_factor();

        return cx.layout().request_measured_layout(
            layout_style,
            [this, ts, atlas, scale](Size<AvailableSpace> avail) -> Size<Pixels> {
                if (!ts || !atlas) {
                    return cgui::size(px(0.0f), resolved_style_.font_size);
                }
                std::optional<Pixels> wrap_w;
                if ((wrap_ || ellipsis_) && avail.width.kind == AvailableSpaceKind::Definite) {
                    wrap_w = avail.width.value;
                }
                const auto& shaped =
                    ts->layout_styled_text(text_, resolved_style_, highlights_, wrap_w, scale, *atlas);
                return shaped.size;
            }, TextMeasureInput{text_, resolved_style_, wrap_, highlights_});
    }

    void prepaint(Bounds<Pixels>, FrameContext&) {}

    void paint(Bounds<Pixels> bounds, FrameContext& cx) {
        if (!cx.text_system() || !cx.atlas()) {
            return;
        }
        const std::optional<Pixels> wrap_w =
            (wrap_ || ellipsis_) ? std::optional<Pixels>{bounds.size.width} : std::nullopt;
        const auto& shaped = cx.text_system()->layout_styled_text(
            text_, resolved_style_, highlights_, wrap_w, cx.scale_factor(), *cx.atlas());
        text_paint_detail::paint_shaped_text(shaped, resolved_style_, bounds, cx, true);
    }

private:
    std::string text_;
    std::vector<TextHighlightRun> highlights_;
    std::optional<Hsla> color_override_;
    std::optional<Pixels> size_override_;
    std::optional<FontWeight> weight_override_;
    std::optional<std::string> family_override_;
    bool wrap_ = true;
    bool ellipsis_ = false;

    TextStyle resolved_style_{};
};

inline StyledText styled_text(std::string_view content) {
    return StyledText{std::string{content}};
}

inline StyledText styled_text(std::string_view content, std::vector<TextHighlightRun> runs) {
    return StyledText{std::string{content}, std::move(runs)};
}

} // namespace cgui
