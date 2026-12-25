module;

#include <windows.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

module cgui;

namespace cgui {

std::unique_ptr<Renderer> create_d3d11_renderer(const PlatformWindow& window);
std::unique_ptr<Renderer> create_d3d12_renderer(const PlatformWindow& window);
std::unique_ptr<Renderer> create_vulkan_renderer(const PlatformWindow& window);
std::unique_ptr<Renderer> create_opengl_renderer(const PlatformWindow& window);

namespace {

std::unique_ptr<Renderer> software_surface(PlatformWindow& window, Size<DevicePixels> size) {
    return create_cpu_renderer(size, [&window](BgraFrame frame) { window.present_cpu_frame(frame); });
}

class ResilientRenderer final : public Renderer {
public:
    ResilientRenderer(PlatformWindow& window, RendererBackend target)
        : window_(window), target_(target), size_(window.drawable_size()) {
        try {
            active_ = create_gpu_renderer(window, target);
        } catch (const std::runtime_error& error) {
            switch_to_cpu(error);
        }
    }

    RendererBackend backend() const noexcept override { return active_->backend(); }
    std::string_view fallback_reason() const noexcept override { return reason_; }
    void* native_device() const noexcept override { return active_->native_device(); }
    void* native_device_context() const noexcept override { return active_->native_device_context(); }
    RenderStats last_stats() const noexcept override { return active_->last_stats(); }
    bool read_frame(const FrameReader& reader) override { return active_->read_frame(reader); }

    void resize(Size<DevicePixels> size) override {
        size_ = size;
        try {
            active_->resize(size);
        } catch (const std::runtime_error& error) {
            if (backend() == RendererBackend::Cpu) throw;
            switch_to_cpu(error);
        }
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear) override {
        try {
            active_->draw(scene, atlas, clear);
        } catch (const std::runtime_error& error) {
            if (backend() == RendererBackend::Cpu) throw;
            switch_to_cpu(error);
            active_->draw(scene, atlas, clear);
        }
    }

private:
    static std::unique_ptr<Renderer> create_gpu_renderer(PlatformWindow& window, RendererBackend target) {
        switch (target) {
            case RendererBackend::D3D12: return create_d3d12_renderer(window);
            case RendererBackend::Vulkan: return create_vulkan_renderer(window);
            case RendererBackend::OpenGL: return create_opengl_renderer(window);
            case RendererBackend::D3D11:
            case RendererBackend::Automatic:
            default:
                return create_d3d11_renderer(window);
        }
    }

    void switch_to_cpu(const std::runtime_error& error) {
        reason_ = error.what();
        OutputDebugStringA(("cgui: switched to CPU rendering: " + reason_ + "\n").c_str());
        active_.reset();
        active_ = software_surface(window_, size_);
    }

    PlatformWindow& window_;
    RendererBackend target_;
    Size<DevicePixels> size_;
    std::unique_ptr<Renderer> active_;
    std::string reason_;
};

} // namespace

std::unique_ptr<Renderer> create_renderer(PlatformWindow& window) {
    auto preference = window.renderer_preference();
    if (preference == RendererBackend::Automatic) {
        wchar_t value[16]{};
        const auto length = GetEnvironmentVariableW(L"CGUI_RENDERER", value, 16);
        if (length && length < 16) {
            auto matches = [&](const wchar_t* name) { return CompareStringOrdinal(value, -1, name, -1, TRUE) == CSTR_EQUAL; };
            if (matches(L"cpu")) preference = RendererBackend::Cpu;
            else if (matches(L"d3d11")) preference = RendererBackend::D3D11;
            else if (matches(L"d3d12")) preference = RendererBackend::D3D12;
            else if (matches(L"vulkan")) preference = RendererBackend::Vulkan;
            else if (matches(L"opengl")) preference = RendererBackend::OpenGL;
        }
    }
    switch (preference) {
        case RendererBackend::Cpu: return software_surface(window, window.drawable_size());
        case RendererBackend::D3D11:
        case RendererBackend::D3D12:
        case RendererBackend::Vulkan:
        case RendererBackend::OpenGL:
        case RendererBackend::Automatic:
            return std::make_unique<ResilientRenderer>(window, preference);
    }
    throw std::invalid_argument("cgui: unknown renderer");
}

} // namespace cgui
