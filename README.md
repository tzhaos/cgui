# cgui

[![CI](https://github.com/tzhaos/cgui/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cgui/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#requirements)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**English** | [简体中文](README.zh-CN.md)

Modular **C++23 GPU-accelerated cross-platform UI rendering and layout framework** inspired by GPUI, built with C++23 Named Modules (`export module cgui;`), Yoga Flexbox layout, DirectWrite/Android external text shaping, and five interchangeable rendering backends (`D3D11`, `D3D12`, `Vulkan`, `OpenGL`, and `CPU`).

---

## C++23 Stack Overview

| Layer | Repository | Module / Target | Role |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | Cross-platform C++23 `import std;` toolchain glue |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | Headless OS, crypto, HTTP, ZIP, updater, tray & installer foundation |
| **L2** | **[cgui](https://github.com/tzhaos/cgui)** | `cgui` | GPU-accelerated C++23 UI rendering & Yoga Flexbox engine |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | Cross-platform UI widgets, themes, virtualized tables & charts |
| **L4** | [cproxy](https://github.com/tzhaos/cproxy) | `cproxy` | Pure C++23 proxy, routing, GeoIP/GeoSite, FakeIP DNS & lwIP TUN kernel |
| **L5** | [cclash](https://github.com/tzhaos/cclash) | `cclash.*` | Native Windows & Android proxy client |

---

## Key Capabilities

- **Pure C++23 Named Modules**: Exported as `export module cgui;` with clean internal module partitions (`:geometry`, `:color`, `:arena`, `:app`, `:style`, `:layout`, `:scene`, `:div`, `:canvas_element`, `:list_element`, `:overlay`, `:renderer`, `:window`) and strictly un-exported `cgui::detail` internals.
- **5 Pluggable Renderers**: Runtime-selectable `D3D11`, `D3D12`, `Vulkan`, `OpenGL`, and headless-capable `CPU` software rasterizer (`WindowOptions::renderer` or `CGUI_RENDERER=d3d11|d3d12|vulkan|opengl|cpu`), including Vulkan swapchain + `ANativeWindow` support on Android 15 16 KB devices.
- **Fluent Declarative Styling & Per-Frame Arena**: Chainable Flexbox builders (`div().flex().flex_row().items_center().gap_2().p_3().rounded_md().bg(...)`) backed by Yoga layout and zero-fragmentation `FrameArena` bump allocation.
- **Virtualization, Overlays & External Embedders**: `uniform_list` / `virtual_list` for 100k+ rows, `deferred(anchored()...)` popovers, SVG rasterizer hook (`cgui::set_svg_rasterizer`), external text rasterizer hook (`cgui::set_external_text_rasterizer`), and zero-copy `external_texture` composition.

---

## Repository Layout

```text
cgui/
├── examples/
│   ├── 01_hello_quads/                  # Scene primitives & rounded/gradient quads
│   ├── 02_flexbox_layout/               # Declarative Flexbox layout & borderless window
│   ├── 03_text_and_icons/               # DirectWrite text shaping & vector SVG icons
│   └── 04_interactive_and_virtual_list/ # Hitboxes, animations & UniformList
├── shaders/                             # Shared HLSL / GLSL SDF quad & sprite shaders
├── src/
│   ├── cgui.ixx                         # Primary C++23 module (`export module cgui;`)
│   ├── core/                            # Geometry, Hsla/Rgba color & FrameArena
│   ├── element/                         # Div, Text, Svg, Canvas, Scroll, List, Overlay, Window
│   ├── entity/                          # App context & generational SlotMap store
│   ├── executor/                        # Foreground/background task executor
│   ├── input/                           # Hitbox spatial tree & keyboard focus graph
│   ├── layout/                          # Yoga Flexbox integration
│   ├── platform/                        # platform_win32.cpp & platform_android.cpp
│   ├── renderer/                        # D3D11, D3D12, Vulkan, OpenGL & CPU renderers
│   ├── scene/                           # Batched draw primitives & glyph/sprite texture atlas
│   ├── style/                           # Style & StyleRefinement builders
│   └── text/                            # DirectWrite (Win32) & external (Android) shaping
├── xmake/
│   ├── cgui_target.lua                  # Reusable downstream Xmake integration script
│   └── embed_shaders.lua                # Build-time shader bytecode/source embedding
└── xmake.lua
```

---

## Requirements

- **Sibling Dependency**: `../cstd`
- **Windows**: Windows 10 / 11 (x64), Visual Studio 2022+ (MSVC C++23 Modules)
- **Android**: Android NDK `30.0.16248370` (API 26+, `c++_static`, `arm64-v8a` / `x86_64`)
- **Build System**: [Xmake](https://xmake.io) 3.0.0+ (`yoga`, `volk`, and `directxshadercompiler` are resolved automatically)

---

## Build & Test

### Windows x64

```powershell
$env:XMAKE_CONFIGDIR = ".xmake-win64"
xmake f -p windows -a x64 -m release -y
xmake build cgui
xmake build 01_hello_quads
xmake build 02_flexbox_layout
xmake build 03_text_and_icons
xmake build 04_interactive_and_virtual_list
xmake run 04_interactive_and_virtual_list
```

### Android `arm64-v8a`

```powershell
$env:XMAKE_CONFIGDIR = ".xmake-android-arm64-v8a"
xmake f -p android -a arm64-v8a -m release --ndk="F:\Android\Sdk\ndk\30.0.16248370" --ndk_sdkver=26 --runtimes=c++_static --ndk_cxxstl=c++_static -y
xmake build cgui
xmake build cgui_android_smoke
xmake build cgui_android_smoke_bin
```

---

## Downstream Integration

```lua
includes("../cstd/xmake/cstd_target.lua")
cstd_setup_cxx23_modules()
includes("../cgui/xmake/cgui_target.lua")

target("my_app")
    set_kind("binary")
    add_deps("cgui")
    add_files("src/main.cpp")
```

```cpp
import std;
import cgui;
using namespace cgui;

int main() {
    App app;
    WindowOptions options;
    options.title = "Hello cgui";
    options.size = size(px(960.0f), px(600.0f));
    options.renderer = RendererBackend::Auto;

    app.open_window(options, [](Window&) -> AnyElement {
        return into_any_element(
            div().flex().items_center().justify_center().size_full().bg(hex(0x18181B))
                .child(text("Hello from cgui!").size(px(20.0f)).color(hex(0xF4F4F5))));
    });
    app.run();
    return 0;
}
```

---

## License

Released under the [MIT License](LICENSE).
