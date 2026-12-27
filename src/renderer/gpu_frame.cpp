module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

module cgui:gpu_frame;

import :geometry;
import :color;
import :platform;
import :atlas;
import :scene;
import :renderer;

namespace cgui::gpu {

inline constexpr std::size_t kPipelineCount = static_cast<std::size_t>(PrimitiveKind::ExternalTexture) + 1;

constexpr std::size_t align_up(std::size_t value, std::size_t alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

struct alignas(16) Globals {
    float viewport_width = 1.0f;
    float viewport_height = 1.0f;
    float atlas_width = 1.0f;
    float atlas_height = 1.0f;
    std::uint32_t base_index = 0;
    std::uint32_t padding[3]{};
};

struct Draw {
    PrimitiveKind kind{};
    std::uint32_t first = 0;
    std::uint32_t vertices = 6;
    std::uint32_t instances = 1;
    const AtlasTexturePage* page = nullptr;
    const ExternalTextureQuad* external = nullptr;
    bool nearest = false;

    std::size_t pipeline() const noexcept { return static_cast<std::size_t>(kind); }
    std::uint32_t elements() const noexcept { return kind == PrimitiveKind::Path ? vertices : instances; }
    Globals globals(std::uint32_t width, std::uint32_t height) const noexcept {
        return {static_cast<float>(width), static_cast<float>(height),
                page ? static_cast<float>(page->width) : 1.0f, page ? static_cast<float>(page->height) : 1.0f, first};
    }
};

struct AtlasCopy {
    const AtlasTexturePage* page = nullptr;
    Bounds<DevicePixels> bounds{};
    std::size_t offset = 0;
    std::size_t row_pitch = 0;
};

using Float4 = std::array<float, 4>;

Float4 color(Rgba rgba) noexcept { return {rgba.r, rgba.g, rgba.b, rgba.a}; }

Float4 premultiplied(Rgba rgba) noexcept { return {rgba.r * rgba.a, rgba.g * rgba.a, rgba.b * rgba.a, rgba.a}; }

template <typename Unit>
Float4 rect(Bounds<Unit> bounds) noexcept {
    return {static_cast<float>(bounds.origin.x.value), static_cast<float>(bounds.origin.y.value),
            static_cast<float>(bounds.size.width.value), static_cast<float>(bounds.size.height.value)};
}

Float4 radii(Corners<ScaledPixels> corners) noexcept {
    return {corners.top_left.value, corners.top_right.value, corners.bottom_right.value, corners.bottom_left.value};
}

struct ChangedBytes {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::size_t size() const noexcept { return end - begin; }
};

struct Stream {
    std::vector<Float4> values;
    std::size_t offset = 0;
    std::uint32_t stride = 0;

    std::size_t size() const noexcept { return values.size() * sizeof(Float4); }
    const std::uint8_t* data() const noexcept { return reinterpret_cast<const std::uint8_t*>(values.data()); }

    ChangedBytes changes(const Stream& previous, bool replaced) const noexcept {
        if (values.empty()) return {};
        if (replaced || size() != previous.size()) return {0, size()};
        if (!std::memcmp(data(), previous.data(), size())) return {};
        ChangedBytes range{0, size()};
        const auto block = static_cast<std::size_t>(stride) * 8;
        while (range.size() > block && !std::memcmp(data() + range.begin, previous.data() + range.begin, block)) {
            range.begin += block;
        }
        while (range.size() > block && !std::memcmp(data() + range.end - block, previous.data() + range.end - block, block)) {
            range.end -= block;
        }
        return range;
    }
};

using Streams = std::array<Stream, kPipelineCount>;

class Frame {
public:
    std::vector<Draw> draws;
    std::vector<AtlasCopy> copies;
    RenderStats stats{};
    std::size_t upload_size = 0;
    Streams streams;

    void encode(const Scene& scene, const TextureAtlas* atlas, RendererBackend backend, std::size_t alignment = 16) {
        stats = {};
        stats.replayed_layers = scene.replayed_layers();
        draws.clear();
        copies.clear();
        for (auto& stream : streams) stream.values.clear();
        for (const auto& batch : scene.batches()) {
            if (batch.kind == PrimitiveKind::ExternalTexture) {
                for (std::size_t index = batch.start; index < batch.start + batch.count; ++index) {
                    encode_texture(scene.external_textures()[index], atlas, backend);
                }
                continue;
            }
            const auto* page = atlas ? atlas->find_page(batch.texture_id) : nullptr;
            const auto count = static_cast<std::uint32_t>(batch.count);
            if (batch.kind >= PrimitiveKind::MonochromeSprite && !page) {
                stats.unavailable_textures += count;
                continue;
            }
            auto& draw = start(batch.kind, page);
            draw.instances = count;
            draw.nearest = batch.kind == PrimitiveKind::SubpixelSprite;
            for (std::size_t index = batch.start; index < batch.start + batch.count; ++index) {
                switch (batch.kind) {
                    case PrimitiveKind::Shadow: append(scene.shadows()[index]); break;
                    case PrimitiveKind::Quad: append(scene.quads()[index]); break;
                    case PrimitiveKind::Path: append(scene.paths()[index]); break;
                    case PrimitiveKind::Underline: append(scene.underlines()[index]); break;
                    case PrimitiveKind::MonochromeSprite: append(scene.monochrome_sprites()[index]); break;
                    case PrimitiveKind::SubpixelSprite: append(scene.subpixel_sprites()[index]); break;
                    case PrimitiveKind::PolychromeSprite: append(scene.polychrome_sprites()[index]); break;
                    case PrimitiveKind::ExternalTexture: break;
                }
            }
            finish(draw);
        }
        stats.draw_calls = static_cast<std::uint32_t>(draws.size());
        upload_size = 0;
        for (auto& stream : streams) {
            if (stream.values.empty()) continue;
            stream.offset = align_up(upload_size, alignment);
            upload_size = stream.offset + stream.size();
        }
    }

    template <typename Revision>
    void plan_copies(std::size_t offset_alignment, std::size_t pitch_alignment, Revision revision) {
        seen_.clear();
        for (const auto& draw : draws) {
            const auto* page = draw.page;
            if (!page) continue;
            if (seen_.size() <= page->id) seen_.resize(page->id + 1);
            if (seen_[page->id]) continue;
            seen_[page->id] = true;
            const auto uploaded = revision(*page);
            if (uploaded == page->revision) continue;
            const auto bounds = page->dirty_since(uploaded);
            const auto row_bytes = bounds.size.width.value * page->bytes_per_pixel();
            const auto pitch = align_up(row_bytes, pitch_alignment);
            const auto offset = align_up(upload_size, offset_alignment);
            copies.push_back({page, bounds, offset, pitch});
            upload_size = offset + pitch * bounds.size.height.value;
            stats.atlas_bytes_uploaded += row_bytes * bounds.size.height.value;
        }
    }

    void write(std::uint8_t* destination, Streams& resident, bool replaced) {
        for (std::size_t index = 0; index < streams.size(); ++index) {
            const auto& stream = streams[index];
            const auto& previous = resident[index];
            const auto changed = stream.changes(previous, replaced || stream.offset != previous.offset);
            if (!changed.size()) continue;
            std::memcpy(destination + stream.offset + changed.begin, stream.data() + changed.begin, changed.size());
            stats.instance_bytes_uploaded += changed.size();
        }
        streams.swap(resident);
        for (const auto& copy : copies) {
            const auto bytes = copy.page->bytes_per_pixel();
            const auto stride = copy.page->width * bytes;
            const auto* source = copy.page->pixels.data() + copy.bounds.top().value * stride + copy.bounds.left().value * bytes;
            for (int row = 0; row < copy.bounds.size.height.value; ++row) {
                std::memcpy(destination + copy.offset + row * copy.row_pitch, source + row * stride,
                            copy.bounds.size.width.value * bytes);
            }
        }
    }

private:
    Draw& start(PrimitiveKind kind, const AtlasTexturePage* page) {
        auto& draw = draws.emplace_back();
        draw.kind = kind;
        batch_start_ = streams[draw.pipeline()].size();
        draw.page = page;
        return draw;
    }

    void finish(Draw& draw) {
        auto& stream = streams[draw.pipeline()];
        const auto bytes = stream.size() - batch_start_;
        if (draw.kind == PrimitiveKind::Path) {
            draw.vertices = static_cast<std::uint32_t>(bytes / (4 * sizeof(Float4)));
            draw.instances = 1;
        }
        stream.stride = static_cast<std::uint32_t>(bytes / draw.elements());
        draw.first = static_cast<std::uint32_t>(batch_start_ / stream.stride);
    }

    void push(std::initializer_list<Float4> attributes) {
        auto& values = streams[draws.back().pipeline()].values;
        values.insert(values.end(), attributes);
    }

    void append(const Quad& quad) {
        const auto& edges = quad.border_widths;
        const auto& mask = quad.content_mask;
        push({rect(quad.bounds), radii(quad.corner_radii), color(quad.background),
            color(quad.background_end), color(quad.border_color), {edges.top.value, edges.right.value, edges.bottom.value, edges.left.value},
            rect(mask.bounds), radii(mask.corner_radii), quad.has_gradient ?
                Float4{1.0f, std::cos(quad.gradient_angle_rad), std::sin(quad.gradient_angle_rad), 0.0f} : Float4{}});
        ++stats.quads;
    }

    void append(const Shadow& shadow) {
        const auto& mask = shadow.content_mask;
        push({rect(shadow.bounds), radii(shadow.corner_radii), color(shadow.color),
                                        rect(mask.bounds), radii(mask.corner_radii), {shadow.blur_radius.value}});
        ++stats.shadows;
    }

    void append(const Path& path) {
        const auto& mask = path.content_mask;
        for (const auto& vertex : path.vertices) {
            push({{vertex.position.x.value, vertex.position.y.value}, color(vertex.color),
                                            rect(mask.bounds), radii(mask.corner_radii)});
        }
        ++stats.paths;
    }

    void append(const Underline& underline) {
        const auto& mask = underline.content_mask;
        push({rect(underline.bounds), color(underline.color), rect(mask.bounds), radii(mask.corner_radii),
                                       {underline.thickness.value, underline.wavy ? 1.0f : 0.0f}});
        ++stats.underlines;
    }

    void append(const MonochromeSprite& sprite) {
        const auto& mask = sprite.content_mask;
        push({rect(sprite.bounds), rect(sprite.tile.bounds), color(sprite.color),
                                       rect(mask.bounds), radii(mask.corner_radii)});
        ++stats.mono_sprites;
    }

    void append(const SubpixelSprite& sprite) {
        const auto& mask = sprite.content_mask;
        push({rect(sprite.bounds), rect(sprite.tile.bounds), color(sprite.color),
                                       rect(mask.bounds), radii(mask.corner_radii), {sprite.inv_gamma}});
        ++stats.subpixel_sprites;
    }

    void append(const PolychromeSprite& sprite) {
        const auto& mask = sprite.content_mask;
        push({rect(sprite.bounds), rect(sprite.tile.bounds), radii(sprite.corner_radii),
            rect(mask.bounds), radii(mask.corner_radii), {sprite.opacity, sprite.grayscale ? 1.0f : 0.0f}});
        ++stats.poly_sprites;
    }

    void encode_texture(const ExternalTextureQuad& texture, const TextureAtlas* atlas, RendererBackend backend) {
        const bool native = texture.native_srv && texture.native_backend == backend;
        const auto* page = !native && atlas ? atlas->find_page(texture.fallback_tile.texture_id) : nullptr;
        if (!native && !page) {
            ++stats.unavailable_textures;
            return;
        }
        auto& draw = start(PrimitiveKind::ExternalTexture, page);
        draw.external = native ? &texture : nullptr;
        draw.nearest = texture.filter_mode == TextureFilterMode::Nearest;
        const auto& uv = texture.uv_bounds;
        Float4 region{uv.origin.x, uv.origin.y, uv.size.width, uv.size.height};
        Float4 limits{0.0f, 0.0f, 1.0f, 1.0f};
        if (page) {
            const auto tile = rect(texture.fallback_tile.bounds);
            const auto width = static_cast<float>(page->width);
            const auto height = static_cast<float>(page->height);
            region = {(tile[0] + uv.origin.x * tile[2]) / width, (tile[1] + uv.origin.y * tile[3]) / height,
                      uv.size.width * tile[2] / width, uv.size.height * tile[3] / height};
            limits = {(tile[0] + 0.5f) / width, (tile[1] + 0.5f) / height,
                      (tile[0] + tile[2] - 0.5f) / width, (tile[1] + tile[3] - 0.5f) / height};
        }
        const auto& mask = texture.content_mask;
        push({rect(texture.bounds), region, radii(texture.corner_radii), rect(mask.bounds),
            radii(mask.corner_radii), {texture.opacity, texture.exposure, static_cast<float>(texture.channel_mode),
            texture.checkerboard_bg ? 1.0f : 0.0f}, limits});
        finish(draw);
        ++stats.external_textures;
    }

    std::vector<std::uint8_t> seen_;
    std::size_t batch_start_ = 0;
};

}
