export module cgui:renderer;

import std;

import :geometry;
import :color;
import :atlas;
import :scene;
import :platform;

export namespace cgui {

struct RenderStats {
    std::uint32_t draw_calls = 0;
    std::uint32_t replayed_layers = 0;
    std::uint32_t quads = 0;
    std::uint32_t shadows = 0;
    std::uint32_t paths = 0;
    std::uint32_t underlines = 0;
    std::uint32_t mono_sprites = 0;
    std::uint32_t subpixel_sprites = 0;
    std::uint32_t poly_sprites = 0;
    std::uint32_t external_textures = 0;
    std::uint32_t unavailable_textures = 0;
    std::uint64_t atlas_bytes_uploaded = 0;
    std::uint64_t instance_bytes_uploaded = 0;
    std::uint64_t present_pixels = 0; // D3D11 window, including full presents
    bool partial_present = false;
    std::uint32_t cpu_tiles = 0;
    std::uint32_t cpu_tiles_redrawn = 0;
};

using FrameReader = std::function<bool(BgraFrame)>;

class Renderer {
public:
    virtual ~Renderer() = default;

    virtual RendererBackend backend() const noexcept = 0;
    virtual std::string_view fallback_reason() const noexcept { return {}; }
    virtual bool read_frame(const FrameReader& reader) = 0;

    virtual void resize(Size<DevicePixels> new_size) = 0;
    virtual void draw(
        const Scene& scene,
        const TextureAtlas* atlas,
        Rgba clear_color = Rgba{0.09f, 0.09f, 0.11f, 1.0f}) = 0;

    void draw(const Scene& scene, Rgba clear_color = Rgba{0.09f, 0.09f, 0.11f, 1.0f}) {
        draw(scene, nullptr, clear_color);
    }

    virtual void* native_device() const noexcept { return nullptr; }
    virtual void* native_device_context() const noexcept { return nullptr; }

    virtual RenderStats last_stats() const noexcept = 0;
};

std::unique_ptr<Renderer> create_renderer(PlatformWindow& window);
std::unique_ptr<Renderer> create_cpu_renderer(Size<DevicePixels> size, std::function<void(BgraFrame)> present = {});

} // namespace cgui
