module;

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

module cgui;

namespace cgui {
namespace {

using Box = Bounds<ScaledPixels>;
using Radii = Corners<ScaledPixels>;
using Pixel = std::uint32_t;
constexpr int kTileSide = 64;
constexpr float kByteScale = 1.0f / 255.0f;

struct PixelRect {
    int left;
    int top;
    int right;
    int bottom;

    PixelRect intersect(PixelRect other) const {
        return {std::max(left, other.left), std::max(top, other.top), std::min(right, other.right),
                std::min(bottom, other.bottom)};
    }
};

struct RoundedRect {
    float left;
    float top;
    float right;
    float bottom;
    Radii radii;

    RoundedRect(Box bounds, Radii corners)
        : left(bounds.left().value), top(bounds.top().value), right(bounds.right().value), bottom(bounds.bottom().value),
          radii(corners.clamp_radii_for_quad_size(bounds.size)) {}

    float radius(float horizontal, float vertical) const {
        if (vertical > (top + bottom) * 0.5f) {
            return horizontal > (left + right) * 0.5f ? radii.bottom_right.value : radii.bottom_left.value;
        }
        return horizontal > (left + right) * 0.5f ? radii.top_right.value : radii.top_left.value;
    }

    bool covers(PixelRect area) const {
        const float inset_x = std::min(static_cast<float>(area.left) - left, right - static_cast<float>(area.right));
        const float inset_y = std::min(static_cast<float>(area.top) - top, bottom - static_cast<float>(area.bottom));
        return inset_x >= 0.0f && inset_y >= 0.0f &&
               std::max(inset_x, inset_y) >= std::max({radii.top_left.value, radii.top_right.value,
                                                        radii.bottom_left.value, radii.bottom_right.value});
    }

    float coverage(float horizontal, float vertical) const {
        const float offset_x = std::max(left - horizontal, horizontal - right);
        const float offset_y = std::max(top - vertical, vertical - bottom);
        const float corner = radius(horizontal, vertical);
        float distance = std::max(offset_x, offset_y);
        if (offset_x > -corner && offset_y > -corner) {
            const float edge_x = offset_x + corner;
            const float edge_y = offset_y + corner;
            distance = std::sqrt(edge_x * edge_x + edge_y * edge_y) - corner;
        }
        return std::clamp(0.5f - distance, 0.0f, 1.0f);
    }
};

struct Clip {
    RoundedRect shape;
    bool whole;

    Clip(const ContentMask& mask, PixelRect bounds) : shape(mask.bounds, mask.corner_radii), whole(shape.covers(bounds)) {}

    float coverage(float horizontal, float vertical) const {
        return whole ? 1.0f : shape.coverage(horizontal, vertical);
    }
};

float unit(float value) { return std::clamp(value, 0.0f, 1.0f); }

float luminance(Rgba color) { return color.r * 0.2126f + color.g * 0.7152f + color.b * 0.0722f; }

Rgba mix(Rgba first, Rgba second, float amount) {
    return {first.r + (second.r - first.r) * amount, first.g + (second.g - first.g) * amount,
            first.b + (second.b - first.b) * amount, first.a + (second.a - first.a) * amount};
}

Rgba premultiply(Rgba color) {
    return {color.r * color.a, color.g * color.a, color.b * color.a, color.a};
}

Pixel packed(Rgba color) {
    const auto channel = [](float value) { return static_cast<Pixel>(unit(value) * 255.0f + 0.5f); };
    return (channel(color.a) << 24) | (channel(color.r) << 16) | (channel(color.g) << 8) | channel(color.b);
}

void source_over(Pixel& pixel, Rgba source, float coverage) {
    const float alpha = source.a * coverage;
    if (alpha <= 0.0001f) return;
    const float inverse = 1.0f - alpha;
    const float scale = 255.0f * coverage;
    const auto channel = [=](unsigned shift, float value) {
        const float background = static_cast<float>((pixel >> shift) & 255u);
        return static_cast<Pixel>(std::min(255.0f, value * scale + background * inverse) + 0.5f) << shift;
    };
    pixel = channel(24, source.a) | channel(16, source.r) | channel(8, source.g) | channel(0, source.b);
}

void fill(Pixel* start, int count, Rgba color) {
    if (color.a >= 1.0f) {
        std::fill_n(start, count, packed(color));
    } else if (color.a > 0.0f) {
        for (int index = 0; index < count; ++index) source_over(start[index], color, 1.0f);
    }
}

struct Surface {
    Pixel* data;
    std::size_t stride;

    Pixel* row(int vertical) const { return data + static_cast<std::size_t>(vertical) * stride; }

    void clear(PixelRect area, Pixel color) const {
        for (int line = area.top; line < area.bottom; ++line) {
            std::fill(row(line) + area.left, row(line) + area.right, color);
        }
    }
};

RoundedRect inner_box(const Quad& quad) {
    const auto& border = quad.border_widths;
    const auto& box = quad.bounds;
    const auto& radii = quad.corner_radii;
    const auto inner = Box::from_corners({box.left() + border.left, box.top() + border.top},
                                         {box.right() - border.right, box.bottom() - border.bottom});
    return {inner, {radii.top_left - std::max(border.left, border.top),
                    radii.top_right - std::max(border.right, border.top),
                    radii.bottom_right - std::max(border.right, border.bottom),
                    radii.bottom_left - std::max(border.left, border.bottom)}};
}

void paint_quad(Surface surface, PixelRect area, const Quad& quad) {
    const Clip clip(quad.content_mask, area);
    const RoundedRect outer(quad.bounds, quad.corner_radii);
    const auto inner = inner_box(quad);
    const bool bordered = quad.border_widths.any_positive() && !inner.covers(area);
    const auto background = premultiply(quad.background);
    if (clip.whole && !bordered && !quad.has_gradient && outer.covers(area)) {
        for (int line = area.top; line < area.bottom; ++line) {
            fill(surface.row(line) + area.left, area.right - area.left, background);
        }
        return;
    }
    const auto border = premultiply(quad.border_color);
    const bool solid_border = inner.left >= inner.right || inner.top >= inner.bottom;
    const float cosine = quad.has_gradient ? std::cos(quad.gradient_angle_rad) : 0.0f;
    const float sine = quad.has_gradient ? std::sin(quad.gradient_angle_rad) : 0.0f;
    const float gradient_x = cosine / std::max(1.0f, outer.right - outer.left);
    const float gradient_y = sine / std::max(1.0f, outer.bottom - outer.top);
    for (int line = area.top; line < area.bottom; ++line) {
        auto* row = surface.row(line);
        const float vertical = static_cast<float>(line) + 0.5f;
        const float base = (vertical - outer.top) * gradient_y + 0.5f * (1.0f - cosine - sine);
        for (int column = area.left; column < area.right; ++column) {
            const float horizontal = static_cast<float>(column) + 0.5f;
            const float coverage = outer.coverage(horizontal, vertical) * clip.coverage(horizontal, vertical);
            if (coverage <= 0.0f) continue;
            auto color = background;
            if (quad.has_gradient) {
                const float weight = unit(base + (horizontal - outer.left) * gradient_x);
                color = premultiply(mix(quad.background, quad.background_end, weight));
            }
            if (bordered) {
                const float inv_ba = 1.0f - border.a;
                const Rgba over_bg{
                    border.r + color.r * inv_ba,
                    border.g + color.g * inv_ba,
                    border.b + color.b * inv_ba,
                    border.a + color.a * inv_ba,
                };
                color = solid_border ? over_bg : mix(over_bg, color, inner.coverage(horizontal, vertical));
            }
            source_over(row[column], color, coverage);
        }
    }
}

float erf_approx(float value) {
    const float magnitude = std::abs(value);
    const float factor = 1.0f + (0.278393f + (0.230389f + 0.078108f * magnitude * magnitude) * magnitude) * magnitude;
    const float square = factor * factor;
    return std::copysign(1.0f - 1.0f / (square * square), value);
}

void paint_shadow(Surface surface, PixelRect area, const Shadow& shadow) {
    const Clip clip(shadow.content_mask, area);
    const RoundedRect box(shadow.bounds, shadow.corner_radii);
    const float sigma = std::max(0.5f, shadow.blur_radius.value * 0.5f);
    const float inverse = 0.70710678f / sigma;
    const float half_width = shadow.bounds.size.width.value * 0.5f;
    const float half_height = shadow.bounds.size.height.value * 0.5f;
    const auto color = premultiply(shadow.color);
    struct Tap {
        float half_span;
        float weight;
    };
    for (int line = area.top; line < area.bottom; ++line) {
        const float vertical = static_cast<float>(line) + 0.5f;
        const float local_y = vertical - (box.top + half_height);
        const float start = std::max(local_y - half_height, -3.0f * sigma);
        const float end = std::min(local_y + half_height, 3.0f * sigma);
        if (start >= end) continue;
        const float step = (end - start) * 0.25f;
        std::array<std::array<Tap, 4>, 2> taps{};
        for (std::size_t index = 0; index < 4; ++index) {
            const float sample = start + (static_cast<float>(index) + 0.5f) * step;
            const float distance = sample / sigma;
            const float weight = std::exp(-0.5f * distance * distance) * 0.39894228f * step / sigma;
            for (std::size_t side = 0; side < 2; ++side) {
                const float corner = box.radius(side ? box.right : box.left, vertical);
                const float delta = std::min(half_height - corner - std::abs(local_y - sample), 0.0f);
                const float half_span = half_width - corner + std::sqrt(std::max(0.0f, corner * corner - delta * delta));
                taps[side][index] = {half_span, weight};
            }
        }
        auto* row = surface.row(line);
        for (int column = area.left; column < area.right; ++column) {
            const float horizontal = static_cast<float>(column) + 0.5f;
            const float local_x = horizontal - (box.left + half_width);
            float opacity = 0.0f;
            for (const auto& tap : taps[local_x > 0.0f]) {
                opacity += (erf_approx((local_x + tap.half_span) * inverse) -
                            erf_approx((local_x - tap.half_span) * inverse)) * 0.5f * tap.weight;
            }
            source_over(row[column], color, unit(opacity) * clip.coverage(horizontal, vertical));
        }
    }
}

void paint_underline(Surface surface, PixelRect area, const Underline& underline) {
    const Clip clip(underline.content_mask, area);
    const auto color = premultiply(underline.color);
    const float half_height = std::max(1.5f, underline.bounds.size.height.value * 0.5f);
    const float half_stroke = std::max(1.0f, underline.thickness.value) * 0.5f;
    const float amplitude = std::max(0.5f, half_height - half_stroke);
    const float frequency = 6.2831853f / std::max(4.0f, half_height * 3.0f);
    for (int column = area.left; column < area.right; ++column) {
        const float horizontal = static_cast<float>(column) + 0.5f;
        const float wave = underline.wavy ? std::sin((horizontal - underline.bounds.left().value) * frequency) * amplitude : 0.0f;
        const float center = underline.bounds.top().value + half_height + wave;
        for (int line = area.top; line < area.bottom; ++line) {
            const float vertical = static_cast<float>(line) + 0.5f;
            const float coverage = underline.wavy ? unit(half_stroke + 0.5f - std::abs(vertical - center)) : 1.0f;
            source_over(surface.row(line)[column], color, coverage * clip.coverage(horizontal, vertical));
        }
    }
}

struct FixedPoint {
    std::int64_t horizontal;
    std::int64_t vertical;

    static FixedPoint vertex(const PathVertex& input) {
        return {std::llround(std::clamp(input.position.x.value, -2.0e6f, 2.0e6f) * 256.0f),
                std::llround(std::clamp(input.position.y.value, -2.0e6f, 2.0e6f) * 256.0f)};
    }
};

struct Edge {
    std::int64_t step_x;
    std::int64_t step_y;
    std::int64_t origin;
    std::int64_t threshold;

    Edge(FixedPoint from, FixedPoint to)
        : step_x(from.vertical - to.vertical), step_y(to.horizontal - from.horizontal),
          origin(-step_x * from.horizontal - step_y * from.vertical),
          threshold(step_x > 0 || (step_x == 0 && step_y > 0) ? 0 : 1) {}

    std::int64_t at(FixedPoint point) const {
        return origin + step_x * point.horizontal + step_y * point.vertical;
    }
};

void paint_triangle(Surface surface, PixelRect area, const PathVertex* vertices, const ContentMask& mask) {
    const auto first = FixedPoint::vertex(vertices[0]);
    auto second = FixedPoint::vertex(vertices[1]);
    auto third = FixedPoint::vertex(vertices[2]);
    const auto determinant = Edge(first, second).at(third);
    if (!determinant) return;
    if (determinant < 0) std::swap(second, third);
    const Edge edge0(second, third), edge1(third, first), edge2(first, second);
    const auto& color0 = vertices[0].color;
    const auto& color1 = vertices[determinant > 0 ? 1 : 2].color;
    const auto& color2 = vertices[determinant > 0 ? 2 : 1].color;
    const bool solid = color0 == color1 && color0 == color2;
    const auto solid_color = premultiply(color0);
    const float reciprocal = 1.0f / std::abs(static_cast<float>(determinant));
    const Clip clip(mask, area);
    for (int line = area.top; line < area.bottom; ++line) {
        const FixedPoint start{area.left * 256LL + 128, line * 256LL + 128};
        auto value0 = edge0.at(start);
        auto value1 = edge1.at(start);
        auto value2 = edge2.at(start);
        auto* row = surface.row(line);
        for (int column = area.left; column < area.right; ++column) {
            if (value0 >= edge0.threshold && value1 >= edge1.threshold && value2 >= edge2.threshold) {
                auto color = solid_color;
                if (!solid) {
                    const float weight1 = static_cast<float>(value1) * reciprocal;
                    const float weight2 = static_cast<float>(value2) * reciprocal;
                    auto interpolate = [=](float base, float next, float last) {
                        return base + (next - base) * weight1 + (last - base) * weight2;
                    };
                    color = premultiply({interpolate(color0.r, color1.r, color2.r), interpolate(color0.g, color1.g, color2.g),
                                         interpolate(color0.b, color1.b, color2.b), interpolate(color0.a, color1.a, color2.a)});
                }
                source_over(row[column], color, clip.coverage(static_cast<float>(column) + 0.5f, static_cast<float>(line) + 0.5f));
            }
            value0 += edge0.step_x * 256;
            value1 += edge1.step_x * 256;
            value2 += edge2.step_x * 256;
        }
    }
}

class TextureView {
public:
    TextureView(const AtlasTexturePage& page, const AtlasTile& tile)
        : stride_(static_cast<std::size_t>(page.width) * page.bytes_per_pixel()),
          origin_(page.pixels.data() + tile.bounds.top().value * stride_ + tile.bounds.left().value * page.bytes_per_pixel()),
          width_(tile.bounds.size.width.value), height_(tile.bounds.size.height.value) {}

    const std::uint8_t* point(float horizontal, float vertical) const {
        return origin_ + static_cast<int>(std::clamp(vertical, 0.0f, static_cast<float>(height_ - 1))) * stride_ +
               static_cast<int>(std::clamp(horizontal, 0.0f, static_cast<float>(width_ - 1))) * 4;
    }

    template <bool mono>
    auto sample(float horizontal, float vertical) const {
        const float texel_x = std::clamp(horizontal - 0.5f, 0.0f, static_cast<float>(width_ - 1));
        const float texel_y = std::clamp(vertical - 0.5f, 0.0f, static_cast<float>(height_ - 1));
        const auto left = static_cast<int>(texel_x);
        const auto top = static_cast<int>(texel_y);
        const float weight_x = texel_x - static_cast<float>(left);
        const float weight_y = texel_y - static_cast<float>(top);
        const auto* start = origin_ + top * stride_ + left * (mono ? 1 : 4);
        const auto* end = start + (left + 1 < width_ ? (mono ? 1 : 4) : 0);
        const auto below = top + 1 < height_ ? stride_ : 0;
        if constexpr (mono) {
            const float upper = start[0] + (end[0] - start[0]) * weight_x;
            const float lower = start[below] + (end[below] - start[below]) * weight_x;
            return (upper + (lower - upper) * weight_y) * kByteScale;
        } else {
            return mix(mix(color(start), color(end), weight_x), mix(color(start + below), color(end + below), weight_x), weight_y);
        }
    }

    static Rgba color(const std::uint8_t* bytes) {
        return {bytes[2] * kByteScale, bytes[1] * kByteScale, bytes[0] * kByteScale, bytes[3] * kByteScale};
    }

    const std::uint8_t* row(int index) const { return origin_ + index * stride_; }
    float width() const { return static_cast<float>(width_); }
    float height() const { return static_cast<float>(height_); }

private:
    std::size_t stride_;
    const std::uint8_t* origin_;
    int width_;
    int height_;
};

void paint_mono(Surface surface, PixelRect area, const MonochromeSprite& sprite, const TextureView& texture) {
    const Clip clip(sprite.content_mask, area);
    const auto color = premultiply(sprite.color);
    const float left = sprite.bounds.left().value;
    const float top = sprite.bounds.top().value;
    const float scale_x = texture.width() / sprite.bounds.size.width.value;
    const float scale_y = texture.height() / sprite.bounds.size.height.value;
    const bool aligned = scale_x == 1.0f && scale_y == 1.0f && left == std::floor(left) && top == std::floor(top);
    for (int line = area.top; line < area.bottom; ++line) {
        auto* row = surface.row(line);
        const float vertical = static_cast<float>(line) + 0.5f;
        const auto* mask = aligned ? texture.row(line - static_cast<int>(top)) : nullptr;
        for (int column = area.left; column < area.right; ++column) {
            const float horizontal = static_cast<float>(column) + 0.5f;
            const float coverage = aligned ? mask[column - static_cast<int>(left)] * kByteScale :
                texture.sample<true>((horizontal - left) * scale_x, (vertical - top) * scale_y);
            source_over(row[column], color, coverage * clip.coverage(horizontal, vertical));
        }
    }
}

struct GammaRamp {
    float exponent = 0.0f;
    std::array<float, 256> values{};

    void update(float gamma) {
        if (exponent == gamma) return;
        exponent = gamma;
        for (std::size_t index = 0; index < values.size(); ++index) {
            values[index] = std::pow(static_cast<float>(index) * kByteScale, gamma);
        }
    }
};

void paint_subpixel(Surface surface, PixelRect area, const SubpixelSprite& sprite, const TextureView& texture) {
    thread_local GammaRamp ramp;
    ramp.update(std::clamp(sprite.inv_gamma, 0.30f, 1.0f));
    const float lightness = unit(luminance(sprite.color));
    const Clip clip(sprite.content_mask, area);
    const float scale_x = texture.width() / sprite.bounds.size.width.value;
    const float scale_y = texture.height() / sprite.bounds.size.height.value;
    const auto corrected = [lightness](std::uint8_t channel) {
        const float dark = 1.0f - ramp.values[255 - channel];
        return dark + (ramp.values[channel] - dark) * lightness;
    };
    for (int line = area.top; line < area.bottom; ++line) {
        auto* row = surface.row(line);
        const float vertical = static_cast<float>(line) + 0.5f;
        const float texel_y = (vertical - sprite.bounds.top().value) * scale_y;
        for (int column = area.left; column < area.right; ++column) {
            const float horizontal = static_cast<float>(column) + 0.5f;
            const auto* texel = texture.point((horizontal - sprite.bounds.left().value) * scale_x, texel_y);
            if (!(texel[0] | texel[1] | texel[2])) continue;
            const float alpha = sprite.color.a * clip.coverage(horizontal, vertical);
            const float red = corrected(texel[2]) * alpha;
            const float green = corrected(texel[1]) * alpha;
            const float blue = corrected(texel[0]) * alpha;
            const auto blend = [background = row[column]](unsigned shift, float foreground, float opacity) {
                const float channel = static_cast<float>((background >> shift) & 255u);
                return static_cast<Pixel>(channel + (foreground * 255.0f - channel) * opacity + 0.5f) << shift;
            };
            row[column] = blend(24, 1.0f, std::max({red, green, blue})) | blend(16, sprite.color.r, red) |
                          blend(8, sprite.color.g, green) | blend(0, sprite.color.b, blue);
        }
    }
}

Rgba inspect_color(Rgba sample, const ExternalTextureQuad& texture, float horizontal, float vertical) {
    const float exposure = std::max(0.0f, texture.exposure);
    const float red = unit(sample.r * exposure);
    const float green = unit(sample.g * exposure);
    const float blue = unit(sample.b * exposure);
    Rgba result{red, green, blue, sample.a};
    switch (texture.channel_mode) {
        case TextureChannelMode::Red: result = {red, 0.0f, 0.0f}; break;
        case TextureChannelMode::Green: result = {0.0f, green, 0.0f}; break;
        case TextureChannelMode::Blue: result = {0.0f, 0.0f, blue}; break;
        case TextureChannelMode::Alpha: result = {sample.a, sample.a, sample.a}; break;
        case TextureChannelMode::Luminance: {
            const float gray = unit(luminance(sample) * exposure);
            result = {gray, gray, gray};
            break;
        }
        case TextureChannelMode::Rgba: break;
    }
    if (texture.checkerboard_bg) {
        const auto cell = static_cast<int>(horizontal / 8.0f) + static_cast<int>(vertical / 8.0f);
        const float shade = (cell & 1) ? 0.12f : 0.18f;
        result = mix({shade, shade, shade}, result.with_alpha(1.0f), result.a);
    }
    return result;
}

void paint_image(Surface surface, PixelRect area, const TextureView& texture, Box bounds, Radii corners,
                 const ContentMask& mask, float opacity, bool grayscale, const ExternalTextureQuad* external = nullptr) {
    const Clip clip(mask, area);
    const RoundedRect shape(bounds, corners);
    const bool whole = shape.covers(area);
    const bool nearest = external && external->filter_mode == TextureFilterMode::Nearest;
    const auto uv = external ? external->uv_bounds : Bounds<float>{{0.0f, 0.0f}, {1.0f, 1.0f}};
    const float step_x = texture.width() * uv.size.width / bounds.size.width.value;
    const float step_y = texture.height() * uv.size.height / bounds.size.height.value;
    for (int line = area.top; line < area.bottom; ++line) {
        auto* row = surface.row(line);
        const float vertical = static_cast<float>(line) + 0.5f;
        const float local_y = vertical - shape.top;
        const float texel_y = uv.origin.y * texture.height() + local_y * step_y;
        for (int column = area.left; column < area.right; ++column) {
            const float horizontal = static_cast<float>(column) + 0.5f;
            const float local_x = horizontal - shape.left;
            const float texel_x = uv.origin.x * texture.width() + local_x * step_x;
            auto color = nearest ? TextureView::color(texture.point(texel_x, texel_y)) : texture.sample<false>(texel_x, texel_y);
            if (external) color = inspect_color(color, *external, local_x, local_y);
            if (grayscale) color.r = color.g = color.b = luminance(color);
            const float coverage = whole ? 1.0f : shape.coverage(horizontal, vertical);
            source_over(row[column], premultiply(color), opacity * coverage * clip.coverage(horizontal, vertical));
        }
    }
}

struct Triangle {
    std::array<PathVertex, 3> vertices;
    ContentMask content_mask;
    bool operator==(const Triangle&) const = default;
};

using DrawItem = std::variant<Quad, Shadow, Triangle, Underline, MonochromeSprite, SubpixelSprite, PolychromeSprite,
                              ExternalTextureQuad>;

struct Tile {
    PixelRect bounds{};
    std::vector<std::size_t> current;
    std::vector<std::size_t> previous;
};

struct Command {
    DrawItem primitive;
    PixelRect bounds{};
    const AtlasTexturePage* page = nullptr;

    void render(Surface surface, PixelRect tile) const {
        const auto area = tile.intersect(bounds);
        std::visit([&](const auto& item) {
            using Item = std::remove_cvref_t<decltype(item)>;
            if constexpr (std::is_same_v<Item, Quad>) {
                paint_quad(surface, area, item);
            } else if constexpr (std::is_same_v<Item, Shadow>) {
                paint_shadow(surface, area, item);
            } else if constexpr (std::is_same_v<Item, Triangle>) {
                paint_triangle(surface, area, item.vertices.data(), item.content_mask);
            } else if constexpr (std::is_same_v<Item, Underline>) {
                paint_underline(surface, area, item);
            } else if constexpr (std::is_same_v<Item, MonochromeSprite>) {
                paint_mono(surface, area, item, TextureView(*page, item.tile));
            } else if constexpr (std::is_same_v<Item, SubpixelSprite>) {
                paint_subpixel(surface, area, item, TextureView(*page, item.tile));
            } else if constexpr (std::is_same_v<Item, PolychromeSprite>) {
                paint_image(surface, area, TextureView(*page, item.tile), item.bounds, item.corner_radii,
                            item.content_mask, item.opacity, item.grayscale);
            } else {
                paint_image(surface, area, TextureView(*page, item.fallback_tile), item.bounds, item.corner_radii,
                            item.content_mask, item.opacity, false, &item);
            }
        }, primitive);
    }
};

class CpuRenderer final : public Renderer {
public:
    CpuRenderer(Size<DevicePixels> size, std::function<void(BgraFrame)> present) : present_(std::move(present)) {
        resize(size);
    }

    RendererBackend backend() const noexcept override { return RendererBackend::Cpu; }
    RenderStats last_stats() const noexcept override { return stats_; }
    bool read_frame(const FrameReader& reader) override { return ready_ && reader(frame()); }

    void resize(Size<DevicePixels> size) override {
        if (size == size_) return;
        size_ = size;
        ready_ = false;
        tiles_.clear();
        previous_.clear();
        if (size.is_empty()) {
            pixels_.clear();
            return;
        }
        const int width = size.width.value;
        const int height = size.height.value;
        pixels_.resize(static_cast<std::size_t>(width) * height);
        columns_ = (width + kTileSide - 1) / kTileSide;
        tiles_.reserve(static_cast<std::size_t>(columns_) * ((height + kTileSide - 1) / kTileSide));
        for (int top = 0; top < height; top += kTileSide) {
            for (int left = 0; left < width; left += kTileSide) {
                tiles_.push_back({{left, top, std::min(left + kTileSide, width), std::min(top + kTileSide, height)}, {}, {}});
            }
        }
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear) override {
        stats_ = {};
        stats_.replayed_layers = scene.replayed_layers();
        if (size_.is_empty()) return;
        const auto generation = atlas ? atlas->generation() : 0;
        const auto background = packed(premultiply(clear));
        const bool redraw_all = !ready_ || generation != generation_ || background != background_;
        items_.clear();
        dirty_.clear();
        for (auto& tile : tiles_) tile.current.clear();
        for (const auto& batch : scene.batches()) gather(scene, batch, atlas);
        for (std::size_t index = 0; index < tiles_.size(); ++index) {
            const auto& tile = tiles_[index];
            if (redraw_all || !std::equal(tile.current.begin(), tile.current.end(), tile.previous.begin(), tile.previous.end(),
                [&](std::size_t next, std::size_t old) { return items_[next].primitive == previous_[old].primitive; })) {
                dirty_.push_back(index);
            }
        }
        stats_.cpu_tiles = static_cast<std::uint32_t>(tiles_.size());
        stats_.cpu_tiles_redrawn = static_cast<std::uint32_t>(dirty_.size());
        const Surface surface{pixels_.data(), static_cast<std::size_t>(size_.width.value)};
        const auto render = [&](std::size_t index) {
            const auto& tile = tiles_[index];
            surface.clear(tile.bounds, background);
            for (auto command : tile.current) items_[command].render(surface, tile.bounds);
        };
        if (dirty_.size() >= 128) {
            const unsigned int hw = std::thread::hardware_concurrency();
            const std::size_t worker_count = std::min<std::size_t>(
                dirty_.size() / 32,
                hw > 1u ? static_cast<std::size_t>(hw) : 1u);
            if (worker_count > 1) {
                std::atomic<std::size_t> next_cursor{0};
                const std::size_t total = dirty_.size();
                constexpr std::size_t kTileChunkSize = 8;
                auto worker = [&]() {
                    for (;;) {
                        const std::size_t begin = next_cursor.fetch_add(kTileChunkSize, std::memory_order_relaxed);
                        if (begin >= total) break;
                        const std::size_t end = std::min(begin + kTileChunkSize, total);
                        for (std::size_t i = begin; i < end; ++i) {
                            render(dirty_[i]);
                        }
                    }
                };
                std::vector<std::jthread> workers;
                workers.reserve(worker_count - 1);
                for (std::size_t w = 1; w < worker_count; ++w) {
                    workers.emplace_back(worker);
                }
                worker();
            } else {
                for (const auto index : dirty_) render(index);
            }
        } else {
            for (const auto index : dirty_) render(index);
        }
        for (auto& tile : tiles_) tile.previous.swap(tile.current);
        previous_.swap(items_);
        background_ = background;
        generation_ = generation;
        ready_ = true;
        if (present_) {
            auto output = frame();
            if (!redraw_all) {
                Bounds<DevicePixels> damage;
                for (const auto index : dirty_) {
                    const auto area = tiles_[index].bounds;
                    damage = damage.union_with(Bounds<DevicePixels>::from_corners(
                        {DevicePixels{area.left}, DevicePixels{area.top}}, {DevicePixels{area.right}, DevicePixels{area.bottom}}));
                }
                output.damage = damage;
            }
            present_(output);
        }
    }

private:
    BgraFrame frame() const {
        return {size_, static_cast<std::uint32_t>(size_.width.value) * 4u,
                reinterpret_cast<const std::uint8_t*>(pixels_.data()), std::nullopt};
    }

    template <typename Item>
    void append(Item item, Box bounds, const AtlasTexturePage* page = nullptr, bool smooth = false) {
        if (bounds.is_empty() || item.content_mask.bounds.is_empty()) return;
        const auto visible = bounds.intersect(item.content_mask.bounds);
        if (visible.is_empty()) return;
        const auto edge = [](float value, int limit) {
            return static_cast<int>(std::clamp(value, 0.0f, static_cast<float>(limit)));
        };
        const auto left = smooth ? std::floor(visible.left().value) :
            std::max(std::ceil(bounds.left().value - 0.5f), std::floor(visible.left().value));
        const auto top = smooth ? std::floor(visible.top().value) :
            std::max(std::ceil(bounds.top().value - 0.5f), std::floor(visible.top().value));
        const auto right = smooth ? std::ceil(visible.right().value) :
            std::min(std::ceil(bounds.right().value - 0.5f), std::ceil(visible.right().value));
        const auto bottom = smooth ? std::ceil(visible.bottom().value) :
            std::min(std::ceil(bounds.bottom().value - 0.5f), std::ceil(visible.bottom().value));
        const PixelRect area{edge(left, size_.width.value), edge(top, size_.height.value),
                             edge(right, size_.width.value), edge(bottom, size_.height.value)};
        if (area.left >= area.right || area.top >= area.bottom) return;
        if constexpr (!std::is_same_v<Item, Triangle>) item.order = 0;
        if constexpr (std::is_same_v<Item, ExternalTextureQuad>) {
            item.native_srv = nullptr;
            item.native_owner.reset();
        }
        const auto index = items_.size();
        items_.push_back({item, area, page});
        for (int line = area.top / kTileSide; line <= (area.bottom - 1) / kTileSide; ++line) {
            for (int column = area.left / kTileSide; column <= (area.right - 1) / kTileSide; ++column) {
                auto& tile = tiles_[static_cast<std::size_t>(line) * columns_ + column];
                if constexpr (std::is_same_v<Item, Quad>) {
                    if (!item.has_gradient && item.background.a == 1.0f && !item.border_widths.any_positive() &&
                        RoundedRect(item.bounds, item.corner_radii).covers(tile.bounds) && Clip(item.content_mask, tile.bounds).whole) {
                        tile.current.clear();
                    }
                }
                tile.current.push_back(index);
            }
        }
    }

    void path(const Path& path) {
        for (std::size_t index = 0; index + 2 < path.vertices.size(); index += 3) {
            const auto* points = path.vertices.data() + index;
            const auto first = points[0].position;
            const auto second = points[1].position;
            const auto third = points[2].position;
            const auto bounds = Box::from_corners({std::min({first.x, second.x, third.x}), std::min({first.y, second.y, third.y})},
                                                   {std::max({first.x, second.x, third.x}), std::max({first.y, second.y, third.y})});
            append(Triangle{{points[0], points[1], points[2]}, path.content_mask}, bounds, nullptr, true);
        }
    }

    template <typename Sprite>
    void image(const Sprite& sprite, const AtlasTile& tile, const TextureAtlas* atlas, AtlasKind expected) {
        const auto* page = atlas ? atlas->find_page(tile.texture_id) : nullptr;
        if (!page || page->kind != expected || tile.bounds.is_empty() || tile.bounds.left().value < 0 ||
            tile.bounds.top().value < 0 || tile.bounds.right().value > page->width || tile.bounds.bottom().value > page->height) {
            ++stats_.unavailable_textures;
            return;
        }
        append(sprite, sprite.bounds, page);
    }

    void gather(const Scene& scene, const PrimitiveBatch& batch, const TextureAtlas* atlas) {
        const auto before = items_.size();
        for (std::size_t index = batch.start; index < batch.start + batch.count; ++index) {
            switch (batch.kind) {
                case PrimitiveKind::Quad: {
                    const auto& quad = scene.quads()[index];
                    append(quad, quad.bounds, nullptr, true);
                    ++stats_.quads;
                    break;
                }
                case PrimitiveKind::Shadow: {
                    const auto& shadow = scene.shadows()[index];
                    const auto radius = ScaledPixels{3.0f * std::max(1.0f, shadow.blur_radius.value)};
                    append(shadow, shadow.bounds.dilate(radius), nullptr, true);
                    ++stats_.shadows;
                    break;
                }
                case PrimitiveKind::Path:
                    path(scene.paths()[index]);
                    ++stats_.paths;
                    break;
                case PrimitiveKind::Underline: {
                    const auto& underline = scene.underlines()[index];
                    append(underline, underline.bounds);
                    ++stats_.underlines;
                    break;
                }
                case PrimitiveKind::MonochromeSprite: {
                    const auto& sprite = scene.monochrome_sprites()[index];
                    image(sprite, sprite.tile, atlas, AtlasKind::Monochrome);
                    ++stats_.mono_sprites;
                    break;
                }
                case PrimitiveKind::SubpixelSprite: {
                    const auto& sprite = scene.subpixel_sprites()[index];
                    image(sprite, sprite.tile, atlas, AtlasKind::Subpixel);
                    ++stats_.subpixel_sprites;
                    break;
                }
                case PrimitiveKind::PolychromeSprite: {
                    const auto& sprite = scene.polychrome_sprites()[index];
                    image(sprite, sprite.tile, atlas, AtlasKind::Polychrome);
                    ++stats_.poly_sprites;
                    break;
                }
                case PrimitiveKind::ExternalTexture: {
                    const auto& texture = scene.external_textures()[index];
                    image(texture, texture.fallback_tile, atlas, AtlasKind::Polychrome);
                    ++stats_.external_textures;
                    break;
                }
            }
        }
        if (items_.size() != before) ++stats_.draw_calls;
    }

    std::function<void(BgraFrame)> present_;
    Size<DevicePixels> size_{};
    int columns_ = 0;
    bool ready_ = false;
    Pixel background_ = 0;
    std::uint64_t generation_ = 0;
    std::vector<Pixel> pixels_;
    std::vector<Tile> tiles_;
    std::vector<Command> items_;
    std::vector<Command> previous_;
    std::vector<std::size_t> dirty_;
    RenderStats stats_{};
};

} // namespace

std::unique_ptr<Renderer> create_cpu_renderer(Size<DevicePixels> size, std::function<void(BgraFrame)> present) {
    return std::make_unique<CpuRenderer>(size, std::move(present));
}

} // namespace cgui
