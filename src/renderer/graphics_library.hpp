#pragma once

#include <windows.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace cgui {

class GraphicsLibrary {
public:
    explicit GraphicsLibrary(const wchar_t* name) : module_(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
    // Process-lifetime GPU runtime DLLs (d3d11/d3d12/dxgi/vulkan-1) must not be FreeLibrary'd
    // during CRT atexit teardown; unloading ICDs/UMDs inside _execute_onexit_table causes crashes.
    ~GraphicsLibrary() = default;
    GraphicsLibrary(const GraphicsLibrary&) = delete;
    GraphicsLibrary& operator=(const GraphicsLibrary&) = delete;

    template <typename Function>
    Function resolve(const char* name) const {
        const auto address = module_ ? GetProcAddress(module_, name) : nullptr;
        if (!address) throw std::runtime_error(std::string("cgui: unavailable ") + name);
        return reinterpret_cast<Function>(address);
    }

private:
    HMODULE module_;
};

namespace directx {

inline void require_success(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        char message[128]{};
        std::snprintf(message, sizeof(message), "cgui: %s failed (0x%08lX)", operation, static_cast<unsigned long>(result));
        throw std::runtime_error(message);
    }
}

}

}
