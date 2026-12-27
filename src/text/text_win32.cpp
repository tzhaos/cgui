module;

#include <windows.h>
#include <dwrite_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module cgui;

namespace cgui {

namespace {

using Microsoft::WRL::ComPtr;

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), needed);
    return result;
}

std::size_t utf8_byte_to_utf16_index(std::string_view utf8, std::size_t byte_offset) {
    const std::size_t clamped = std::min(byte_offset, utf8.size());
    if (clamped == 0) {
        return 0;
    }
    const int wlen = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(clamped), nullptr, 0);
    return wlen > 0 ? static_cast<std::size_t>(wlen) : 0;
}

std::size_t utf16_index_to_utf8_byte(std::wstring_view wide, std::size_t utf16_index) {
    const std::size_t clamped = std::min(utf16_index, wide.size());
    if (clamped == 0) {
        return 0;
    }
    const int blen = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(clamped), nullptr, 0, nullptr, nullptr);
    return blen > 0 ? static_cast<std::size_t>(blen) : 0;
}

bool contains_cjk_codepoint(std::wstring_view wide) noexcept {
    for (const wchar_t ch : wide) {
        const auto u = static_cast<std::uint32_t>(ch);
        if ((u >= 0x2E80u && u <= 0x9FFFu) ||
            (u >= 0xF900u && u <= 0xFAFFu) ||
            (u >= 0x3000u && u <= 0x303Fu) ||
            (u >= 0xFF00u && u <= 0xFFEFu)) {
            return true;
        }
    }
    return false;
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

std::uint64_t hash_highlights(std::span<const TextHighlightRun> runs) noexcept {
    if (runs.empty()) {
        return 0;
    }
    std::uint64_t h = 14695981039346656037ull;
    auto mix_u64 = [&](std::uint64_t v) noexcept {
        h ^= v;
        h *= 1099511628211ull;
    };
    auto mix_f = [&](float v) noexcept {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        mix_u64(bits);
    };
    for (const auto& r : runs) {
        mix_u64(r.byte_start);
        mix_u64(r.byte_end);
        if (r.style.color) {
            mix_f(r.style.color->h);
            mix_f(r.style.color->s);
            mix_f(r.style.color->l);
            mix_f(r.style.color->a);
        } else {
            mix_u64(0xAAu);
        }
        if (r.style.background_color) {
            mix_f(r.style.background_color->h);
            mix_f(r.style.background_color->s);
            mix_f(r.style.background_color->l);
            mix_f(r.style.background_color->a);
        } else {
            mix_u64(0xBBu);
        }
        if (r.style.underline_color) {
            mix_f(r.style.underline_color->h);
            mix_f(r.style.underline_color->s);
            mix_f(r.style.underline_color->l);
            mix_f(r.style.underline_color->a);
        } else {
            mix_u64(0xCCu);
        }
        mix_u64(r.style.font_weight.has_value() ? static_cast<std::uint16_t>(*r.style.font_weight) : 0u);
        mix_u64(r.style.italic.has_value() ? (*r.style.italic ? 2u : 1u) : 0u);
        mix_u64((r.style.underline ? 1u : 0u) | (r.style.wavy_underline ? 2u : 0u));
    }
    return h == 0 ? 1ull : h;
}

DWRITE_FONT_WEIGHT to_dwrite_weight(FontWeight w) noexcept {
    return static_cast<DWRITE_FONT_WEIGHT>(static_cast<std::uint16_t>(w));
}

// Lightweight COM IUnknown carrier passed via IDWriteTextLayout::SetDrawingEffect
// so DirectWrite delivers exact per-run colors into DrawGlyphRun and DrawUnderline.
struct __declspec(uuid("7B9F4D81-2A63-4C94-9E82-6F1C2345AB01")) RunDrawingEffect final : IUnknown {
    ULONG ref_count = 1;
    std::optional<Hsla> text_color;
    std::optional<Hsla> underline_color;
    bool wavy_underline = false;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(RunDrawingEffect) || riid == __uuidof(IUnknown)) {
            *ppv = this;
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG next = --ref_count;
        if (next == 0) {
            delete this;
        }
        return next;
    }
};

struct LayoutCacheKey {
    std::string_view text;
    std::string_view family;
    std::uint16_t weight = 400;
    bool italic = false;
    float font_size = 0.0f;
    std::optional<Pixels> wrap_width;
    float scale = 1.0f;
    bool underline = false;
    bool wavy = false;
    std::optional<Hsla> underline_color;
    float line_height_ratio = 0.0f;
    bool ellipsis = false;
    std::uint64_t highlights_hash = 0;

    bool operator==(const LayoutCacheKey&) const noexcept = default;
};

struct LayoutCacheKeyHash {
    std::size_t operator()(const LayoutCacheKey& k) const noexcept {
        std::uint64_t h = fnv1a_64(k.text.data(), k.text.size());
        h = fnv1a_64(k.family.data(), k.family.size(), h);
        auto combine = [&](std::size_t value) {
            h ^= value + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        };
        const std::hash<float> hash_float;
        combine(k.weight);
        combine(hash_float(k.font_size));
        combine(k.wrap_width ? hash_float(k.wrap_width->value) : 0);
        combine(hash_float(k.scale));
        combine(hash_float(k.line_height_ratio));
        combine(k.highlights_hash);
        combine((k.italic ? 1u : 0u) | (k.underline ? 2u : 0u) | (k.ellipsis ? 4u : 0u) | (k.wavy ? 8u : 0u));
        if (k.underline_color) {
            combine(hash_float(k.underline_color->h));
            combine(hash_float(k.underline_color->s));
            combine(hash_float(k.underline_color->l));
            combine(hash_float(k.underline_color->a));
        }
        return static_cast<std::size_t>(h);
    }
};

struct CachedGlyphMetrics {
    AtlasTile tile{};
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    float inv_gamma = 1.0f / 1.8f;
    bool empty = true;
};

struct GlyphCollector final : IDWriteTextRenderer {
    IDWriteFactory* factory = nullptr;
    IDWriteFactory2* factory2 = nullptr;
    IDWriteRenderingParams* rendering_params = nullptr;
    TextureAtlas* atlas = nullptr;
    std::unordered_map<IDWriteFontFace*, ComPtr<IDWriteFontFace>>* font_faces = nullptr;
    std::unordered_map<AtlasKey, CachedGlyphMetrics, AtlasKeyHash>* glyph_cache = nullptr;
    float scale_factor = 1.0f;
    bool default_wavy_underline = false;
    std::optional<Hsla> default_underline_color;
    ShapedText* out = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IDWriteTextRenderer) || riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IUnknown)) {
            *ppv = this;
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) override {
        *isDisabled = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
        *transform = DWRITE_MATRIX{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override {
        *pixelsPerDip = scale_factor;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*,
        FLOAT baselineOriginX,
        FLOAT baselineOriginY,
        DWRITE_MEASURING_MODE,
        const DWRITE_GLYPH_RUN* run,
        const DWRITE_GLYPH_RUN_DESCRIPTION*,
        IUnknown* clientDrawingEffect) override {
        if (!run || !run->fontFace || run->glyphCount == 0) {
            return S_OK;
        }

        std::optional<Hsla> run_color;
        if (clientDrawingEffect) {
            ComPtr<RunDrawingEffect> eff;
            if (SUCCEEDED(clientDrawingEffect->QueryInterface(__uuidof(RunDrawingEffect), reinterpret_cast<void**>(eff.GetAddressOf()))) && eff) {
                run_color = eff->text_color;
            }
        }

        font_faces->try_emplace(run->fontFace, run->fontFace);
        const std::uint64_t face_id = reinterpret_cast<std::uintptr_t>(run->fontFace);
        const auto size_key = std::bit_cast<std::uint32_t>(run->fontEmSize * scale_factor);

        const float phys_em = run->fontEmSize * scale_factor;
        const bool snap_int_x = (phys_em <= 18.0f);

        float pen_x = baselineOriginX;
        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            const UINT16 glyph_index = run->glyphIndices[i];
            const float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
            const float off_x = run->glyphOffsets ? run->glyphOffsets[i].advanceOffset : 0.0f;
            const float off_y = run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f;

            // Integer horizontal & vertical pixel snapping for UI sizes (<= 18px) eliminates
            // fractional stem blur on small CJK/Latin glyphs; larger sizes use 4-phase subpixel X.
            const float phys_x = (pen_x + off_x) * scale_factor;
            const float phys_y = std::round((baselineOriginY - off_y) * scale_factor);
            std::int32_t base_px_x = 0;
            std::uint32_t subpx_x = 0;
            if (snap_int_x) {
                base_px_x = static_cast<std::int32_t>(std::lround(phys_x));
            } else {
                const std::int32_t qx = static_cast<std::int32_t>(std::lround(phys_x * 4.0f));
                base_px_x = (qx >= 0) ? (qx / 4) : ((qx - 3) / 4);
                subpx_x = static_cast<std::uint32_t>(qx - base_px_x * 4);
            }

            const AtlasKey key{
                face_id, (static_cast<std::uint64_t>(size_key) << 32) |
                         (static_cast<std::uint64_t>(subpx_x) << 16) | glyph_index};

            auto it = glyph_cache->find(key);
            if (it == glyph_cache->end()) {
                CachedGlyphMetrics metrics =
                    rasterize_single_glyph(run->fontFace, run->fontEmSize, glyph_index, subpx_x, key);
                it = glyph_cache->emplace(key, metrics).first;
            }

            const CachedGlyphMetrics& m = it->second;
            if (!m.empty && m.tile.valid()) {
                const float gx = static_cast<float>(base_px_x + m.left);
                const float gy = phys_y + static_cast<float>(m.top);
                ShapedGlyph sg;
                sg.position = Point<ScaledPixels>{ScaledPixels{gx}, ScaledPixels{gy}};
                sg.size = Size<ScaledPixels>{
                    ScaledPixels{static_cast<float>(m.width)},
                    ScaledPixels{static_cast<float>(m.height)}};
                sg.tile = m.tile;
                sg.inv_gamma = m.inv_gamma;
                sg.color_override = run_color;
                out->glyphs.push_back(sg);
            }

            pen_x += adv;
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(
        void*,
        FLOAT baselineOriginX,
        FLOAT baselineOriginY,
        const DWRITE_UNDERLINE* underline,
        IUnknown* clientDrawingEffect) override {
        if (!underline) {
            return S_OK;
        }
        const float x = baselineOriginX * scale_factor;
        const float y = (baselineOriginY + underline->offset) * scale_factor;
        const float w = underline->width * scale_factor;
        const float h = std::max(underline->thickness * scale_factor, 1.5f * scale_factor);
        const Bounds<ScaledPixels> b{
            Point<ScaledPixels>{ScaledPixels{x}, ScaledPixels{y}},
            Size<ScaledPixels>{ScaledPixels{w}, ScaledPixels{h}}};
        out->underline_bounds.push_back(b);

        ShapedUnderlineSpan span;
        span.bounds = b;
        span.wavy = default_wavy_underline;
        span.color_override = default_underline_color;
        if (clientDrawingEffect) {
            ComPtr<RunDrawingEffect> eff;
            if (SUCCEEDED(clientDrawingEffect->QueryInterface(__uuidof(RunDrawingEffect), reinterpret_cast<void**>(eff.GetAddressOf()))) && eff) {
                if (eff->underline_color) {
                    span.color_override = eff->underline_color;
                } else if (eff->text_color) {
                    span.color_override = eff->text_color;
                }
                span.wavy = eff->wavy_underline;
            }
        }
        out->underline_spans.push_back(span);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawInlineObject(
        void* clientDrawingContext,
        FLOAT originX,
        FLOAT originY,
        IDWriteInlineObject* inlineObject,
        BOOL isSideways,
        BOOL isRightToLeft,
        IUnknown* clientDrawingEffect) override {
        if (inlineObject) {
            return inlineObject->Draw(
                clientDrawingContext, this, originX, originY, isSideways, isRightToLeft, clientDrawingEffect);
        }
        return S_OK;
    }

private:
    CachedGlyphMetrics rasterize_single_glyph(
        IDWriteFontFace* font_face,
        float font_em_size,
        UINT16 glyph_index,
        std::uint32_t subpx_x,
        AtlasKey key) const {
        CachedGlyphMetrics result;

        FLOAT advance = 0.0f;
        DWRITE_GLYPH_OFFSET offset{0.0f, 0.0f};
        DWRITE_GLYPH_RUN single{};
        single.fontFace = font_face;
        single.fontEmSize = font_em_size;
        single.glyphCount = 1;
        single.glyphIndices = &glyph_index;
        single.glyphAdvances = &advance;
        single.glyphOffsets = &offset;
        single.isSideways = FALSE;
        single.bidiLevel = 0;

        const float phys_em = font_em_size * scale_factor;
        DWRITE_RENDERING_MODE rec_mode =
            (phys_em <= 18.0f) ? DWRITE_RENDERING_MODE_NATURAL : DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;

        // Use grayscale AA + pixel grid fitting instead of RGB ClearType subpixel masks.
        // Eliminates cyan/orange chromatic fringing on dark surfaces and keeps CJK/UI stems crisp.
        const DWRITE_PIXEL_GEOMETRY pixel_geom =
            rendering_params ? rendering_params->GetPixelGeometry() : DWRITE_PIXEL_GEOMETRY_FLAT;

        const float subpx_phys_x = static_cast<float>(subpx_x) * 0.25f;
        const float subpx_dip_x = (scale_factor > 0.0f) ? (subpx_phys_x / scale_factor) : 0.0f;

        ComPtr<IDWriteGlyphRunAnalysis> analysis;
        bool is_grayscale_1x1 = false;
        if (factory2 != nullptr) {
            const DWRITE_MATRIX scale_mtx{scale_factor, 0.0f, 0.0f, scale_factor, 0.0f, 0.0f};
            if (SUCCEEDED(factory2->CreateGlyphRunAnalysis(
                    &single,
                    &scale_mtx,
                    rec_mode,
                    DWRITE_MEASURING_MODE_NATURAL,
                    DWRITE_GRID_FIT_MODE_ENABLED,
                    DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
                    subpx_phys_x,
                    0.0f,
                    &analysis)) &&
                analysis) {
                is_grayscale_1x1 = true;
            } else {
                analysis.Reset();
            }
        }
        if (!analysis) {
            const HRESULT hr = factory->CreateGlyphRunAnalysis(
                &single,
                scale_factor,
                nullptr,
                rec_mode,
                DWRITE_MEASURING_MODE_NATURAL,
                subpx_dip_x,
                0.0f,
                &analysis);
            if (FAILED(hr) || !analysis) {
                return result;
            }
        }

        FLOAT blend_gamma = 1.8f;
        FLOAT blend_ec = 0.65f;
        FLOAT blend_ct = 0.0f;
        if (rendering_params != nullptr) {
            (void)analysis->GetAlphaBlendParams(rendering_params, &blend_gamma, &blend_ec, &blend_ct);
            blend_ct = 0.0f;
        }
        const float ec = std::clamp(std::max(blend_ec, 0.65f), 0.0f, 3.0f);
        result.inv_gamma = 1.0f / std::clamp(blend_gamma, 1.0f, 3.0f);

        auto apply_ec = [ec](float v) noexcept -> float {
            return (v * (ec + 1.0f)) / (1.0f + v * ec);
        };
        auto to_u8 = [](float v) noexcept -> std::uint8_t {
            return static_cast<std::uint8_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L));
        };

        if (is_grayscale_1x1) {
            RECT bounds{};
            if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds))) {
                return result;
            }
            const int w = bounds.right - bounds.left;
            const int h = bounds.bottom - bounds.top;
            if (w <= 0 || h <= 0) {
                return result;
            }
            const std::size_t num_px = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
            std::vector<std::uint8_t> gray_buf(num_px, 0u);
            if (FAILED(analysis->CreateAlphaTexture(
                    DWRITE_TEXTURE_ALIASED_1x1, &bounds, gray_buf.data(), static_cast<UINT32>(gray_buf.size())))) {
                return result;
            }
            std::vector<std::uint8_t> bgra_buf(num_px * 4u, 0u);
            for (std::size_t i = 0; i < num_px; ++i) {
                const float g = apply_ec(static_cast<float>(gray_buf[i]) * (1.0f / 255.0f));
                const std::uint8_t g_u8 = to_u8(g);
                bgra_buf[i * 4u + 0u] = g_u8;
                bgra_buf[i * 4u + 1u] = g_u8;
                bgra_buf[i * 4u + 2u] = g_u8;
                bgra_buf[i * 4u + 3u] = g_u8;
            }
            result.tile = atlas->insert(
                key, AtlasKind::Subpixel, Size<DevicePixels>{DevicePixels{w}, DevicePixels{h}}, bgra_buf);
            result.left = bounds.left;
            result.top = bounds.top;
            result.width = w;
            result.height = h;
            result.empty = !result.tile.valid();
            return result;
        }

        if (rec_mode == DWRITE_RENDERING_MODE_ALIASED) {
            RECT bounds{};
            if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds))) {
                return result;
            }
            const int w = bounds.right - bounds.left;
            const int h = bounds.bottom - bounds.top;
            if (w <= 0 || h <= 0) {
                return result;
            }
            std::vector<std::uint8_t> mono_buf(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0u);
            if (FAILED(analysis->CreateAlphaTexture(
                    DWRITE_TEXTURE_ALIASED_1x1, &bounds, mono_buf.data(), static_cast<UINT32>(mono_buf.size())))) {
                return result;
            }
            result.tile = atlas->insert(
                key, AtlasKind::Monochrome, Size<DevicePixels>{DevicePixels{w}, DevicePixels{h}}, mono_buf);
            result.left = bounds.left;
            result.top = bounds.top;
            result.width = w;
            result.height = h;
            result.empty = !result.tile.valid();
            return result;
        }

        RECT bounds{};
        if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds))) {
            return result;
        }
        const int w = bounds.right - bounds.left;
        const int h = bounds.bottom - bounds.top;
        if (w <= 0 || h <= 0) {
            return result;
        }

        const std::size_t num_px = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> rgb_buf(num_px * 3u, 0u);
        if (FAILED(analysis->CreateAlphaTexture(
                DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds, rgb_buf.data(), static_cast<UINT32>(rgb_buf.size())))) {
            return result;
        }

        std::vector<std::uint8_t> bgra_buf(num_px * 4u, 0u);
        for (std::size_t i = 0; i < num_px; ++i) {
            float r = static_cast<float>(rgb_buf[i * 3u + 0u]) * (1.0f / 255.0f);
            float g = static_cast<float>(rgb_buf[i * 3u + 1u]) * (1.0f / 255.0f);
            float b = static_cast<float>(rgb_buf[i * 3u + 2u]) * (1.0f / 255.0f);
            if (pixel_geom == DWRITE_PIXEL_GEOMETRY_BGR) {
                std::swap(r, b);
            }
            const float avg = apply_ec((r + g + b) * (1.0f / 3.0f));
            const std::uint8_t g_u8 = to_u8(avg);
            bgra_buf[i * 4u + 0u] = g_u8;
            bgra_buf[i * 4u + 1u] = g_u8;
            bgra_buf[i * 4u + 2u] = g_u8;
            bgra_buf[i * 4u + 3u] = g_u8;
        }

        result.tile = atlas->insert(
            key, AtlasKind::Subpixel, Size<DevicePixels>{DevicePixels{w}, DevicePixels{h}}, bgra_buf);
        result.left = bounds.left;
        result.top = bounds.top;
        result.width = w;
        result.height = h;
        result.empty = !result.tile.valid();
        return result;
    }
};

class DirectWriteTextSystem final : public TextSystem {
public:
    DirectWriteTextSystem() {
        const HRESULT hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(factory_.GetAddressOf()));
        if (FAILED(hr) || !factory_) {
            throw std::runtime_error("DirectWriteTextSystem: DWriteCreateFactory failed");
        }
        (void)factory_.As(&factory2_);
        (void)factory_->CreateRenderingParams(&rendering_params_);

        if (factory2_) {
            ComPtr<IDWriteFontFallbackBuilder> builder;
            if (SUCCEEDED(factory2_->CreateFontFallbackBuilder(&builder)) && builder) {
                static constexpr DWRITE_UNICODE_RANGE kCjkRanges[] = {
                    {0x2E80u, 0x2FDFu},
                    {0x3000u, 0x303Fu},
                    {0x3100u, 0x312Fu},
                    {0x3200u, 0x9FFFu},
                    {0xF900u, 0xFAFFu},
                    {0xFE30u, 0xFE4Fu},
                    {0xFF00u, 0xFFEFu},
                    {0x20000u, 0x2FA1Fu},
                };
                const wchar_t* kCjkFamilies[] = {
                    L"Microsoft YaHei UI",
                    L"Microsoft YaHei",
                };
                (void)builder->AddMapping(
                    kCjkRanges,
                    static_cast<UINT32>(std::size(kCjkRanges)),
                    kCjkFamilies,
                    static_cast<UINT32>(std::size(kCjkFamilies)),
                    nullptr,
                    nullptr,
                    nullptr,
                    1.0f);
                ComPtr<IDWriteFontFallback> sys_fb;
                if (SUCCEEDED(factory2_->GetSystemFontFallback(&sys_fb)) && sys_fb) {
                    (void)builder->AddMappings(sys_fb.Get());
                }
                (void)builder->CreateFontFallback(&ui_cjk_fallback_);
            }
        }

        ComPtr<IDWriteFontCollection> sys_fonts;
        if (SUCCEEDED(factory_->GetSystemFontCollection(&sys_fonts, FALSE)) && sys_fonts) {
            UINT32 idx = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(sys_fonts->FindFamilyName(L"Segoe UI Variable Text", &idx, &exists)) && exists) {
                has_segoe_var_text_ = true;
            }
        }

        wchar_t locale_buf[LOCALE_NAME_MAX_LENGTH] = {};
        if (GetUserDefaultLocaleName(locale_buf, LOCALE_NAME_MAX_LENGTH) > 0 && locale_buf[0] != L'\0') {
            default_locale_ = locale_buf;
        } else {
            default_locale_ = L"en-US";
        }
    }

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
        const TextStyle& style,
        std::span<const TextHighlightRun> highlights,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) override {
        if (atlas.generation() != atlas_generation_) {
            clear_cache();
            font_faces_.clear();
            atlas_generation_ = atlas.generation();
        }
        LayoutCacheKey key;
        key.text = text;
        key.family = style.font.family;
        key.weight = static_cast<std::uint16_t>(style.font.weight);
        key.italic = style.font.italic;
        key.font_size = style.font_size.value;
        key.wrap_width = wrap_width;
        key.scale = scale_factor;
        key.underline = style.underline;
        key.wavy = style.wavy_underline;
        key.underline_color = style.underline_color;
        key.line_height_ratio = style.line_height_ratio;
        key.ellipsis = style.ellipsis;
        key.highlights_hash = hash_highlights(highlights);

        if (const auto it = cache_map_.find(key); it != cache_map_.end()) {
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            return it->second->value;
        }

        ShapedText shaped = build_shaped_text(text, style, highlights, wrap_width, scale_factor, atlas);
        auto& entry = lru_list_.emplace_front(key, std::move(shaped));
        cache_map_.emplace(entry.key, lru_list_.begin());
        cached_bytes_ += entry.bytes();
        while (lru_list_.size() > 1 && (lru_list_.size() > kMaxCacheEntries || cached_bytes_ > kMaxCacheBytes)) {
            const auto& back = lru_list_.back();
            cached_bytes_ -= back.bytes();
            cache_map_.erase(back.key);
            lru_list_.pop_back();
        }
        return lru_list_.front().value;
    }

    Pixels measure_caret_x(
        std::string_view text,
        std::size_t utf8_byte_offset,
        const TextStyle& style) override {
        if (text.empty() || utf8_byte_offset == 0) {
            return px(0.0f);
        }
        auto* layout = hit_layout(text, style);
        const auto& wide = hit_.wide;
        if (!layout) {
            return px(0.0f);
        }
        const std::size_t utf16_pos = utf8_byte_to_utf16_index(text, utf8_byte_offset);
        FLOAT x = 0.0f;
        FLOAT y = 0.0f;
        DWRITE_HIT_TEST_METRICS metrics{};
        const UINT32 idx = static_cast<UINT32>(std::min(utf16_pos, wide.size()));
        if (idx == wide.size() && idx > 0) {
            if (SUCCEEDED(layout->HitTestTextPosition(idx - 1, TRUE, &x, &y, &metrics))) {
                return px(x);
            }
        } else if (SUCCEEDED(layout->HitTestTextPosition(idx, FALSE, &x, &y, &metrics))) {
            return px(x);
        }
        return px(0.0f);
    }

    std::size_t hit_test_utf8_offset(
        std::string_view text,
        Pixels x,
        const TextStyle& style) override {
        if (text.empty()) {
            return 0;
        }
        auto* layout = hit_layout(text, style);
        const auto& wide = hit_.wide;
        if (!layout) {
            return 0;
        }
        BOOL is_trailing = FALSE;
        BOOL is_inside = FALSE;
        DWRITE_HIT_TEST_METRICS metrics{};
        if (FAILED(layout->HitTestPoint(x.value, 0.0f, &is_trailing, &is_inside, &metrics))) {
            return 0;
        }
        const std::size_t utf16_idx = metrics.textPosition + (is_trailing ? metrics.length : 0u);
        return utf16_index_to_utf8_byte(wide, utf16_idx);
    }

    std::size_t cache_size() const noexcept override { return cache_map_.size(); }

    void clear_cache() override {
        cache_map_.clear();
        lru_list_.clear();
        cached_bytes_ = 0;
        glyph_cache_.clear();
        formats_.clear();
        hit_ = {};
    }

private:
    static constexpr std::size_t kMaxCacheEntries = 2048;

    static constexpr std::size_t kMaxCacheBytes = 16 * 1024 * 1024;

    struct CacheEntry {
        std::string text;
        std::string family;
        LayoutCacheKey key;
        ShapedText value;

        CacheEntry(LayoutCacheKey lookup, ShapedText shaped)
            : text(lookup.text), family(lookup.family), key(lookup), value(std::move(shaped)) {
            key.text = text;
            key.family = family;
        }

        std::size_t bytes() const noexcept {
            return sizeof(CacheEntry) + text.capacity() + family.capacity() + value.glyphs.capacity() * sizeof(ShapedGlyph) +
                   value.underline_bounds.capacity() * sizeof(Bounds<ScaledPixels>) +
                   value.underline_spans.capacity() * sizeof(ShapedUnderlineSpan) +
                   value.background_quads.capacity() * sizeof(ShapedHighlightQuad);
        }
    };

    struct HitLayout {
        std::string text;
        std::wstring wide;
        TextStyle style;
        ComPtr<IDWriteTextLayout> layout;
    };

    IDWriteTextLayout* hit_layout(std::string_view text, const TextStyle& style) {
        if (hit_.text != text || hit_.style != style) {
            hit_.text = text;
            hit_.wide = utf8_to_wide(text);
            hit_.style = style;
            hit_.layout = create_dwrite_layout(hit_.wide, style, std::nullopt);
        }
        return hit_.layout.Get();
    }

    struct FormatEntry {
        FontSpec font;
        Pixels size;
        bool cjk = false;
        bool wrap = false;
        ComPtr<IDWriteTextFormat> format;
        ComPtr<IDWriteInlineObject> ellipsis;
    };

    FormatEntry* text_format(const TextStyle& style, bool cjk, bool wrap) {
        const auto found = std::ranges::find_if(formats_, [&](const auto& entry) {
            return entry.font == style.font && entry.size == style.font_size && entry.cjk == cjk && entry.wrap == wrap;
        });
        if (found != formats_.end()) {
            formats_.splice(formats_.begin(), formats_, found);
            return &formats_.front();
        }
        FormatEntry entry{style.font, style.font_size, cjk, wrap, {}, {}};
        std::wstring family;
        if (style.font.family.empty() ||
            style.font.family == "Segoe UI Variable Text" ||
            style.font.family == "Segoe UI Variable") {
            family = has_segoe_var_text_ ? L"Segoe UI Variable Text" : L"Segoe UI";
        } else {
            family = utf8_to_wide(style.font.family);
        }
        const auto result = factory_->CreateTextFormat(
            family.c_str(), nullptr, to_dwrite_weight(style.font.weight),
            style.font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, std::max(1.0f, style.font_size.value),
            cjk ? L"zh-CN" : default_locale_.c_str(), &entry.format);
        if (FAILED(result)) return nullptr;
        if (ui_cjk_fallback_) {
            ComPtr<IDWriteTextFormat1> fmt1;
            if (SUCCEEDED(entry.format.As(&fmt1)) && fmt1) {
                (void)fmt1->SetFontFallback(ui_cjk_fallback_.Get());
            }
        }
        entry.format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (formats_.size() == 32) formats_.pop_back();
        formats_.push_front(std::move(entry));
        return &formats_.front();
    }

    ComPtr<IDWriteTextLayout> create_dwrite_layout(
        const std::wstring& wide,
        const TextStyle& style,
        std::optional<Pixels> wrap_width) {
        auto* format = text_format(style, contains_cjk_codepoint(wide), wrap_width.has_value() && !style.ellipsis);
        if (!format) return nullptr;
        const float max_w = wrap_width.has_value() ? std::max(1.0f, wrap_width->value) : 1e6f;

        ComPtr<IDWriteTextLayout> layout;
        const HRESULT lhr = factory_->CreateTextLayout(
            wide.c_str(),
            static_cast<UINT32>(wide.size()),
            format->format.Get(),
            max_w,
            1e6f,
            &layout);
        if (FAILED(lhr) || !layout) {
            return nullptr;
        }
        if (style.ellipsis && wrap_width.has_value()) {
            if (!format->ellipsis) factory_->CreateEllipsisTrimmingSign(format->format.Get(), &format->ellipsis);
            if (format->ellipsis) {
                DWRITE_TRIMMING trimming{};
                trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                trimming.delimiter = 0;
                trimming.delimiterCount = 0;
                layout->SetTrimming(&trimming, format->ellipsis.Get());
            }
        }
        if (style.underline && !wide.empty()) {
            const DWRITE_TEXT_RANGE range{0, static_cast<UINT32>(wide.size())};
            layout->SetUnderline(TRUE, range);
        }
        return layout;
    }

    ShapedText build_shaped_text(
        std::string_view text,
        const TextStyle& style,
        std::span<const TextHighlightRun> highlights,
        std::optional<Pixels> wrap_width,
        float scale_factor,
        TextureAtlas& atlas) {
        ShapedText out;
        out.line_height = px(style.font_size.value * style.line_height_ratio);
        if (text.empty()) {
            out.size = Size<Pixels>{px(0.0f), out.line_height};
            return out;
        }

        const std::wstring wide = utf8_to_wide(text);
        ComPtr<IDWriteTextLayout> layout = create_dwrite_layout(wide, style, wrap_width);
        if (!layout) {
            return out;
        }

        struct PendingBgRange {
            UINT32 start = 0;
            UINT32 len = 0;
            Hsla color{};
        };
        std::vector<PendingBgRange> bg_ranges;

        for (const auto& hl : highlights) {
            if (hl.byte_end <= hl.byte_start || hl.byte_start >= text.size()) {
                continue;
            }
            const std::size_t u16_start = utf8_byte_to_utf16_index(text, hl.byte_start);
            const std::size_t u16_end = utf8_byte_to_utf16_index(text, std::min(hl.byte_end, text.size()));
            if (u16_end <= u16_start || u16_start >= wide.size()) {
                continue;
            }
            const DWRITE_TEXT_RANGE range{
                static_cast<UINT32>(u16_start),
                static_cast<UINT32>(std::min(u16_end, wide.size()) - u16_start)};

            if (hl.style.font_weight.has_value()) {
                layout->SetFontWeight(to_dwrite_weight(*hl.style.font_weight), range);
            }
            if (hl.style.italic.has_value()) {
                layout->SetFontStyle(
                    *hl.style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range);
            }
            if (hl.style.underline) {
                layout->SetUnderline(TRUE, range);
            }
            if (hl.style.color.has_value() || hl.style.underline_color.has_value() || hl.style.wavy_underline) {
                auto* eff = new RunDrawingEffect();
                eff->text_color = hl.style.color;
                eff->underline_color = hl.style.underline_color;
                eff->wavy_underline = hl.style.wavy_underline;
                layout->SetDrawingEffect(eff, range);
                eff->Release();
            }
            if (hl.style.background_color.has_value()) {
                bg_ranges.push_back(PendingBgRange{range.startPosition, range.length, *hl.style.background_color});
            }
        }

        DWRITE_TEXT_METRICS metrics{};
        float draw_y_offset = 0.0f;
        if (SUCCEEDED(layout->GetMetrics(&metrics))) {
            float measured_w = std::ceil(metrics.widthIncludingTrailingWhitespace);
            if (style.ellipsis && wrap_width.has_value()) {
                measured_w = std::min(measured_w, wrap_width->value);
            }
            const float raw_h = metrics.height;
            const float box_h = (metrics.lineCount <= 1)
                                    ? std::ceil(raw_h)
                                    : std::ceil(std::max(raw_h, out.line_height.value));
            const float raw_offset = std::max(0.0f, (box_h - raw_h) * 0.5f);
            draw_y_offset = (scale_factor > 0.0f)
                                ? (std::round(raw_offset * scale_factor) / scale_factor)
                                : raw_offset;
            out.size = Size<Pixels>{px(measured_w), px(box_h)};
            out.line_count = std::max<std::uint32_t>(1, metrics.lineCount);
        }

        for (const auto& bgr : bg_ranges) {
            UINT32 actual_count = 0;
            layout->HitTestTextRange(bgr.start, bgr.len, 0.0f, draw_y_offset, nullptr, 0, &actual_count);
            if (actual_count > 0) {
                std::vector<DWRITE_HIT_TEST_METRICS> htm(actual_count);
                if (SUCCEEDED(layout->HitTestTextRange(
                        bgr.start, bgr.len, 0.0f, draw_y_offset, htm.data(), actual_count, &actual_count))) {
                    for (UINT32 i = 0; i < actual_count; ++i) {
                        if (htm[i].width > 0.0f && htm[i].height > 0.0f) {
                            out.background_quads.push_back(ShapedHighlightQuad{
                                Bounds<ScaledPixels>{
                                    Point<ScaledPixels>{
                                        ScaledPixels{htm[i].left * scale_factor},
                                        ScaledPixels{htm[i].top * scale_factor}},
                                    Size<ScaledPixels>{
                                        ScaledPixels{htm[i].width * scale_factor},
                                        ScaledPixels{htm[i].height * scale_factor}}},
                                bgr.color});
                        }
                    }
                }
            }
        }

        GlyphCollector collector;
        collector.factory = factory_.Get();
        collector.factory2 = factory2_.Get();
        collector.rendering_params = rendering_params_.Get();
        collector.atlas = &atlas;
        collector.font_faces = &font_faces_;
        collector.glyph_cache = &glyph_cache_;
        collector.scale_factor = scale_factor;
        collector.default_wavy_underline = style.wavy_underline;
        collector.default_underline_color = style.underline_color;
        collector.out = &out;
        layout->Draw(nullptr, &collector, 0.0f, draw_y_offset);

        return out;
    }

    ComPtr<IDWriteFactory> factory_;
    ComPtr<IDWriteFactory2> factory2_;
    ComPtr<IDWriteRenderingParams> rendering_params_;
    ComPtr<IDWriteFontFallback> ui_cjk_fallback_;
    bool has_segoe_var_text_ = false;
    std::wstring default_locale_ = L"en-US";
    std::uint64_t atlas_generation_ = 0;
    std::size_t cached_bytes_ = 0;
    HitLayout hit_;
    std::list<FormatEntry> formats_;
    std::list<CacheEntry> lru_list_;
    std::unordered_map<LayoutCacheKey, std::list<CacheEntry>::iterator, LayoutCacheKeyHash> cache_map_;
    std::unordered_map<IDWriteFontFace*, ComPtr<IDWriteFontFace>> font_faces_;
    std::unordered_map<AtlasKey, CachedGlyphMetrics, AtlasKeyHash> glyph_cache_;
};

} // namespace

std::unique_ptr<TextSystem> create_text_system() {
    return std::make_unique<DirectWriteTextSystem>();
}

} // namespace cgui
