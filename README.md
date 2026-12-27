# cgui

[![CI](https://github.com/tzhaos/cgui/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cgui/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**cgui** is a modular C++23 immediate/retained hybrid desktop GUI framework inspired by GPUI, built with C++23 Named Modules (`export module cgui;`), Flexbox layout (Yoga), DirectWrite + Direct2D vector/text shaping, and five interchangeable rendering backends (`D3D11`, `D3D12`, `Vulkan`, `OpenGL`, and a SIMD-friendly `CPU` software rasterizer).

---

## Key Features

- **Pure C++23 Named Modules**: Exported as `export module cgui;` with 27 fine-grained module partitions (`:geometry`, `:color`, `:arena`, `:app`, `:style`, `:layout`, `:scene`, `:div`, `:list_element`, `:overlay`, `:renderer`, `:window`, etc.), isolating OS and graphics headers inside global module fragments.
- **5 Pluggable Renderers**: Runtime-selectable `D3D11`, `D3D12`, `Vulkan`, `OpenGL`, and headless-capable `CPU` rasterizer (controllable via `WindowOptions::renderer` or `CGUI_RENDERER=d3d11|d3d12|vulkan|opengl|cpu`).
- **Declarative Fluent Styling**: Tailwind-style chainable builders (`div().flex().flex_row().items_center().gap_2().p_3().rounded_md().bg(...)`) backed by Yoga Flexbox layout and per-frame bump-arena allocation (`FrameArena`).
- **High-Throughput Virtualization & Zero-Copy Textures**: `uniform_list` / `virtual_list` for 100k+ row views, `deferred(anchored()...)` top-layer popovers that escape `overflow_hidden` containers, smooth keyframe animations, SVG path rendering, and zero-copy GPU `external_texture` composition.

---

## Repository Structure

```text
cgui/
├── examples/
│   ├── 01_hello_quads/                  # Low-level Scene & rounded/gradient quad primitives
│   ├── 02_flexbox_layout/               # Declarative div() Flexbox layout & borderless window
│   ├── 03_text_and_icons/               # DirectWrite text shaping, highlights & vector SVG icons
│   └── 04_interactive_and_virtual_list/ # Hitboxes, hover/active states, animations & UniformList
├── shaders/                             # Shared HLSL / GLSL SDF quad & sprite shaders
├── src/
│   ├── cgui.ixx                         # Primary C++23 module interface
│   ├── core/                            # Geometry, Hsla/Rgba color, per-frame bump arena
│   ├── element/                         # Div, Text, Svg, Canvas, Scroll, UniformList, Overlay, Window
│   ├── entity/                          # App context & generational SlotMap entity store
│   ├── executor/                        # Foreground/background task executor
│   ├── input/                           # Hitbox spatial tree & keyboard focus graph
│   ├── layout/                          # Yoga Flexbox integration
│   ├── platform/                        # Win32 borderless DPI-aware windowing & IME
│   ├── renderer/                        # D3D11, D3D12, Vulkan, OpenGL & CPU renderers
│   ├── scene/                           # Batched draw primitives & glyph/sprite texture atlas
│   ├── style/                           # Style & StyleRefinement builders
│   └── text/                            # DirectWrite shaping, line layout & fallback fonts
├── xmake/
│   ├── cgui_target.lua                  # Reusable target script for downstream Xmake projects
│   └── embed_shaders.lua                # Build-time shader bytecode/source embedding
└── xmake.lua
```

---

## Requirements

- **OS**: Windows 10 / 11 (x64)
- **Compiler**: Visual Studio 2022 (MSVC v143+ with C++23 Named Modules support)
- **Build System**: [Xmake](https://xmake.io) 3.0.0+ (`yoga`, `volk`, and `directxshadercompiler` are fetched automatically by Xmake)

---

## Build & Run Examples

```powershell
# Configure Release build
xmake f -p windows -a x64 -m release -y

# Build static library and all 4 example programs
xmake build -y cgui 01_hello_quads 02_flexbox_layout 03_text_and_icons 04_interactive_and_virtual_list

# Run an interactive example
xmake run 04_interactive_and_virtual_list
```

---

## Quick Start

Include `xmake/cgui_target.lua` in a downstream `xmake.lua`:

```lua
set_languages("c++23")
includes("../cgui/xmake/cgui_target.lua")

target("my_app")
    set_kind("binary")
    set_policy("build.c++.modules", true)
    add_deps("cgui")
    add_files("src/main.cpp")
```

```cpp
import cgui;
using namespace cgui;

int main() {
    App app;
    WindowOptions opts;
    opts.title = "Hello cgui";
    opts.size = size(px(960.0f), px(600.0f));

    auto win = app.open_window(opts, [](Window&) -> AnyElement {
        return into_any_element(
            div()
                .flex()
                .items_center()
                .justify_center()
                .size_full()
                .bg(hex(0x18181B))
                .child(text("Hello from cgui C++23!")
                           .size(px(20.0f))
                           .weight(FontWeight::SemiBold)
                           .color(hex(0xF4F4F5))));
    });
    app.run();
    return 0;
}
```

---

## License

Released under the [MIT License](LICENSE).
