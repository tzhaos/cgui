module;

#ifdef _WIN32
#include <windows.h>
#elif defined(__ANDROID__)
#include <android/log.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

module cgui;

namespace cgui {

#ifdef _WIN32
std::unique_ptr<Renderer> create_d3d11_renderer(const PlatformWindow& window);
std::unique_ptr<Renderer> create_d3d12_renderer(const PlatformWindow& window);
std::unique_ptr<Renderer> create_opengl_renderer(const PlatformWindow& window);
#endif
std::unique_ptr<Renderer> create_vulkan_renderer(const PlatformWindow& window);

namespace {

std::unique_ptr<Renderer> software_surface(PlatformWindow& window, Size<DevicePixels> size) {
    return create_cpu_renderer(size, [&window](BgraFrame frame) { window.present_cpu_frame(frame); });
}

class ResilientRenderer final : public Renderer {
public:
    ResilientRenderer(PlatformWindow& window, RendererBackend target)
        : window_(window), size_(window.drawable_size()) {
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
#ifdef _WIN32
        switch (target) {
            case RendererBackend::D3D12: return create_d3d12_renderer(window);
            case RendererBackend::Vulkan: return create_vulkan_renderer(window);
            case RendererBackend::OpenGL: return create_opengl_renderer(window);
            case RendererBackend::D3D11:
            case RendererBackend::Auto:
            default:
                return create_d3d11_renderer(window);
        }
#else
        switch (target) {
            case RendererBackend::Vulkan:
            case RendererBackend::Auto:
                return create_vulkan_renderer(window);
            default:
                throw std::runtime_error("cgui: requested GPU backend unavailable on this platform");
        }
#endif
    }

    void switch_to_cpu(const std::runtime_error& error) {
        reason_ = error.what();
#ifdef _WIN32
        OutputDebugStringA(("cgui: switched to CPU rendering: " + reason_ + "\n").c_str());
#elif defined(__ANDROID__)
        __android_log_print(ANDROID_LOG_WARN, "cgui", "switched to CPU rendering: %s", reason_.c_str());
#endif
        active_.reset();
        active_ = software_surface(window_, size_);
    }

    PlatformWindow& window_;
    Size<DevicePixels> size_;
    std::unique_ptr<Renderer> active_;
    std::string reason_;
};

#ifndef _WIN32
char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equals_ascii_icase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) {
            return false;
        }
    }
    return true;
}
#endif

} // namespace

std::unique_ptr<Renderer> create_renderer(PlatformWindow& window) {
    auto preference = window.renderer_preference();
    if (preference == RendererBackend::Auto) {
#ifdef _WIN32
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
#else
        if (const char* env = std::getenv("CGUI_RENDERER"); env && *env) {
            const std::string_view value{env};
            if (equals_ascii_icase(value, "cpu")) preference = RendererBackend::Cpu;
            else if (equals_ascii_icase(value, "vulkan")) preference = RendererBackend::Vulkan;
        }
#endif
    }
    switch (preference) {
        case RendererBackend::Cpu: return software_surface(window, window.drawable_size());
        case RendererBackend::D3D11:
        case RendererBackend::D3D12:
        case RendererBackend::Vulkan:
        case RendererBackend::OpenGL:
        case RendererBackend::Auto:
            return std::make_unique<ResilientRenderer>(window, preference);
    }
    throw std::invalid_argument("cgui: unknown renderer");
}

} // namespace cgui
