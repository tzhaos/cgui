local cgui_root = path.directory(os.scriptdir())

if not cstd_setup_cxx23_modules then
    includes(path.join(path.directory(cgui_root), "cstd", "xmake", "cstd_target.lua"))
end

if is_plat("windows") then
    add_requires("volk 1.4.335+0", {configs = {header_only = true}})
    add_requires("directxshadercompiler 1.8.2405", {system = false})
    add_requires("yoga", {configs = {cxxflags = "/utf-8"}})
elseif is_plat("android") then
    add_requires("volk 1.4.335+0", {configs = {header_only = true}})
    add_requires("yoga")
else
    add_requires("yoga")
end

target("cgui")
    set_kind("static")
    set_policy("build.c++.modules", true)
    cstd_add_std_module_dep()
    if is_plat("windows") then
        set_policy("build.c++.modules.std", true)
    elseif is_plat("android") then
        set_policy("build.c++.modules.std", false)
        add_cxflags("-fPIC")
    end
    add_files(path.join(cgui_root, "src/**.ixx"), {public = true})
    add_packages("yoga")
    add_files(path.join(cgui_root, "src/element/app_window.cpp"))
    add_files(path.join(cgui_root, "src/renderer/gpu_frame.cpp"))
    add_files(path.join(cgui_root, "src/layout/yoga_layout.cpp"))
    add_files(path.join(cgui_root, "src/renderer/cpu_renderer.cpp"))
    if is_plat("windows") then
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_packages("volk")
        on_load(function (target)
            target:add("includedirs", path.join(target:autogendir(), "shaders"))
        end)
        before_prepare(function (target)
            import("embed_shaders", {rootdir = path.join(cgui_root, "xmake")})(cgui_root, target)
        end)
        add_files(path.join(cgui_root, "src/element/svg_d2d.cpp"))
        add_files(path.join(cgui_root, "src/platform/platform_win32.cpp"))
        add_files(path.join(cgui_root, "src/text/text_win32.cpp"))
        add_files(path.join(cgui_root, "src/renderer/d3d11_renderer.cpp"))
        add_files(path.join(cgui_root, "src/renderer/d3d12_renderer.cpp"))
        add_files(path.join(cgui_root, "src/renderer/vulkan_renderer.cpp"))
        add_files(path.join(cgui_root, "src/renderer/opengl_renderer.cpp"))
        add_files(path.join(cgui_root, "src/renderer/renderer.cpp"))
        add_syslinks(
            "user32", "gdi32", "dwmapi", "advapi32", "imm32", "ole32", "shell32",
            "dwrite", "d2d1", "windowscodecs", "shlwapi", "opengl32",
            {public = true}
        )
    elseif is_plat("android") then
        add_packages("volk")
        on_load(function (target)
            target:add("includedirs", path.join(target:autogendir(), "shaders"))
        end)
        before_prepare(function (target)
            import("embed_shaders", {rootdir = path.join(cgui_root, "xmake")})(cgui_root, target)
        end)
        add_files(path.join(cgui_root, "src/element/svg_android.cpp"))
        add_files(path.join(cgui_root, "src/platform/platform_android.cpp"))
        add_cxxflags("-Wall", "-Wextra")
        add_files(path.join(cgui_root, "src/text/text_android.cpp"))
        add_files(path.join(cgui_root, "src/renderer/vulkan_renderer.cpp"))
        add_files(path.join(cgui_root, "src/renderer/renderer.cpp"))
        add_syslinks("android", "log", {public = true})
    end
