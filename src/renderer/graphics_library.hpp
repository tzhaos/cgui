#pragma once

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <cstdio>
#include <stdexcept>
#include <string>

namespace cgui {

class GraphicsLibrary {
public:
#ifdef _WIN32
    explicit GraphicsLibrary(const wchar_t* name) : module_(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
#else
    explicit GraphicsLibrary(const char* name) : module_(dlopen(name, RTLD_NOW | RTLD_LOCAL)) {}
#endif
    // Process-lifetime GPU runtime libraries (d3d11/d3d12/dxgi/vulkan-1/libvulkan.so) must not be
    // unloaded during CRT/atexit teardown; unloading ICDs/UMDs inside teardown handlers causes crashes.
    ~GraphicsLibrary() = default;
    GraphicsLibrary(const GraphicsLibrary&) = delete;
    GraphicsLibrary& operator=(const GraphicsLibrary&) = delete;

    explicit operator bool() const noexcept { return module_ != nullptr; }

    template <typename Function>
    Function resolve(const char* name) const {
#ifdef _WIN32
        const auto address = module_ ? GetProcAddress(module_, name) : nullptr;
#else
        const auto address = module_ ? dlsym(module_, name) : nullptr;
#endif
        if (!address) throw std::runtime_error(std::string("cgui: unavailable ") + name);
        return reinterpret_cast<Function>(address);
    }

private:
#ifdef _WIN32
    HMODULE module_;
#else
    void* module_;
#endif
};

#ifdef _WIN32
namespace directx {

inline void require_success(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        char message[128]{};
        std::snprintf(message, sizeof(message), "cgui: %s failed (0x%08lX)", operation, static_cast<unsigned long>(result));
        throw std::runtime_error(message);
    }
}

}
#endif

}
