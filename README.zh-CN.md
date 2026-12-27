# cgui

[![CI](https://github.com/tzhaos/cgui/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cgui/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#环境要求)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

[English](README.md) | **简体中文**

受 GPUI 启发的模块化 **C++23 GPU 加速跨平台 UI 渲染与布局引擎**，采用 C++23 命名模块（`export module cgui;`）、Yoga Flexbox 布局、DirectWrite / Android 外部文本栅格化，并内置 5 种可切换渲染后端（`D3D11`、`D3D12`、`Vulkan`、`OpenGL`、`CPU`）。

---

## C++23 技术栈总览

| 层级 | 仓库 | 模块 / 目标 | 职责 |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | 跨平台 C++23 `import std;` 模块构建配置 |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | 无界面跨平台基础库（文件、加密、HTTP、ZIP、更新、托盘、安装器） |
| **L2** | **[cgui](https://github.com/tzhaos/cgui)** | `cgui` | GPU 加速 C++23 UI 渲染与 Yoga Flexbox 布局引擎 |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | 跨平台 UI 组件库、主题系统、虚拟列表与图表 |
| **L4** | [cproxy](https://github.com/tzhaos/cproxy) | `cproxy` | 纯 C++23 代理、分流、GeoIP/GeoSite、FakeIP DNS 与 lwIP TUN 内核 |
| **L5** | [cclash](https://github.com/tzhaos/cclash) | `cclash.*` | Windows 与 Android 原生代理客户端 |

---

## 核心能力

- **纯 C++23 命名模块架构**：以 `export module cgui;` 对外暴露清晰分区（`:geometry`、`:color`、`:arena`、`:app`、`:style`、`:layout`、`:scene`、`:div`、`:canvas_element`、`:list_element`、`:overlay`、`:renderer`、`:window`），全部内部细节严格收口于非导出 `cgui::detail`。
- **5 种可插拔渲染后端**：运行时可在 `D3D11`、`D3D12`、`Vulkan`、`OpenGL` 与支持离屏渲染的 `CPU` 软件光栅器之间切换（通过 `WindowOptions::renderer` 或 `CGUI_RENDERER` 指定），完整支持 Android 15 16 KB 设备的 Vulkan + `ANativeWindow` 渲染。
- **声明式链式布局与帧内线性分配**：提供 Tailwind 风格链式构建语法（`div().flex().flex_row().items_center().gap_2().p_3().rounded_md().bg(...)`），底层由 Yoga Flexbox 与 `FrameArena` 支撑。
- **大数据虚拟列表与外部宿主扩展**：内置 `uniform_list` / `virtual_list`（轻松承载 10 万+ 行）、顶层浮层 `deferred(anchored()...)`、SVG 栅格化钩子（`cgui::set_svg_rasterizer`）、外部文本栅格化钩子（`cgui::set_external_text_rasterizer`）及零拷贝 `external_texture` 合成。

---

## 目录结构

```text
cgui/
├── examples/
│   ├── 01_hello_quads/                  # 基础图元与圆角/渐变矩形绘制
│   ├── 02_flexbox_layout/               # 声明式 Flexbox 布局与无边框窗口
│   ├── 03_text_and_icons/               # DirectWrite 文本排版与矢量 SVG 图标
│   └── 04_interactive_and_virtual_list/ # 命中测试、动画与虚拟列表
├── shaders/                             # 共享 HLSL / GLSL SDF 矩形与精灵着色器
├── src/
│   ├── cgui.ixx                         # C++23 主模块（`export module cgui;`）
│   ├── core/                            # 几何、Hsla/Rgba 色彩与 FrameArena
│   ├── element/                         # Div、Text、Svg、Canvas、Scroll、List、Overlay、Window
│   ├── entity/                          # App 上下文与代际 SlotMap 实体池
│   ├── executor/                        # 前后台任务调度器
│   ├── input/                           # 命中空间树与焦点管理
│   ├── layout/                          # Yoga Flexbox 布局适配
│   ├── platform/                        # platform_win32.cpp 与 platform_android.cpp
│   ├── renderer/                        # D3D11、D3D12、Vulkan、OpenGL 与 CPU 渲染器
│   ├── scene/                           # 批处理绘制原语与字形/贴图图集
│   ├── style/                           # Style 与 StyleRefinement 构建器
│   └── text/                            # DirectWrite（Win32）与外部（Android）文本排版
├── xmake/
│   ├── cgui_target.lua                  # 下游 Xmake 项目复用脚本
│   └── embed_shaders.lua                # 构建期着色器字节码嵌入脚本
└── xmake.lua
```

---

## 环境要求

- **同级依赖**：`../cstd`
- **Windows**：Windows 10 / 11 (x64)，Visual Studio 2022+（MSVC C++23 模块）
- **Android**：Android NDK `30.0.16248370`（API 26+，`c++_static`，`arm64-v8a` / `x86_64`）
- **构建工具**：[Xmake](https://xmake.io) 3.0.0+（自动拉取 `yoga`、`volk` 与 `directxshadercompiler`）

---

## 编译与测试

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

## 下游集成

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

## 开源协议

基于 [MIT License](LICENSE) 发布。
