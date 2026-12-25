local pipelines = {
    "shadow", "quad", "path", "underline", "monochrome_sprite", "subpixel_sprite", "polychrome_sprite", "external_texture"
}

local function compile(compiler, source, stage, format, output)
    local profile = stage .. (format == "dxbc" and "_5_0" or "_6_0")
    local args = {"-nologo", "-O3", "-T", profile, "-E", stage .. "_main", "-Fo", output}
    if format == "spirv" then
        table.join2(args, {"-spirv", "-fspv-target-env=vulkan1.1", "-fvk-s-shift", "2", "0"})
        if stage == "vs" then table.insert(args, "-fvk-invert-y") end
    else
        table.join2(args, {"-Qstrip_debug", "-Qstrip_reflect"})
    end
    table.insert(args, source)
    os.vrunv(compiler, args)
end

local function embed(lines, name, file)
    local data = io.readfile(file, {encoding = "binary"})
    table.insert(lines, "inline constexpr std::uint32_t " .. name .. "[] = {")
    for first = 1, #data, 32 do
        local row = {}
        for offset = first, math.min(first + 31, #data), 4 do
            local low, mid_low, mid_high, high = data:byte(offset, offset + 3)
            table.insert(row, string.format("0x%02x%02x%02x%02x,", high, mid_high, mid_low, low))
        end
        table.insert(lines, table.concat(row))
    end
    table.insert(lines, "};")
end

function main(project_dir, target)
    import("core.project.depend")
    import("core.project.project")
    local vcvars = target:toolchain("msvc"):config("vcvars")
    local fxc = path.join(vcvars.WindowsSdkDir, "bin", vcvars.WindowsSDKVersion, "x64", "fxc.exe")
    local dxc = path.join(project.required_package("directxshadercompiler"):installdir(), "bin", "dxc.exe")
    local outdir = path.join(target:autogendir(), "shaders")
    local script = path.join(project_dir, "xmake", "embed_shaders.lua")
    local shared = path.join(project_dir, "shaders", "globals.hlsli")
    os.mkdir(outdir)
    for _, format in ipairs({"dxbc", "dxil", "spirv"}) do
        local compiler = format == "dxbc" and fxc or dxc
        local binaries = {}
        for _, name in ipairs(pipelines) do
            local source = path.join(project_dir, "shaders", name .. ".hlsl")
            for _, stage in ipairs({"vs", "ps"}) do
                local binary = path.join(outdir, name .. "_" .. stage .. "." .. format)
                depend.on_changed(function ()
                    compile(compiler, source, stage, format, binary)
                end, {dependfile = binary .. ".d", files = {source, shared, script, compiler}, changed = not os.isfile(binary)})
                table.insert(binaries, binary)
            end
        end
        local header = path.join(outdir, "gui_" .. format .. ".hpp")
        depend.on_changed(function ()
            local lines = {"#pragma once", "#include <cstdint>", "#include <span>", "namespace cgui::" .. format .. " {",
                           "struct Pair { std::span<const std::uint32_t> vertex, pixel; };"}
            for _, file in ipairs(binaries) do
                embed(lines, path.basename(file), file)
            end
            table.insert(lines, "inline constexpr Pair pipelines[] = {")
            for _, name in ipairs(pipelines) do
                table.insert(lines, "    {" .. name .. "_vs, " .. name .. "_ps},")
            end
            table.insert(lines, "};\n}")
            io.writefile(header, table.concat(lines, "\n") .. "\n")
        end, {dependfile = header .. ".d", files = binaries, changed = not os.isfile(header)})
    end
end
