set_project("cgui")
set_version("0.1.0")
set_xmakever("3.0.0")

add_rules("mode.debug", "mode.releasedbg", "mode.release")

includes("../cstd/xmake/cstd_target.lua")
cstd_setup_cxx23_modules()

if is_plat("windows") then
    add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_cxxflags("/W4", "/permissive-", "/Zc:__cplusplus", {tools = {"cl"}})
    set_policy("build.c++.modules.reuse", true)
    set_policy("build.c++.modules.reuse.nocheck", true)
    set_policy("build.c++.modules.non_cascading_changes", true)
else
    add_cxxflags("-Wall", "-Wextra")
end

includes("xmake/cgui_target.lua")

if is_plat("windows") then
    target("01_hello_quads")
        set_kind("binary")
        set_default(false)
        set_policy("build.c++.modules", true)
        add_deps("cgui")
        add_files("examples/01_hello_quads/main.cpp")

    target("02_flexbox_layout")
        set_kind("binary")
        set_default(false)
        set_policy("build.c++.modules", true)
        add_deps("cgui")
        add_files("examples/02_flexbox_layout/main.cpp")

    target("03_text_and_icons")
        set_kind("binary")
        set_default(false)
        set_policy("build.c++.modules", true)
        add_deps("cgui")
        add_files("examples/03_text_and_icons/main.cpp")

    target("04_interactive_and_virtual_list")
        set_kind("binary")
        set_default(false)
        set_policy("build.c++.modules", true)
        add_deps("cgui")
        add_files("examples/04_interactive_and_virtual_list/main.cpp")
elseif is_plat("android") then
    target("cgui_android_smoke")
        set_kind("shared")
        set_policy("build.c++.modules", true)
        set_policy("build.c++.modules.std", false)
        add_deps("cgui")
        add_files("examples/android_smoke/smoke.cpp")

    target("cgui_android_smoke_bin")
        set_kind("binary")
        set_policy("build.c++.modules", true)
        set_policy("build.c++.modules.std", false)
        add_deps("cgui")
        add_files("examples/android_smoke/smoke.cpp", "examples/android_smoke/main.cpp")
end
