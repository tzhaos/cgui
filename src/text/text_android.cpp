module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module cgui;

namespace cgui {
namespace {

struct DecodedChar {
    char32_t cp = 0;
    std::size_t byte_offset = 0;
    std::size_t byte_len = 1;
};

DecodedChar decode_utf8(std::string_view s, std::size_t offset) noexcept {
    if (offset >= s.size()) return {0, offset, 0};
    const auto b0 = static_cast<std::uint8_t>(s[offset]);
    if (b0 < 0x80u) {
        return {b0, offset, 1};
    }
    if ((b0 & 0xE0u) == 0xC0u && offset + 1 < s.size()) {
        const auto b1 = static_cast<std::uint8_t>(s[offset + 1]);
        return {((static_cast<char32_t>(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu)), offset, 2};
    }
    if ((b0 & 0xF0u) == 0xE0u && offset + 2 < s.size()) {
        const auto b1 = static_cast<std::uint8_t>(s[offset + 1]);
        const auto b2 = static_cast<std::uint8_t>(s[offset + 2]);
        return {((static_cast<char32_t>(b0 & 0x0Fu) << 12) |
                 (static_cast<char32_t>(b1 & 0x3Fu) << 6) |
                 (b2 & 0x3Fu)),
                offset, 3};
    }
    if ((b0 & 0xF8u) == 0xF0u && offset + 3 < s.size()) {
        const auto b1 = static_cast<std::uint8_t>(s[offset + 1]);
        const auto b2 = static_cast<std::uint8_t>(s[offset + 2]);
        const auto b3 = static_cast<std::uint8_t>(s[offset + 3]);
        return {((static_cast<char32_t>(b0 & 0x07u) << 18) |
                 (static_cast<char32_t>(b1 & 0x3Fu) << 12) |
                 (static_cast<char32_t>(b2 & 0x3Fu) << 6) |
                 (b3 & 0x3Fu)),
                offset, 4};
    }
    return {0xFFFDu, offset, 1};
}

bool is_wide_codepoint(char32_t cp) noexcept {
    return (cp >= 0x1100u && cp <= 0x115Fu) ||
           (cp >= 0x2E80u && cp <= 0xA4CFu) ||
           (cp >= 0xAC00u && cp <= 0xD7A3u) ||
           (cp >= 0xF900u && cp <= 0xFAFFu) ||
           (cp >= 0xFE10u && cp <= 0xFE6Fu) ||
           (cp >= 0xFF00u && cp <= 0xFF60u) ||
           (cp >= 0x20000u && cp <= 0x2FFFDu);
}

float advance_ratio_for_codepoint(char32_t cp, const FontSpec& font) noexcept {
    if (cp == U'\t') return 2.2f;
    if (cp == U' ') return 0.30f;
    if (is_wide_codepoint(cp)) return 1.0f;

    float ratio = 0.56f;
    if (cp == U'i' || cp == U'l' || cp == U'I' || cp == U'!' || cp == U'|' || cp == U'.' || cp == U',' ||
        cp == U':' || cp == U';' || cp == U'\'' || cp == U'`') {
        ratio = 0.32f;
    } else if (cp == U'f' || cp == U'j' || cp == U'r' || cp == U't' || cp == U'(' || cp == U')' ||
               cp == U'[' || cp == U']' || cp == U'-' || cp == U'/') {
        ratio = 0.42f;
    } else if (cp == U'm' || cp == U'w' || cp == U'M' || cp == U'W' || cp == U'@' || cp == U'%' || cp == U'#') {
        ratio = 0.78f;
    } else if (cp >= U'A' && cp <= U'Z') {
        ratio = 0.66f;
    }
    if (static_cast<std::uint16_t>(font.weight) >= static_cast<std::uint16_t>(FontWeight::SemiBold)) {
        ratio *= 1.04f;
    }
    return ratio;
}

std::uint64_t fnv1a_64(const void* data, std::size_t len, std::uint64_t seed = 14695981039346656037ull) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ull;
    }
    return h;
}

// Deterministic fallback monochrome glyph rasterizer when no platform StaticLayout/FreeType callback is attached.
// Produces crisp anti-aliased stroke glyphs so headless tests and standalone libraries render visible text.
std::vector<std::uint8_t> rasterize_fallback_glyph(char32_t cp, std::int32_t w, std::int32_t h, bool bold) {
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0u);
    if (w <= 0 || h <= 0) return mask;

    const std::int32_t stroke = std::max<std::int32_t>(1, (std::min(w, h) / (bold ? 5 : 7)));
    auto set_px = [&](std::int32_t x, std::int32_t y, std::uint8_t alpha) {
        if (x >= 0 && x < w && y >= 0 && y < h) {
            auto& dst = mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)];
            dst = std::max(dst, alpha);
        }
    };
    auto fill_rect = [&](std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint8_t a = 240u) {
        for (std::int32_t y = std::max<std::int32_t>(0, y0); y < std::min(h, y1); ++y) {
            for (std::int32_t x = std::max<std::int32_t>(0, x0); x < std::min(w, x1); ++x) {
                set_px(x, y, a);
            }
        }
    };

    if (cp == U'.' || cp == U',') {
        const std::int32_t dot = std::max<std::int32_t>(stroke, h / 5);
        fill_rect((w - dot) / 2, h - dot, (w + dot) / 2, h);
        return mask;
    }
    if (cp == U'-' || cp == U'_') {
        const std::int32_t y = (cp == U'_') ? (h - stroke) : (h / 2);
        fill_rect(0, y, w, y + stroke);
        return mask;
    }

    // Deterministic glyph silhouette: top/bottom/side strokes + interior hash bar based on codepoint
    // so distinct glyphs have distinct visual patterns and non-zero coverage.
    const std::uint32_t bits = static_cast<std::uint32_t>(cp) * 2654435761u;
    const std::int32_t mid_y = h / 2;
    const std::int32_t mid_x = w / 2;

    if (bits & 0x01u) fill_rect(0, 0, w, stroke);                        // top bar
    if (bits & 0x02u) fill_rect(0, h - stroke, w, h);                    // bottom bar
    if (bits & 0x04u) fill_rect(0, 0, stroke, h);                        // left stem
    if (bits & 0x08u) fill_rect(w - stroke, 0, w, h);                    // right stem
    if (bits & 0x10u) fill_rect(0, mid_y, w, mid_y + stroke);            // crossbar
    if (bits & 0x20u) fill_rect(mid_x - stroke / 2, 0, mid_x + (stroke + 1) / 2, h); // center stem
    // Guarantee every visible glyph always has at least two strokes.
    fill_rect(0, 0, stroke, h, 220u);
    fill_rect(0, h - stroke, w, h, 220u);
    return mask;
}

struct LayoutCacheKey {
    std::uint64_t hash = 0;
    std::string text;
    TextStyle style;
    std::int32_t wrap_q = -1;
    std::int32_t scale_q = 100;
    std::uint64_t highlights_hash = 0;
    std::uint64_t atlas_gen = 0;

    bool operator==(const LayoutCacheKey& other) const noexcept {
        return hash == other.hash &&
               wrap_q == other.wrap_q &&
               scale_q == other.scale_q &&
               highlights_hash == other.highlights_hash &&
               atlas_gen == other.atlas_gen &&
               text == other.text &&
               style == other.style;
    }
};

struct LayoutCacheKeyHash {
    std::size_t operator()(const LayoutCacheKey& k) const noexcept {
        return static_cast<std::size_t>(k.hash);
    }
};

std::uint64_t hash_highlights(std::span<const TextHighlightRun> runs) noexcept {
    if (runs.empty()) return 0;
    std::uint64_t h = 14695981039346656037ull;
    auto mix = [&](std::uint64_t v) noexcept {
        h ^= v;
        h *= 1099511628211ull;
    };
    for (const auto& r : runs) {
        mix(r.byte_start);
        mix(r.byte_end);
        mix(r.style.underline ? 1u : 0u);
        mix(r.style.wavy_underline ? 2u : 0u);
        if (r.style.color) {
            mix(fnv1a_64(&(*r.style.color), sizeof(Hsla)));
        }
        if (r.style.background_color) {
            mix(fnv1a_64(&(*r.style.background_color), sizeof(Hsla)));
        }
    }
    return h;
}

class AndroidTextSystem final : public TextSystem {
public:
    const ShapedText& layout_text(
        std::string_view text,
        const TextStyle& style,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) override {
        return layout_styled_text(text, style, {}, wrap_width, scale_factor, atlas);
    }

    const ShapedText& layout_styled_text(
        std::string_view text,
        const TextStyle& base_style,
        std::span<const TextHighlightRun> highlights,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) override {
        const float safe_scale = std::max(0.5f, scale_factor);
        LayoutCacheKey key;
        key.text = std::string{text};
        key.style = base_style;
        key.wrap_q = wrap_width ? static_cast<std::int32_t>(std::lround(wrap_width->value * 4.0f)) : -1;
        key.scale_q = static_cast<std::int32_t>(std::lround(safe_scale * 100.0f));
        key.highlights_hash = hash_highlights(highlights);
        key.atlas_gen = atlas.generation();

        std::uint64_t h = fnv1a_64(text.data(), text.size());
        h = fnv1a_64(base_style.font.family.data(), base_style.font.family.size(), h);
        const std::uint64_t packed =
            (static_cast<std::uint64_t>(static_cast<std::int32_t>(std::lround(base_style.font_size.value * 16.0f))) << 32) ^
            (static_cast<std::uint64_t>(key.wrap_q) << 16) ^
            static_cast<std::uint64_t>(key.scale_q) ^
            key.highlights_hash ^
            (key.atlas_gen * 0x9E3779B97F4A7C15ull);
        key.hash = h ^ packed;

        if (const auto it = cache_.find(key); it != cache_.end()) {
            lru_.splice(lru_.begin(), lru_, it->second.lru_it);
            return it->second.shaped;
        }

        ShapedText shaped = build_shaped_text(text, base_style, highlights, wrap_width, safe_scale, atlas);
        constexpr std::size_t kMaxCacheEntries = 2048;
        if (cache_.size() >= kMaxCacheEntries && !lru_.empty()) {
            cache_.erase(lru_.back());
            lru_.pop_back();
        }
        lru_.push_front(key);
        auto [inserted, _] = cache_.emplace(std::move(key), CacheEntry{std::move(shaped), lru_.begin()});
        return inserted->second.shaped;
    }

    Pixels measure_caret_x(
        std::string_view text,
        std::size_t utf8_byte_offset,
        const TextStyle& style) override {
        const std::size_t limit = std::min(utf8_byte_offset, text.size());
        float x = 0.0f;
        std::size_t offset = 0;
        while (offset < limit) {
            const auto ch = decode_utf8(text, offset);
            if (ch.byte_len == 0) break;
            if (ch.cp == U'\n') {
                x = 0.0f;
            } else if (ch.cp != U'\r') {
                x += advance_ratio_for_codepoint(ch.cp, style.font) * style.font_size.value;
            }
            offset += ch.byte_len;
        }
        return px(x);
    }

    std::size_t hit_test_utf8_offset(
        std::string_view text,
        Pixels target_x,
        const TextStyle& style) override {
        if (target_x.value <= 0.0f || text.empty()) return 0;
        float x = 0.0f;
        std::size_t offset = 0;
        while (offset < text.size()) {
            const auto ch = decode_utf8(text, offset);
            if (ch.byte_len == 0) break;
            if (ch.cp == U'\n') break;
            const float adv = (ch.cp == U'\r') ? 0.0f : advance_ratio_for_codepoint(ch.cp, style.font) * style.font_size.value;
            if (target_x.value < x + adv * 0.5f) {
                return offset;
            }
            x += adv;
            offset += ch.byte_len;
        }
        return offset;
    }

    std::size_t cache_size() const noexcept override { return cache_.size(); }

    void clear_cache() override {
        cache_.clear();
        lru_.clear();
    }

private:
    static const TextHighlightRun* find_highlight(
        std::span<const TextHighlightRun> runs,
        std::size_t byte_offset) noexcept {
        for (const auto& run : runs) {
            if (byte_offset >= run.byte_start && byte_offset < run.byte_end) {
                return &run;
            }
        }
        return nullptr;
    }

    ShapedText build_shaped_text(
        std::string_view text,
        const TextStyle& style,
        std::span<const TextHighlightRun> highlights,
        std::optional<Pixels> wrap_width,
        float scale,
        TextureAtlas& atlas) {
        const auto ext = get_external_text_rasterizer();
        if (highlights.empty() && ext.layout_and_rasterize) {
            ShapedText out;
            if (ext.layout_and_rasterize(text, style, wrap_width, scale, atlas, out)) {
                return out;
            }
        }

        ShapedText out;
        const float font_px = std::max(1.0f, style.font_size.value);
        const float line_h = std::max(font_px, font_px * std::max(1.0f, style.line_height_ratio));
        out.line_height = px(line_h);
        out.line_count = 1;

        if (text.empty()) {
            out.size = {px(0.0f), px(line_h)};
            return out;
        }

        const float max_w = (wrap_width && wrap_width->value > 0.0f) ? wrap_width->value : 1.0e9f;
        const bool bold = static_cast<std::uint16_t>(style.font.weight) >= static_cast<std::uint16_t>(FontWeight::SemiBold);
        const float glyph_h_px = font_px * 0.78f;
        const float top_pad = std::max(0.0f, (line_h - glyph_h_px) * 0.5f);

        float cursor_x = 0.0f;
        float cursor_y = 0.0f;
        float max_line_w = 0.0f;
        std::uint32_t lines = 1;

        auto finish_line_underline = [&](float line_w, float y) {
            if (style.underline && line_w > 0.0f) {
                const float ul_y = (y + line_h - std::max(1.0f, font_px * 0.12f)) * scale;
                out.underline_bounds.push_back(Bounds<ScaledPixels>{
                    Point<ScaledPixels>{ScaledPixels{0.0f}, ScaledPixels{ul_y}},
                    Size<ScaledPixels>{ScaledPixels{line_w * scale}, ScaledPixels{std::max(1.0f, scale)}}});
            }
        };

        std::size_t offset = 0;
        while (offset < text.size()) {
            const auto ch = decode_utf8(text, offset);
            if (ch.byte_len == 0) break;
            offset += ch.byte_len;

            if (ch.cp == U'\r') continue;
            if (ch.cp == U'\n') {
                max_line_w = std::max(max_line_w, cursor_x);
                finish_line_underline(cursor_x, cursor_y);
                if (style.ellipsis) break;
                cursor_x = 0.0f;
                cursor_y += line_h;
                ++lines;
                continue;
            }

            float adv = advance_ratio_for_codepoint(ch.cp, style.font) * font_px;
            if (cursor_x > 0.0f && cursor_x + adv > max_w) {
                if (style.ellipsis) {
                    break;
                }
                max_line_w = std::max(max_line_w, cursor_x);
                finish_line_underline(cursor_x, cursor_y);
                cursor_x = 0.0f;
                cursor_y += line_h;
                ++lines;
            }

            const TextHighlightRun* hl = find_highlight(highlights, ch.byte_offset);
            if (hl && hl->style.background_color) {
                out.background_quads.push_back(ShapedHighlightQuad{
                    Bounds<ScaledPixels>{
                        Point<ScaledPixels>{ScaledPixels{cursor_x * scale}, ScaledPixels{cursor_y * scale}},
                        Size<ScaledPixels>{ScaledPixels{adv * scale}, ScaledPixels{line_h * scale}}},
                    *hl->style.background_color});
            }
            if (hl && (hl->style.underline || hl->style.wavy_underline)) {
                const float ul_y = (cursor_y + line_h - std::max(1.0f, font_px * 0.12f)) * scale;
                out.underline_spans.push_back(ShapedUnderlineSpan{
                    Bounds<ScaledPixels>{
                        Point<ScaledPixels>{ScaledPixels{cursor_x * scale}, ScaledPixels{ul_y}},
                        Size<ScaledPixels>{ScaledPixels{adv * scale}, ScaledPixels{std::max(1.0f, scale)}}},
                    hl->style.underline_color,
                    hl->style.wavy_underline});
            }

            if (ch.cp > U' ') {
                const bool glyph_bold = (hl && hl->style.font_weight)
                    ? (static_cast<std::uint16_t>(*hl->style.font_weight) >= static_cast<std::uint16_t>(FontWeight::SemiBold))
                    : bold;
                const std::int32_t gw = std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(adv * 0.82f * scale)));
                const std::int32_t gh = std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(glyph_h_px * scale)));
                const AtlasKey glyph_key{
                    0x414E44524F49445Full ^ (static_cast<std::uint64_t>(ch.cp) << 24) ^
                        static_cast<std::uint64_t>(static_cast<std::uint32_t>(std::lround(font_px * scale * 16.0f))),
                    (static_cast<std::uint64_t>(gw) << 32) ^ (static_cast<std::uint64_t>(gh) << 8) ^ (glyph_bold ? 1ull : 0ull),
                };

                AtlasTile tile;
                Point<ScaledPixels> glyph_pos{
                    ScaledPixels{std::round((cursor_x + adv * 0.08f) * scale)},
                    ScaledPixels{std::round((cursor_y + top_pad) * scale)}};
                Size<ScaledPixels> glyph_sz{
                    ScaledPixels{static_cast<float>(gw)},
                    ScaledPixels{static_cast<float>(gh)}};

                if (const auto cached = atlas.get(glyph_key)) {
                    tile = *cached;
                } else {
                    ExternalGlyphBitmap ext_bmp;
                    if (ext.rasterize_glyph && ext.rasterize_glyph(ch.cp, style, scale, ext_bmp) &&
                        !ext_bmp.size.is_empty() && !ext_bmp.pixels.empty()) {
                        tile = atlas.insert(glyph_key, ext_bmp.kind, ext_bmp.size, ext_bmp.pixels);
                        glyph_pos = {
                            ScaledPixels{std::round(cursor_x * scale + ext_bmp.bearing.x.value)},
                            ScaledPixels{std::round(cursor_y * scale + ext_bmp.bearing.y.value)}};
                        glyph_sz = {
                            ScaledPixels{static_cast<float>(ext_bmp.size.width.value)},
                            ScaledPixels{static_cast<float>(ext_bmp.size.height.value)}};
                        if (ext_bmp.advance > 0.0f) {
                            adv = ext_bmp.advance;
                        }
                    } else {
                        const auto pixels = rasterize_fallback_glyph(ch.cp, gw, gh, glyph_bold);
                        tile = atlas.insert(glyph_key, AtlasKind::Monochrome, {DevicePixels{gw}, DevicePixels{gh}}, pixels);
                    }
                }

                if (tile.valid()) {
                    ShapedGlyph g;
                    g.position = glyph_pos;
                    g.size = glyph_sz;
                    g.tile = tile;
                    if (hl && hl->style.color) {
                        g.color_override = hl->style.color;
                    }
                    out.glyphs.push_back(g);
                }
            }

            cursor_x += adv;
        }

        max_line_w = std::max(max_line_w, cursor_x);
        finish_line_underline(cursor_x, cursor_y);
        out.line_count = lines;
        out.size = {px(max_line_w), px(static_cast<float>(lines) * line_h)};
        return out;
    }

    struct CacheEntry {
        ShapedText shaped;
        std::list<LayoutCacheKey>::iterator lru_it;
    };

    std::list<LayoutCacheKey> lru_;
    std::unordered_map<LayoutCacheKey, CacheEntry, LayoutCacheKeyHash> cache_;
};

} // namespace

std::unique_ptr<TextSystem> create_text_system() {
    return std::make_unique<AndroidTextSystem>();
}

} // namespace cgui
