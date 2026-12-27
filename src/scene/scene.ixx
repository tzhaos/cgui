export module cgui:scene;

import std;

import :geometry;
import :platform;
import :color;
import :atlas;

export namespace cgui {

using DrawOrder = std::uint64_t;

constexpr DrawOrder make_draw_order(std::int32_t z_layer, std::uint32_t sequence) noexcept {
    const std::uint32_t biased_layer = static_cast<std::uint32_t>(z_layer) ^ 0x80000000u;
    return (static_cast<std::uint64_t>(biased_layer) << 32) | static_cast<std::uint64_t>(sequence);
}

struct ContentMask {
    Bounds<ScaledPixels> bounds{};
    Corners<ScaledPixels> corner_radii{};

    constexpr bool operator==(const ContentMask&) const noexcept = default;

    static constexpr ContentMask infinite() noexcept {
        return ContentMask{
            Bounds<ScaledPixels>{
                Point<ScaledPixels>{ScaledPixels{-1e6f}, ScaledPixels{-1e6f}},
                Size<ScaledPixels>{ScaledPixels{2e6f}, ScaledPixels{2e6f}}},
            Corners<ScaledPixels>{}};
    }

    constexpr ContentMask intersect(const ContentMask& other) const noexcept {
        const auto b = bounds.intersect(other.bounds);
        const bool other_tighter =
            other.bounds.size.width.value * other.bounds.size.height.value <=
            bounds.size.width.value * bounds.size.height.value;
        return ContentMask{b, other_tighter ? other.corner_radii : corner_radii};
    }
};

struct Quad {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    Corners<ScaledPixels> corner_radii{};
    Rgba background{};
    Rgba background_end{};
    float gradient_angle_rad = 0.0f;
    bool has_gradient = false;
    Rgba border_color{};
    Edges<ScaledPixels> border_widths{};
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const Quad&) const = default;
};

struct Shadow {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    Corners<ScaledPixels> corner_radii{};
    ScaledPixels blur_radius{};
    Rgba color{};
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const Shadow&) const = default;
};

struct MonochromeSprite {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    AtlasTile tile{};
    Rgba color{};
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const MonochromeSprite&) const = default;
};

struct SubpixelSprite {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    AtlasTile tile{};
    Rgba color{};
    float inv_gamma = 1.0f / 1.8f;
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const SubpixelSprite&) const = default;
};

struct PolychromeSprite {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    Corners<ScaledPixels> corner_radii{};
    AtlasTile tile{};
    float opacity = 1.0f;
    bool grayscale = false;
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const PolychromeSprite&) const = default;
};

enum class TextureChannelMode : std::uint8_t {
    Rgba = 0,
    Red = 1,
    Green = 2,
    Blue = 3,
    Alpha = 4,
    Luminance = 5,
};

enum class TextureFilterMode : std::uint8_t {
    Linear = 0,
    Nearest = 1,
};

struct ExternalTextureQuad {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    Corners<ScaledPixels> corner_radii{};
    void* native_srv = nullptr;
    Bounds<float> uv_bounds{Point<float>{0.0f, 0.0f}, Size<float>{1.0f, 1.0f}};
    float opacity = 1.0f;
    float exposure = 1.0f;
    TextureChannelMode channel_mode = TextureChannelMode::Rgba;
    TextureFilterMode filter_mode = TextureFilterMode::Linear;
    bool checkerboard_bg = false;
    ContentMask content_mask = ContentMask::infinite();
    AtlasTile fallback_tile{};
    RendererBackend native_backend = RendererBackend::D3D11;
    std::shared_ptr<void> native_owner;

    bool operator==(const ExternalTextureQuad&) const = default;
};

struct Underline {
    DrawOrder order = 0;
    Bounds<ScaledPixels> bounds{};
    ScaledPixels thickness{1.0f};
    Rgba color{};
    bool wavy = false;
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const Underline&) const = default;
};

struct PathVertex {
    Point<ScaledPixels> position{};
    Rgba color{};

    bool operator==(const PathVertex&) const = default;
};

struct Path {
    DrawOrder order = 0;
    std::vector<PathVertex> vertices;
    ContentMask content_mask = ContentMask::infinite();

    bool operator==(const Path&) const = default;
};

enum class PrimitiveKind : std::uint8_t {
    Shadow,
    Quad,
    Path,
    Underline,
    MonochromeSprite,
    SubpixelSprite,
    PolychromeSprite,
    ExternalTexture,
};

struct PrimitiveBatch {
    PrimitiveKind kind = PrimitiveKind::Quad;
    std::uint32_t texture_id = 0;
    std::size_t start = 0;
    std::size_t count = 0;
};

class Scene {
public:
    void clear() noexcept {
        quads_.clear();
        shadows_.clear();
        paths_.clear();
        underlines_.clear();
        mono_sprites_.clear();
        subpixel_sprites_.clear();
        poly_sprites_.clear();
        ext_textures_.clear();
        batches_.clear();
        mask_stack_.clear();
        layer_stack_.clear();
        offset_stack_.clear();
        opacity_stack_.clear();
        next_sequence_ = 0;
        replayed_layers_ = 0;
    }

    void append_layer(const Scene& layer, bool cached) {
        const auto append = [this](auto& target, const auto& source) {
            if (source.empty()) return;
            const auto first = target.size();
            target.insert(target.end(), source.begin(), source.end());
            for (auto index = first; index < target.size(); ++index) target[index].order += next_sequence_;
        };
        append(quads_, layer.quads_);
        append(shadows_, layer.shadows_);
        append(paths_, layer.paths_);
        append(underlines_, layer.underlines_);
        append(mono_sprites_, layer.mono_sprites_);
        append(subpixel_sprites_, layer.subpixel_sprites_);
        append(poly_sprites_, layer.poly_sprites_);
        append(ext_textures_, layer.ext_textures_);
        next_sequence_ += layer.next_sequence_;
        replayed_layers_ += cached ? 1u : layer.replayed_layers_;
    }

    std::uint32_t replayed_layers() const noexcept { return replayed_layers_; }

    void push_layer(std::int32_t z_offset) { layer_stack_.push_back(current_layer() + z_offset); }
    void push_absolute_layer(std::int32_t z_layer) { layer_stack_.push_back(z_layer); }

    void pop_layer() noexcept {
        if (!layer_stack_.empty()) {
            layer_stack_.pop_back();
        }
    }

    std::int32_t current_layer() const noexcept {
        return layer_stack_.empty() ? 0 : layer_stack_.back();
    }

    void push_offset(Point<ScaledPixels> delta) {
        const Point<ScaledPixels> cur = current_offset();
        offset_stack_.push_back(Point<ScaledPixels>{cur.x + delta.x, cur.y + delta.y});
    }

    void pop_offset() noexcept {
        if (!offset_stack_.empty()) {
            offset_stack_.pop_back();
        }
    }

    Point<ScaledPixels> current_offset() const noexcept {
        return offset_stack_.empty() ? Point<ScaledPixels>{ScaledPixels{0.0f}, ScaledPixels{0.0f}}
                                     : offset_stack_.back();
    }

    void push_opacity(float alpha) {
        opacity_stack_.push_back(current_opacity() * std::clamp(alpha, 0.0f, 1.0f));
    }

    void pop_opacity() noexcept {
        if (!opacity_stack_.empty()) {
            opacity_stack_.pop_back();
        }
    }

    float current_opacity() const noexcept {
        return opacity_stack_.empty() ? 1.0f : opacity_stack_.back();
    }

    void push_content_mask(const ContentMask& mask) {
        ContentMask shifted = mask;
        const Point<ScaledPixels> off = current_offset();
        shifted.bounds.origin = Point<ScaledPixels>{
            mask.bounds.origin.x + off.x,
            mask.bounds.origin.y + off.y};
        if (mask_stack_.empty()) {
            mask_stack_.push_back(shifted);
        } else {
            mask_stack_.push_back(mask_stack_.back().intersect(shifted));
        }
    }

    void push_override_content_mask(const ContentMask& mask) { mask_stack_.push_back(mask); }

    void pop_content_mask() noexcept {
        if (!mask_stack_.empty()) {
            mask_stack_.pop_back();
        }
    }

    ContentMask current_content_mask() const noexcept {
        return mask_stack_.empty() ? ContentMask::infinite() : mask_stack_.back();
    }

    DrawOrder insert_quad(Quad quad) {
        const Point<ScaledPixels> off = current_offset();
        quad.bounds.origin = Point<ScaledPixels>{quad.bounds.origin.x + off.x, quad.bounds.origin.y + off.y};
        const float op = current_opacity();
        quad.background.a *= op;
        quad.background_end.a *= op;
        quad.border_color.a *= op;
        assign_order(quad.order);
        apply_mask(quad.content_mask);
        quad.corner_radii = quad.corner_radii.clamp_radii_for_quad_size(quad.bounds.size);
        quads_.push_back(quad);
        return quad.order;
    }

    DrawOrder insert_shadow(Shadow shadow) {
        const Point<ScaledPixels> off = current_offset();
        shadow.bounds.origin = Point<ScaledPixels>{shadow.bounds.origin.x + off.x, shadow.bounds.origin.y + off.y};
        shadow.color.a *= current_opacity();
        assign_order(shadow.order);
        apply_mask(shadow.content_mask);
        shadow.corner_radii = shadow.corner_radii.clamp_radii_for_quad_size(shadow.bounds.size);
        shadows_.push_back(shadow);
        return shadow.order;
    }

    DrawOrder insert_path(Path path) {
        if (path.vertices.size() < 3) {
            return make_draw_order(current_layer(), next_sequence_);
        }
        path.vertices.resize(path.vertices.size() - path.vertices.size() % 3);
        const Point<ScaledPixels> off = current_offset();
        const float op = current_opacity();
        for (auto& v : path.vertices) {
            v.position = Point<ScaledPixels>{v.position.x + off.x, v.position.y + off.y};
            v.color.a *= op;
        }
        assign_order(path.order);
        apply_mask(path.content_mask);
        paths_.push_back(std::move(path));
        return paths_.back().order;
    }

    DrawOrder insert_underline(Underline underline) {
        const Point<ScaledPixels> off = current_offset();
        underline.bounds.origin = Point<ScaledPixels>{
            underline.bounds.origin.x + off.x, underline.bounds.origin.y + off.y};
        underline.color.a *= current_opacity();
        assign_order(underline.order);
        apply_mask(underline.content_mask);
        underlines_.push_back(underline);
        return underline.order;
    }

    DrawOrder insert_monochrome_sprite(MonochromeSprite sprite) {
        const Point<ScaledPixels> off = current_offset();
        sprite.bounds.origin = Point<ScaledPixels>{sprite.bounds.origin.x + off.x, sprite.bounds.origin.y + off.y};
        sprite.color.a *= current_opacity();
        assign_order(sprite.order);
        apply_mask(sprite.content_mask);
        mono_sprites_.push_back(sprite);
        return sprite.order;
    }

    DrawOrder insert_subpixel_sprite(SubpixelSprite sprite) {
        const Point<ScaledPixels> off = current_offset();
        sprite.bounds.origin = Point<ScaledPixels>{sprite.bounds.origin.x + off.x, sprite.bounds.origin.y + off.y};
        sprite.color.a *= current_opacity();
        assign_order(sprite.order);
        apply_mask(sprite.content_mask);
        subpixel_sprites_.push_back(sprite);
        return sprite.order;
    }

    DrawOrder insert_polychrome_sprite(PolychromeSprite sprite) {
        const Point<ScaledPixels> off = current_offset();
        sprite.bounds.origin = Point<ScaledPixels>{sprite.bounds.origin.x + off.x, sprite.bounds.origin.y + off.y};
        sprite.opacity *= current_opacity();
        assign_order(sprite.order);
        apply_mask(sprite.content_mask);
        sprite.corner_radii = sprite.corner_radii.clamp_radii_for_quad_size(sprite.bounds.size);
        poly_sprites_.push_back(sprite);
        return sprite.order;
    }

    DrawOrder insert_external_texture(ExternalTextureQuad ext) {
        if (!ext.native_srv && !ext.fallback_tile.valid()) {
            return make_draw_order(current_layer(), next_sequence_);
        }
        const Point<ScaledPixels> off = current_offset();
        ext.bounds.origin = Point<ScaledPixels>{ext.bounds.origin.x + off.x, ext.bounds.origin.y + off.y};
        ext.opacity *= current_opacity();
        assign_order(ext.order);
        apply_mask(ext.content_mask);
        ext.corner_radii = ext.corner_radii.clamp_radii_for_quad_size(ext.bounds.size);
        ext_textures_.push_back(ext);
        return ext.order;
    }

    void finish() {
        auto order_stream = [](auto& items) {
            auto by_order = [](const auto& left, const auto& right) { return left.order < right.order; };
            if (!std::is_sorted(items.begin(), items.end(), by_order)) {
                std::stable_sort(items.begin(), items.end(), by_order);
            }
        };
        order_stream(shadows_);
        order_stream(quads_);
        order_stream(paths_);
        order_stream(underlines_);
        order_stream(mono_sprites_);
        order_stream(subpixel_sprites_);
        order_stream(poly_sprites_);
        order_stream(ext_textures_);

        batches_.clear();
        std::array<std::size_t, 8> idx{0, 0, 0, 0, 0, 0, 0, 0};

        auto push_batch = [&](PrimitiveKind kind, std::uint32_t tex_id, std::size_t pos, bool force_separate = false) {
            if (!force_separate && !batches_.empty() && batches_.back().kind == kind &&
                batches_.back().texture_id == tex_id && batches_.back().start + batches_.back().count == pos) {
                ++batches_.back().count;
            } else {
                batches_.push_back(PrimitiveBatch{kind, tex_id, pos, 1});
            }
        };

        while (true) {
            DrawOrder best_order = std::numeric_limits<DrawOrder>::max();
            int best_stream = -1;

            if (idx[0] < shadows_.size() && shadows_[idx[0]].order < best_order) {
                best_order = shadows_[idx[0]].order;
                best_stream = 0;
            }
            if (idx[1] < quads_.size() && quads_[idx[1]].order < best_order) {
                best_order = quads_[idx[1]].order;
                best_stream = 1;
            }
            if (idx[2] < paths_.size() && paths_[idx[2]].order < best_order) {
                best_order = paths_[idx[2]].order;
                best_stream = 2;
            }
            if (idx[3] < underlines_.size() && underlines_[idx[3]].order < best_order) {
                best_order = underlines_[idx[3]].order;
                best_stream = 3;
            }
            if (idx[4] < mono_sprites_.size() && mono_sprites_[idx[4]].order < best_order) {
                best_order = mono_sprites_[idx[4]].order;
                best_stream = 4;
            }
            if (idx[5] < subpixel_sprites_.size() && subpixel_sprites_[idx[5]].order < best_order) {
                best_order = subpixel_sprites_[idx[5]].order;
                best_stream = 5;
            }
            if (idx[6] < poly_sprites_.size() && poly_sprites_[idx[6]].order < best_order) {
                best_order = poly_sprites_[idx[6]].order;
                best_stream = 6;
            }
            if (idx[7] < ext_textures_.size() && ext_textures_[idx[7]].order < best_order) {
                best_order = ext_textures_[idx[7]].order;
                best_stream = 7;
            }

            if (best_stream < 0) {
                break;
            }

            switch (best_stream) {
                case 0: push_batch(PrimitiveKind::Shadow, 0, idx[0]++); break;
                case 1: push_batch(PrimitiveKind::Quad, 0, idx[1]++); break;
                case 2: push_batch(PrimitiveKind::Path, 0, idx[2]++); break;
                case 3: push_batch(PrimitiveKind::Underline, 0, idx[3]++); break;
                case 4: {
                    const std::uint32_t tex = mono_sprites_[idx[4]].tile.texture_id;
                    push_batch(PrimitiveKind::MonochromeSprite, tex, idx[4]++);
                    break;
                }
                case 5: {
                    const std::uint32_t tex = subpixel_sprites_[idx[5]].tile.texture_id;
                    push_batch(PrimitiveKind::SubpixelSprite, tex, idx[5]++);
                    break;
                }
                case 6: {
                    const std::uint32_t tex = poly_sprites_[idx[6]].tile.texture_id;
                    push_batch(PrimitiveKind::PolychromeSprite, tex, idx[6]++);
                    break;
                }
                case 7: {
                    push_batch(PrimitiveKind::ExternalTexture, 0, idx[7]++, /*force_separate=*/true);
                    break;
                }
                default: break;
            }
        }
    }

    const std::vector<Quad>& quads() const noexcept { return quads_; }
    const std::vector<Shadow>& shadows() const noexcept { return shadows_; }
    const std::vector<Path>& paths() const noexcept { return paths_; }
    const std::vector<Underline>& underlines() const noexcept { return underlines_; }
    const std::vector<MonochromeSprite>& monochrome_sprites() const noexcept { return mono_sprites_; }
    const std::vector<SubpixelSprite>& subpixel_sprites() const noexcept { return subpixel_sprites_; }
    const std::vector<PolychromeSprite>& polychrome_sprites() const noexcept { return poly_sprites_; }
    const std::vector<ExternalTextureQuad>& external_textures() const noexcept { return ext_textures_; }
    const std::vector<PrimitiveBatch>& batches() const noexcept { return batches_; }

private:
    void assign_order(DrawOrder& order) noexcept {
        if (order == 0) {
            order = make_draw_order(current_layer(), ++next_sequence_);
        }
    }

    void apply_mask(ContentMask& mask) const noexcept {
        if (!mask_stack_.empty()) {
            mask = mask.intersect(mask_stack_.back());
        }
    }

    std::vector<Quad> quads_;
    std::vector<Shadow> shadows_;
    std::vector<Path> paths_;
    std::vector<Underline> underlines_;
    std::vector<MonochromeSprite> mono_sprites_;
    std::vector<SubpixelSprite> subpixel_sprites_;
    std::vector<PolychromeSprite> poly_sprites_;
    std::vector<ExternalTextureQuad> ext_textures_;
    std::vector<PrimitiveBatch> batches_;
    std::vector<ContentMask> mask_stack_;
    std::vector<std::int32_t> layer_stack_;
    std::vector<Point<ScaledPixels>> offset_stack_;
    std::vector<float> opacity_stack_;
    std::uint32_t next_sequence_ = 0;
    std::uint32_t replayed_layers_ = 0;
};

} // namespace cgui
