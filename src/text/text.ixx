export module cgui:text;

import std;

import :geometry;
import :color;
import :style;
import :atlas;

export namespace cgui {

struct FontSpec {
    std::string family = "Segoe UI Variable Text";
    FontWeight weight = FontWeight::Normal;
    bool italic = false;

    bool operator==(const FontSpec&) const noexcept = default;
};

struct TextStyle {
    FontSpec font{};
    Pixels font_size = px(14.0f);
    Hsla color = white();
    float line_height_ratio = 1.4f;
    bool underline = false;
    bool wavy_underline = false;
    std::optional<Hsla> underline_color;
    bool ellipsis = false;

    bool operator==(const TextStyle&) const noexcept = default;
};

struct HighlightStyle {
    std::optional<Hsla> color;
    std::optional<FontWeight> font_weight;
    std::optional<bool> italic;
    std::optional<Hsla> background_color;
    bool underline = false;
    bool wavy_underline = false;
    std::optional<Hsla> underline_color;

    bool operator==(const HighlightStyle&) const noexcept = default;
};

struct TextHighlightRun {
    std::size_t byte_start = 0;
    std::size_t byte_end = 0;
    HighlightStyle style{};

    bool operator==(const TextHighlightRun&) const noexcept = default;
};

struct ShapedGlyph {
    Point<ScaledPixels> position{};
    Size<ScaledPixels> size{};
    AtlasTile tile{};
    float inv_gamma = 1.0f / 1.8f;
    std::optional<Hsla> color_override;
};

struct ShapedHighlightQuad {
    Bounds<ScaledPixels> bounds{};
    Hsla color{};
};

struct ShapedUnderlineSpan {
    Bounds<ScaledPixels> bounds{};
    std::optional<Hsla> color_override;
    bool wavy = false;
};

struct ShapedText {
    Size<Pixels> size{};
    Pixels line_height = px(20.0f);
    std::uint32_t line_count = 1;
    std::vector<ShapedGlyph> glyphs;
    std::vector<Bounds<ScaledPixels>> underline_bounds;
    std::vector<ShapedUnderlineSpan> underline_spans;
    std::vector<ShapedHighlightQuad> background_quads;
};

class TextSystem {
public:
    virtual ~TextSystem() = default;

    virtual const ShapedText& layout_text(
        std::string_view text,
        const TextStyle& style,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) = 0;

    virtual const ShapedText& layout_styled_text(
        std::string_view text,
        const TextStyle& base_style,
        std::span<const TextHighlightRun> highlights,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) = 0;

    virtual Pixels measure_caret_x(
        std::string_view text,
        std::size_t utf8_byte_offset,
        const TextStyle& style) = 0;

    virtual std::size_t hit_test_utf8_offset(
        std::string_view text,
        Pixels x,
        const TextStyle& style) = 0;

    virtual std::size_t cache_size() const noexcept = 0;
    virtual void clear_cache() = 0;
};

std::unique_ptr<TextSystem> create_text_system();

} // namespace cgui
