module;

#include <windows.h>
#include <GL/gl.h>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#ifdef small
#undef small
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

module cgui;
import :gpu_frame;

namespace cgui {
namespace {

using GLchar = char;
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;

// OpenGL 4.3 / WGL extension constants (prefixed to avoid collisions with Windows <GL/gl.h> macros).
constexpr GLenum kGlBgra = 0x80E1u;
constexpr GLenum kGlRed = 0x1903u;
constexpr GLenum kGlR8 = 0x8229u;
constexpr GLenum kGlRgba8 = 0x8058u;
constexpr GLenum kGlClampToEdge = 0x812Fu;
constexpr GLenum kGlTexture1 = 0x84C1u;
constexpr GLenum kGlUniformBuffer = 0x8A11u;
constexpr GLenum kGlShaderStorageBuffer = 0x90D2u;
constexpr GLenum kGlUniformBufferOffsetAlignment = 0x8A34u;
constexpr GLenum kGlDynamicDraw = 0x88E8u;
constexpr GLenum kGlStreamDraw = 0x88E0u;
constexpr GLenum kGlVertexShader = 0x8B31u;
constexpr GLenum kGlFragmentShader = 0x8B30u;
constexpr GLenum kGlCompileStatus = 0x8B81u;
constexpr GLenum kGlLinkStatus = 0x8B82u;
constexpr GLenum kGlInfoLogLength = 0x8B84u;
constexpr GLenum kGlFramebuffer = 0x8D40u;
constexpr GLenum kGlReadFramebuffer = 0x8CA8u;
constexpr GLenum kGlColorAttachment0 = 0x8CE0u;
constexpr GLenum kGlFramebufferComplete = 0x8CD5u;
constexpr GLenum kGlFuncAdd = 0x8006u;
constexpr GLenum kGlOneMinusSrc1Color = 0x88FAu;
constexpr GLenum kGlOneMinusSrc1Alpha = 0x88FBu;
constexpr GLenum kGlUnpackRowLength = 0x0CF2u;

constexpr int kWglDrawToWindowArb = 0x2001;
constexpr int kWglAccelerationArb = 0x2003;
constexpr int kWglSupportOpenglArb = 0x2010;
constexpr int kWglDoubleBufferArb = 0x2011;
constexpr int kWglPixelTypeArb = 0x2013;
constexpr int kWglColorBitsArb = 0x2014;
constexpr int kWglAlphaBitsArb = 0x201B;
constexpr int kWglFullAccelerationArb = 0x2027;
constexpr int kWglTypeRgbaArb = 0x202B;
constexpr int kWglContextMajorVersionArb = 0x2091;
constexpr int kWglContextMinorVersionArb = 0x2092;
constexpr int kWglContextProfileMaskArb = 0x9126;
constexpr int kWglContextCoreProfileBitArb = 0x00000001;

using PFNWGLCHOOSEPIXELFORMATARBPROC = BOOL(WINAPI*)(HDC, const int*, const FLOAT*, UINT, int*, UINT*);
using PFNWGLCREATECONTEXTATTRIBSARBPROC = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
using PFNWGLSWAPINTERVALEXTPROC = BOOL(WINAPI*)(int);

using PFNGLACTIVETEXTUREPROC = void(APIENTRY*)(GLenum);
using PFNGLBLENDEQUATIONSEPARATEPROC = void(APIENTRY*)(GLenum, GLenum);
using PFNGLBLENDFUNCSEPARATEPROC = void(APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
using PFNGLGENVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETEVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
using PFNGLBINDVERTEXARRAYPROC = void(APIENTRY*)(GLuint);
using PFNGLGENBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETEBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
using PFNGLBINDBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
using PFNGLBUFFERDATAPROC = void(APIENTRY*)(GLenum, GLsizeiptr, const void*, GLenum);
using PFNGLBUFFERSUBDATAPROC = void(APIENTRY*)(GLenum, GLintptr, GLsizeiptr, const void*);
using PFNGLBINDBUFFERBASEPROC = void(APIENTRY*)(GLenum, GLuint, GLuint);
using PFNGLBINDBUFFERRANGEPROC = void(APIENTRY*)(GLenum, GLuint, GLuint, GLintptr, GLsizeiptr);
using PFNGLCREATESHADERPROC = GLuint(APIENTRY*)(GLenum);
using PFNGLDELETESHADERPROC = void(APIENTRY*)(GLuint);
using PFNGLSHADERSOURCEPROC = void(APIENTRY*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFNGLCOMPILESHADERPROC = void(APIENTRY*)(GLuint);
using PFNGLGETSHADERIVPROC = void(APIENTRY*)(GLuint, GLenum, GLint*);
using PFNGLGETSHADERINFOLOGPROC = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLCREATEPROGRAMPROC = GLuint(APIENTRY*)();
using PFNGLDELETEPROGRAMPROC = void(APIENTRY*)(GLuint);
using PFNGLATTACHSHADERPROC = void(APIENTRY*)(GLuint, GLuint);
using PFNGLLINKPROGRAMPROC = void(APIENTRY*)(GLuint);
using PFNGLGETPROGRAMIVPROC = void(APIENTRY*)(GLuint, GLenum, GLint*);
using PFNGLGETPROGRAMINFOLOGPROC = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLUSEPROGRAMPROC = void(APIENTRY*)(GLuint);
using PFNGLGENFRAMEBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETEFRAMEBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
using PFNGLBINDFRAMEBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
using PFNGLFRAMEBUFFERTEXTURE2DPROC = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFNGLCHECKFRAMEBUFFERSTATUSPROC = GLenum(APIENTRY*)(GLenum);
using PFNGLGENSAMPLERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETESAMPLERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
using PFNGLSAMPLERPARAMETERIPROC = void(APIENTRY*)(GLuint, GLenum, GLint);
using PFNGLBINDSAMPLERPROC = void(APIENTRY*)(GLuint, GLuint);
using PFNGLDRAWARRAYSINSTANCEDPROC = void(APIENTRY*)(GLenum, GLint, GLsizei, GLsizei);

struct GlFunctions {
    PFNGLACTIVETEXTUREPROC active_texture = nullptr;
    PFNGLBLENDEQUATIONSEPARATEPROC blend_equation_separate = nullptr;
    PFNGLBLENDFUNCSEPARATEPROC blend_func_separate = nullptr;
    PFNGLGENVERTEXARRAYSPROC gen_vertex_arrays = nullptr;
    PFNGLDELETEVERTEXARRAYSPROC delete_vertex_arrays = nullptr;
    PFNGLBINDVERTEXARRAYPROC bind_vertex_array = nullptr;
    PFNGLGENBUFFERSPROC gen_buffers = nullptr;
    PFNGLDELETEBUFFERSPROC delete_buffers = nullptr;
    PFNGLBINDBUFFERPROC bind_buffer = nullptr;
    PFNGLBUFFERDATAPROC buffer_data = nullptr;
    PFNGLBUFFERSUBDATAPROC buffer_sub_data = nullptr;
    PFNGLBINDBUFFERBASEPROC bind_buffer_base = nullptr;
    PFNGLBINDBUFFERRANGEPROC bind_buffer_range = nullptr;
    PFNGLCREATESHADERPROC create_shader = nullptr;
    PFNGLDELETESHADERPROC delete_shader = nullptr;
    PFNGLSHADERSOURCEPROC shader_source = nullptr;
    PFNGLCOMPILESHADERPROC compile_shader = nullptr;
    PFNGLGETSHADERIVPROC get_shader_iv = nullptr;
    PFNGLGETSHADERINFOLOGPROC get_shader_info_log = nullptr;
    PFNGLCREATEPROGRAMPROC create_program = nullptr;
    PFNGLDELETEPROGRAMPROC delete_program = nullptr;
    PFNGLATTACHSHADERPROC attach_shader = nullptr;
    PFNGLLINKPROGRAMPROC link_program = nullptr;
    PFNGLGETPROGRAMIVPROC get_program_iv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC get_program_info_log = nullptr;
    PFNGLUSEPROGRAMPROC use_program = nullptr;
    PFNGLGENFRAMEBUFFERSPROC gen_framebuffers = nullptr;
    PFNGLDELETEFRAMEBUFFERSPROC delete_framebuffers = nullptr;
    PFNGLBINDFRAMEBUFFERPROC bind_framebuffer = nullptr;
    PFNGLFRAMEBUFFERTEXTURE2DPROC framebuffer_texture_2d = nullptr;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC check_framebuffer_status = nullptr;
    PFNGLGENSAMPLERSPROC gen_samplers = nullptr;
    PFNGLDELETESAMPLERSPROC delete_samplers = nullptr;
    PFNGLSAMPLERPARAMETERIPROC sampler_parameter_i = nullptr;
    PFNGLBINDSAMPLERPROC bind_sampler = nullptr;
    PFNGLDRAWARRAYSINSTANCEDPROC draw_arrays_instanced = nullptr;

    void load() {
        HMODULE gl_mod = GetModuleHandleW(L"opengl32.dll");
        auto resolve = [gl_mod]<typename Fn>(Fn& dst, const char* name) {
            PROC addr = wglGetProcAddress(name);
            const auto val = reinterpret_cast<std::intptr_t>(addr);
            if (!addr || val == 1 || val == 2 || val == 3 || val == -1) {
                addr = gl_mod ? GetProcAddress(gl_mod, name) : nullptr;
            }
            if (!addr) {
                throw std::runtime_error(std::string("cgui OpenGL: missing function ") + name);
            }
            dst = reinterpret_cast<Fn>(addr);
        };
        resolve(active_texture, "glActiveTexture");
        resolve(blend_equation_separate, "glBlendEquationSeparate");
        resolve(blend_func_separate, "glBlendFuncSeparate");
        resolve(gen_vertex_arrays, "glGenVertexArrays");
        resolve(delete_vertex_arrays, "glDeleteVertexArrays");
        resolve(bind_vertex_array, "glBindVertexArray");
        resolve(gen_buffers, "glGenBuffers");
        resolve(delete_buffers, "glDeleteBuffers");
        resolve(bind_buffer, "glBindBuffer");
        resolve(buffer_data, "glBufferData");
        resolve(buffer_sub_data, "glBufferSubData");
        resolve(bind_buffer_base, "glBindBufferBase");
        resolve(bind_buffer_range, "glBindBufferRange");
        resolve(create_shader, "glCreateShader");
        resolve(delete_shader, "glDeleteShader");
        resolve(shader_source, "glShaderSource");
        resolve(compile_shader, "glCompileShader");
        resolve(get_shader_iv, "glGetShaderiv");
        resolve(get_shader_info_log, "glGetShaderInfoLog");
        resolve(create_program, "glCreateProgram");
        resolve(delete_program, "glDeleteProgram");
        resolve(attach_shader, "glAttachShader");
        resolve(link_program, "glLinkProgram");
        resolve(get_program_iv, "glGetProgramiv");
        resolve(get_program_info_log, "glGetProgramInfoLog");
        resolve(use_program, "glUseProgram");
        resolve(gen_framebuffers, "glGenFramebuffers");
        resolve(delete_framebuffers, "glDeleteFramebuffers");
        resolve(bind_framebuffer, "glBindFramebuffer");
        resolve(framebuffer_texture_2d, "glFramebufferTexture2D");
        resolve(check_framebuffer_status, "glCheckFramebufferStatus");
        resolve(gen_samplers, "glGenSamplers");
        resolve(delete_samplers, "glDeleteSamplers");
        resolve(sampler_parameter_i, "glSamplerParameteri");
        resolve(bind_sampler, "glBindSampler");
        resolve(draw_arrays_instanced, "glDrawArraysInstanced");
    }
};

struct WglExtensions {
    PFNWGLCHOOSEPIXELFORMATARBPROC choose_pixel_format = nullptr;
    PFNWGLCREATECONTEXTATTRIBSARBPROC create_context_attribs = nullptr;
    PFNWGLSWAPINTERVALEXTPROC swap_interval = nullptr;
};

constexpr const wchar_t* kHelperClassName = L"CGUI_OpenGL_Helper_Window";

void ensure_helper_window_class() {
    static std::once_flag once;
    std::call_once(once, [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kHelperClassName;
        RegisterClassExW(&wc);
    });
}

HWND create_hidden_window() {
    ensure_helper_window_class();
    HWND hwnd = CreateWindowExW(
        0, kHelperClassName, L"", WS_POPUP,
        0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) {
        throw std::runtime_error("cgui OpenGL: failed to create helper HWND");
    }
    return hwnd;
}

PIXELFORMATDESCRIPTOR make_basic_pfd() noexcept {
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    return pfd;
}

WglExtensions bootstrap_wgl_extensions() {
    HWND dummy = create_hidden_window();
    HDC dc = GetDC(dummy);
    HGLRC rc = nullptr;
    auto cleanup = [&] {
        if (rc) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(rc);
        }
        if (dc) ReleaseDC(dummy, dc);
        DestroyWindow(dummy);
    };
    try {
        if (!dc) throw std::runtime_error("cgui OpenGL: GetDC(dummy) failed");
        const auto pfd = make_basic_pfd();
        const int fmt = ChoosePixelFormat(dc, &pfd);
        if (!fmt || !SetPixelFormat(dc, fmt, &pfd)) {
            throw std::runtime_error("cgui OpenGL: SetPixelFormat(dummy) failed");
        }
        rc = wglCreateContext(dc);
        if (!rc || !wglMakeCurrent(dc, rc)) {
            throw std::runtime_error("cgui OpenGL: wglCreateContext(dummy) failed");
        }
        WglExtensions ext;
        ext.choose_pixel_format = reinterpret_cast<PFNWGLCHOOSEPIXELFORMATARBPROC>(wglGetProcAddress("wglChoosePixelFormatARB"));
        ext.create_context_attribs = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(wglGetProcAddress("wglCreateContextAttribsARB"));
        ext.swap_interval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT"));
        cleanup();
        return ext;
    } catch (...) {
        cleanup();
        throw;
    }
}

// ============================================================================
// GLSL 430 Core Shaders (matching shaders/*.hlsl)
// ============================================================================

constexpr const char* kCommonHeader = R"glsl(#version 430 core
layout(std140, binding = 0) uniform Globals {
    vec2 viewport_size;
    vec2 atlas_size;
    uint base_index;
} globals;

const vec2 kQuadCorners[6] = vec2[6](
    vec2(0.0, 0.0),
    vec2(1.0, 0.0),
    vec2(0.0, 1.0),
    vec2(0.0, 1.0),
    vec2(1.0, 0.0),
    vec2(1.0, 1.0)
);

float pick_corner_radius(vec2 p, vec4 radii) {
    vec2 r_pair = (p.x > 0.0) ? vec2(radii.y, radii.z) : vec2(radii.x, radii.w);
    return (p.y > 0.0) ? r_pair.y : r_pair.x;
}

float rounded_box_sdf(vec2 p, vec2 half_size, vec4 radii) {
    float r = pick_corner_radius(p, radii);
    vec2 q = abs(p) - half_size + vec2(r, r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float saturate(float x) { return clamp(x, 0.0, 1.0); }
vec3 saturate3(vec3 x) { return clamp(x, vec3(0.0), vec3(1.0)); }
)glsl";

// 0: Shadow
constexpr const char* kShadowVs = R"glsl(
struct GpuShadow {
    vec4 bounds;
    vec4 corner_radii;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer ShadowBuf { GpuShadow shadows[]; };

out vec2 v_pixel_pos;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuShadow s = shadows[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    float margin = 3.0 * max(s.params.x, 1.0);
    vec2 min_pt = s.bounds.xy - vec2(margin);
    vec2 max_pt = s.bounds.xy + s.bounds.zw + vec2(margin);
    vec2 pos = mix(min_pt, max_pt, unit);
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kShadowFs = R"glsl(
struct GpuShadow {
    vec4 bounds;
    vec4 corner_radii;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer ShadowBuf { GpuShadow shadows[]; };

in vec2 v_pixel_pos;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

vec2 erf_approx(vec2 x) {
    vec2 s = sign(x);
    vec2 a = abs(x);
    vec2 x2 = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    vec2 x4 = x2 * x2;
    return s - s / (x4 * x4);
}

float blur_along_x(float x, float y, float sigma, float corner, vec2 half_size) {
    float delta = min(half_size.y - corner - abs(y), 0.0);
    float curved = half_size.x - corner + sqrt(max(0.0, corner * corner - delta * delta));
    vec2 integral = 0.5 + 0.5 * erf_approx((x + vec2(-curved, curved)) * (sqrt(0.5) / sigma));
    return integral.y - integral.x;
}

void main() {
    GpuShadow s = shadows[v_instance_id];
    vec2 mask_half = s.mask_bounds.zw * 0.5;
    vec2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(v_pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) discard;

    vec2 half_size = s.bounds.zw * 0.5;
    vec2 center = s.bounds.xy + half_size;
    vec2 p = v_pixel_pos - center;

    float sigma = max(s.params.x * 0.5, 0.5);
    float corner = min(pick_corner_radius(p, s.corner_radii), min(half_size.x, half_size.y));

    float low = p.y - half_size.y;
    float high = p.y + half_size.y;
    float start = clamp(-3.0 * sigma, low, high);
    float end = clamp(3.0 * sigma, low, high);

    float step_y = (end - start) / 4.0;
    float y = start + step_y * 0.5;
    float alpha = 0.0;
    const float inv_sqrt_2pi = 0.39894228;
    for (int i = 0; i < 4; ++i) {
        float weight = exp(-0.5 * (y / sigma) * (y / sigma)) * (inv_sqrt_2pi / sigma);
        alpha += blur_along_x(p.x, p.y - y, sigma, corner, half_size) * weight * step_y;
        y += step_y;
    }

    vec4 color = s.color;
    color.a *= saturate(alpha) * mask_alpha;
    if (color.a <= 1e-4) discard;
    out_color = color;
}
)glsl";

// 1: Quad
constexpr const char* kQuadVs = R"glsl(
struct GpuQuad {
    vec4 bounds;
    vec4 corner_radii;
    vec4 background;
    vec4 background_end;
    vec4 border_color;
    vec4 border_widths;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 extra;
};
layout(std430, binding = 0) readonly buffer QuadBuf { GpuQuad quads[]; };

out vec2 v_pixel_pos;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuQuad q = quads[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 min_pt = q.bounds.xy - vec2(1.0);
    vec2 max_pt = q.bounds.xy + q.bounds.zw + vec2(1.0);
    vec2 pos = mix(min_pt, max_pt, unit);
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kQuadFs = R"glsl(
struct GpuQuad {
    vec4 bounds;
    vec4 corner_radii;
    vec4 background;
    vec4 background_end;
    vec4 border_color;
    vec4 border_widths;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 extra;
};
layout(std430, binding = 0) readonly buffer QuadBuf { GpuQuad quads[]; };

in vec2 v_pixel_pos;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

void main() {
    GpuQuad q = quads[v_instance_id];
    vec2 mask_half = q.mask_bounds.zw * 0.5;
    vec2 mask_center = q.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(v_pixel_pos - mask_center, mask_half, q.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) discard;

    vec2 half_size = q.bounds.zw * 0.5;
    vec2 center = q.bounds.xy + half_size;
    vec2 local = v_pixel_pos - center;
    float outer_dist = rounded_box_sdf(local, half_size, q.corner_radii);
    float outer_alpha = saturate(0.5 - outer_dist) * mask_alpha;
    if (outer_alpha <= 0.0) discard;

    vec4 fill_color = q.background;
    if (q.extra.x > 0.5) {
        vec2 dir = vec2(q.extra.y, q.extra.z);
        vec2 norm_pos = (v_pixel_pos - q.bounds.xy) / max(q.bounds.zw, vec2(1.0)) - 0.5;
        float t = saturate(dot(norm_pos, dir) + 0.5);
        fill_color = mix(q.background, q.background_end, t);
    }

    vec4 color = fill_color;
    vec4 bw = q.border_widths;
    if (bw.x > 0.0 || bw.y > 0.0 || bw.z > 0.0 || bw.w > 0.0) {
        vec2 inner_min = q.bounds.xy + vec2(bw.w, bw.x);
        vec2 inner_max = q.bounds.xy + q.bounds.zw - vec2(bw.y, bw.z);
        vec2 inner_size = max(inner_max - inner_min, vec2(0.0));
        vec2 inner_half = inner_size * 0.5;
        vec2 inner_center = inner_min + inner_half;
        vec4 inner_radii = max(
            q.corner_radii - vec4(max(bw.w, bw.x), max(bw.y, bw.x), max(bw.y, bw.z), max(bw.w, bw.z)),
            vec4(0.0)
        );
        float inner_dist = rounded_box_sdf(v_pixel_pos - inner_center, inner_half, inner_radii);
        float border_factor = saturate(inner_dist + 0.5);

        vec3 fill_pm = fill_color.rgb * fill_color.a;
        vec3 border_pm = q.border_color.rgb * q.border_color.a;
        float inv_ba = 1.0 - q.border_color.a;
        vec3 over_rgb = border_pm + fill_pm * inv_ba;
        float over_a = q.border_color.a + fill_color.a * inv_ba;
        vec3 blended_rgb = mix(fill_pm, over_rgb, border_factor);
        float blended_a = mix(fill_color.a, over_a, border_factor);
        color = vec4(blended_a > 1e-5 ? blended_rgb / blended_a : vec3(0.0), blended_a);
    }

    color.a *= outer_alpha;
    if (color.a <= 1e-4) discard;
    out_color = color;
}
)glsl";

// 2: Path
constexpr const char* kPathVs = R"glsl(
struct GpuPathVertex {
    vec2 position;
    vec2 _pad;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
};
layout(std430, binding = 0) readonly buffer PathBuf { GpuPathVertex vertices[]; };

out vec2 v_pixel_pos;
out vec4 v_color;
flat out vec4 v_mask_bounds;
flat out vec4 v_mask_radii;

void main() {
    uint vertex_id = uint(gl_VertexID) + globals.base_index;
    GpuPathVertex v = vertices[vertex_id];
    vec2 ndc = vec2(
        (v.position.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (v.position.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = v.position;
    v_color = v.color;
    v_mask_bounds = v.mask_bounds;
    v_mask_radii = v.mask_radii;
}
)glsl";

constexpr const char* kPathFs = R"glsl(
in vec2 v_pixel_pos;
in vec4 v_color;
flat in vec4 v_mask_bounds;
flat in vec4 v_mask_radii;
layout(location = 0) out vec4 out_color;

void main() {
    vec2 mask_half = v_mask_bounds.zw * 0.5;
    vec2 mask_center = v_mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - mask_center, mask_half, v_mask_radii));
    if (mask_alpha <= 0.0) discard;

    vec4 col = v_color;
    col.a *= mask_alpha;
    if (col.a <= 1e-4) discard;
    out_color = col;
}
)glsl";

// 3: Underline
constexpr const char* kUnderlineVs = R"glsl(
struct GpuUnderline {
    vec4 bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer UnderlineBuf { GpuUnderline underlines[]; };

out vec2 v_pixel_pos;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuUnderline u = underlines[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 pos = u.bounds.xy + u.bounds.zw * unit;
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kUnderlineFs = R"glsl(
struct GpuUnderline {
    vec4 bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer UnderlineBuf { GpuUnderline underlines[]; };

in vec2 v_pixel_pos;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

void main() {
    GpuUnderline u = underlines[v_instance_id];
    vec2 mask_half = u.mask_bounds.zw * 0.5;
    vec2 mask_center = u.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - mask_center, mask_half, u.mask_radii));
    if (mask_alpha <= 0.0) discard;

    float thickness = max(u.params.x, 1.0);
    float alpha = 1.0;
    if (u.params.y > 0.5) {
        vec2 local = v_pixel_pos - u.bounds.xy;
        float half_h = max(u.bounds.w * 0.5, 1.5);
        float amp = max(half_h - thickness * 0.5, 0.5);
        float freq = 6.2831853 / max(half_h * 3.0, 4.0);
        float wave_y = half_h + sin(local.x * freq) * amp;
        float dist = abs(local.y - wave_y) - thickness * 0.5;
        alpha = saturate(0.5 - dist);
    }

    vec4 color = u.color;
    color.a *= alpha * mask_alpha;
    if (color.a <= 1e-4) discard;
    out_color = color;
}
)glsl";

// 4: MonochromeSprite
constexpr const char* kMonoSpriteVs = R"glsl(
struct GpuMonoSprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
};
layout(std430, binding = 0) readonly buffer MonoBuf { GpuMonoSprite sprites[]; };

out vec2 v_pixel_pos;
out vec2 v_uv;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuMonoSprite s = sprites[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 pos = s.bounds.xy + s.bounds.zw * unit;
    vec2 texel = s.tile_bounds.xy + s.tile_bounds.zw * unit;
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_uv = texel / max(globals.atlas_size, vec2(1.0));
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kMonoSpriteFs = R"glsl(
struct GpuMonoSprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
};
layout(std430, binding = 0) readonly buffer MonoBuf { GpuMonoSprite sprites[]; };
layout(binding = 1) uniform sampler2D u_atlas;

in vec2 v_pixel_pos;
in vec2 v_uv;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

void main() {
    GpuMonoSprite s = sprites[v_instance_id];
    vec2 mask_half = s.mask_bounds.zw * 0.5;
    vec2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(v_pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) discard;

    vec2 uv_min = (s.tile_bounds.xy + 0.5) / globals.atlas_size;
    vec2 uv_max = (s.tile_bounds.xy + s.tile_bounds.zw - 0.5) / globals.atlas_size;
    float coverage = texture(u_atlas, clamp(v_uv, uv_min, uv_max)).r;
    float alpha = s.color.a * coverage * mask_alpha;
    if (alpha <= 1e-4) discard;
    out_color = vec4(s.color.rgb, alpha);
}
)glsl";

// 5: SubpixelSprite (dual-source blending)
constexpr const char* kSubpixelSpriteVs = R"glsl(
struct GpuSubpixelSprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer SubpixelBuf { GpuSubpixelSprite sprites[]; };

out vec2 v_pixel_pos;
out vec2 v_uv;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuSubpixelSprite s = sprites[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 pos = s.bounds.xy + s.bounds.zw * unit;
    vec2 texel = s.tile_bounds.xy + s.tile_bounds.zw * unit;
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_uv = texel / max(globals.atlas_size, vec2(1.0));
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kSubpixelSpriteFs = R"glsl(
struct GpuSubpixelSprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 color;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer SubpixelBuf { GpuSubpixelSprite sprites[]; };
layout(binding = 1) uniform sampler2D u_atlas;

in vec2 v_pixel_pos;
in vec2 v_uv;
flat in uint v_instance_id;
layout(location = 0, index = 0) out vec4 out_color;
layout(location = 0, index = 1) out vec4 out_blend;

void main() {
    GpuSubpixelSprite s = sprites[v_instance_id];
    vec2 mask_half = s.mask_bounds.zw * 0.5;
    vec2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(v_pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) discard;

    vec3 cov = saturate3(texture(u_atlas, v_uv).rgb);
    float inv_gamma = clamp(s.params.x, 0.30, 1.0);
    float fg_lum = saturate(dot(s.color.rgb, vec3(0.2126, 0.7152, 0.0722)));

    vec3 a_dark = vec3(1.0) - pow(max(vec3(1.0) - cov, vec3(0.0)), vec3(inv_gamma));
    vec3 a_light = pow(max(cov, vec3(0.0)), vec3(inv_gamma));
    vec3 sub_alpha = saturate3(mix(a_dark, a_light, fg_lum) * (s.color.a * mask_alpha));

    float max_a = max(sub_alpha.r, max(sub_alpha.g, sub_alpha.b));
    if (max_a <= 1e-4) discard;

    out_color = vec4(s.color.rgb * sub_alpha, max_a);
    out_blend = vec4(sub_alpha, max_a);
}
)glsl";

// 6: PolychromeSprite
constexpr const char* kPolySpriteVs = R"glsl(
struct GpuPolySprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 corner_radii;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer PolyBuf { GpuPolySprite sprites[]; };

out vec2 v_pixel_pos;
out vec2 v_uv;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuPolySprite s = sprites[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 pos = s.bounds.xy + s.bounds.zw * unit;
    vec2 texel = s.tile_bounds.xy + s.tile_bounds.zw * unit;
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_uv = texel / max(globals.atlas_size, vec2(1.0));
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kPolySpriteFs = R"glsl(
struct GpuPolySprite {
    vec4 bounds;
    vec4 tile_bounds;
    vec4 corner_radii;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
};
layout(std430, binding = 0) readonly buffer PolyBuf { GpuPolySprite sprites[]; };
layout(binding = 1) uniform sampler2D u_atlas;

in vec2 v_pixel_pos;
in vec2 v_uv;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

void main() {
    GpuPolySprite s = sprites[v_instance_id];
    vec2 mask_half = s.mask_bounds.zw * 0.5;
    vec2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - mask_center, mask_half, s.mask_radii));

    vec2 half_size = s.bounds.zw * 0.5;
    vec2 center = s.bounds.xy + half_size;
    float box_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - center, half_size, s.corner_radii));
    float clip_alpha = mask_alpha * box_alpha;
    if (clip_alpha <= 0.0) discard;

    vec2 uv_min = (s.tile_bounds.xy + 0.5) / globals.atlas_size;
    vec2 uv_max = (s.tile_bounds.xy + s.tile_bounds.zw - 0.5) / globals.atlas_size;
    vec4 texel = texture(u_atlas, clamp(v_uv, uv_min, uv_max));
    if (s.params.y > 0.5) {
        float lum = dot(texel.rgb, vec3(0.2126, 0.7152, 0.0722));
        texel.rgb = vec3(lum);
    }
    texel.a *= s.params.x * clip_alpha;
    if (texel.a <= 1e-4) discard;
    out_color = texel;
}
)glsl";

// 7: ExternalTexture
constexpr const char* kExternalTexVs = R"glsl(
struct GpuExternalTexture {
    vec4 bounds;
    vec4 uv_bounds;
    vec4 corner_radii;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
    vec4 uv_limits;
};
layout(std430, binding = 0) readonly buffer ExtBuf { GpuExternalTexture items[]; };

out vec2 v_pixel_pos;
out vec2 v_uv;
flat out uint v_instance_id;

void main() {
    uint instance_id = uint(gl_InstanceID) + globals.base_index;
    GpuExternalTexture s = items[instance_id];
    vec2 unit = kQuadCorners[gl_VertexID];
    vec2 pos = s.bounds.xy + s.bounds.zw * unit;
    vec2 ndc = vec2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_pixel_pos = pos;
    v_uv = s.uv_bounds.xy + s.uv_bounds.zw * unit;
    v_instance_id = instance_id;
}
)glsl";

constexpr const char* kExternalTexFs = R"glsl(
struct GpuExternalTexture {
    vec4 bounds;
    vec4 uv_bounds;
    vec4 corner_radii;
    vec4 mask_bounds;
    vec4 mask_radii;
    vec4 params;
    vec4 uv_limits;
};
layout(std430, binding = 0) readonly buffer ExtBuf { GpuExternalTexture items[]; };
layout(binding = 1) uniform sampler2D u_tex;

in vec2 v_pixel_pos;
in vec2 v_uv;
flat in uint v_instance_id;
layout(location = 0) out vec4 out_color;

void main() {
    GpuExternalTexture s = items[v_instance_id];
    vec2 mask_half = s.mask_bounds.zw * 0.5;
    vec2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - mask_center, mask_half, s.mask_radii));

    vec2 half_size = s.bounds.zw * 0.5;
    vec2 center = s.bounds.xy + half_size;
    float box_alpha = saturate(0.5 - rounded_box_sdf(v_pixel_pos - center, half_size, s.corner_radii));
    float clip_alpha = mask_alpha * box_alpha;
    if (clip_alpha <= 0.0) discard;

    vec4 texel = texture(u_tex, clamp(v_uv, s.uv_limits.xy, s.uv_limits.zw));
    float exposure = max(s.params.y, 0.0);
    int mode = int(round(s.params.z));

    vec4 out_col = vec4(saturate3(texel.rgb * exposure), saturate(texel.a));
    if (mode == 1) {
        float v = saturate(texel.r * exposure);
        out_col = vec4(v, 0.0, 0.0, 1.0);
    } else if (mode == 2) {
        float v = saturate(texel.g * exposure);
        out_col = vec4(0.0, v, 0.0, 1.0);
    } else if (mode == 3) {
        float v = saturate(texel.b * exposure);
        out_col = vec4(0.0, 0.0, v, 1.0);
    } else if (mode == 4) {
        float v = saturate(texel.a);
        out_col = vec4(v, v, v, 1.0);
    } else if (mode == 5) {
        float lum = saturate(dot(texel.rgb * exposure, vec3(0.2126, 0.7152, 0.0722)));
        out_col = vec4(lum, lum, lum, 1.0);
    }

    if (s.params.w > 0.5) {
        ivec2 cell = ivec2(floor((v_pixel_pos - s.bounds.xy) / 8.0));
        float checker = (((cell.x + cell.y) & 1) == 0) ? 0.18 : 0.12;
        out_col.rgb = mix(vec3(checker), out_col.rgb, out_col.a);
        out_col.a = 1.0;
    }

    out_col.a *= s.params.x * clip_alpha;
    if (out_col.a <= 1e-4) discard;
    out_color = out_col;
}
)glsl";

struct ShaderSources {
    const char* name;
    const char* vertex;
    const char* fragment;
};

constexpr std::array<ShaderSources, gpu::kPipelineCount> kPipelineShaders{{
    {"shadow", kShadowVs, kShadowFs},
    {"quad", kQuadVs, kQuadFs},
    {"path", kPathVs, kPathFs},
    {"underline", kUnderlineVs, kUnderlineFs},
    {"monochrome_sprite", kMonoSpriteVs, kMonoSpriteFs},
    {"subpixel_sprite", kSubpixelSpriteVs, kSubpixelSpriteFs},
    {"polychrome_sprite", kPolySpriteVs, kPolySpriteFs},
    {"external_texture", kExternalTexVs, kExternalTexFs},
}};

struct GlPipeline {
    GLuint program = 0;
    GLuint ssbo = 0;
    std::size_t capacity = 0;
    gpu::Stream previous;
};

struct UploadedGlAtlas {
    GLuint texture = 0;
    std::uint64_t revision = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

class OpenGLRenderer final : public Renderer {
public:
    OpenGLRenderer(HWND hwnd, Size<DevicePixels> initial_size)
        : target_hwnd_(hwnd),
          offscreen_(hwnd == nullptr),
          width_(std::max<std::int32_t>(1, initial_size.width.value)),
          height_(std::max<std::int32_t>(1, initial_size.height.value)) {
        try {
            init_context();
            gl_.load();
            init_resources();
            if (offscreen_) {
                recreate_offscreen_fbo();
            }
        } catch (...) {
            cleanup();
            throw;
        }
    }

    ~OpenGLRenderer() override { cleanup(); }

    RendererBackend backend() const noexcept override { return RendererBackend::OpenGL; }
    void* native_device() const noexcept override { return rc_; }
    void* native_device_context() const noexcept override { return dc_; }
    RenderStats last_stats() const noexcept override { return stats_; }

    void resize(Size<DevicePixels> new_size) override {
        const auto w = std::max<std::int32_t>(1, new_size.width.value);
        const auto h = std::max<std::int32_t>(1, new_size.height.value);
        if (w == width_ && h == height_ && (!offscreen_ || fbo_ != 0)) {
            return;
        }
        width_ = w;
        height_ = h;
        ready_ = false;
        if (offscreen_) {
            make_current();
            recreate_offscreen_fbo();
        }
    }

    void draw(const Scene& scene, const TextureAtlas* atlas, Rgba clear_color) override {
        make_current();
        frame_.encode(scene, atlas, backend());
        stats_ = frame_.stats;

        for (std::size_t i = 0; i < pipelines_.size(); ++i) {
            stats_.instance_bytes_uploaded += upload_stream(pipelines_[i], frame_.streams[i]);
        }
        upload_globals();

        if (atlas && atlas->generation() != atlas_generation_) {
            clear_atlases();
            atlas_generation_ = atlas->generation();
        }

        gl_.bind_framebuffer(kGlFramebuffer, offscreen_ ? fbo_ : 0u);
        glViewport(0, 0, width_, height_);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_STENCIL_TEST);
        glEnable(GL_BLEND);
        gl_.blend_equation_separate(kGlFuncAdd, kGlFuncAdd);

        const auto clear = gpu::premultiplied(clear_color);
        glClearColor(clear[0], clear[1], clear[2], clear[3]);
        glClear(GL_COLOR_BUFFER_BIT);

        gl_.bind_vertex_array(vao_);

        auto active_pipeline = gpu::kPipelineCount;
        int active_blend = -1; // 0 = standard, 1 = subpixel

        for (std::size_t i = 0; i < frame_.draws.size(); ++i) {
            const auto& draw = frame_.draws[i];
            const auto& pipe = pipelines_[draw.pipeline()];
            if (active_pipeline != draw.pipeline()) {
                gl_.use_program(pipe.program);
                gl_.bind_buffer_base(kGlShaderStorageBuffer, 0, pipe.ssbo);
                active_pipeline = draw.pipeline();
            }
            const int desired_blend = (draw.kind == PrimitiveKind::SubpixelSprite) ? 1 : 0;
            if (active_blend != desired_blend) {
                if (desired_blend == 1) {
                    gl_.blend_func_separate(GL_ONE, kGlOneMinusSrc1Color, GL_ONE, kGlOneMinusSrc1Alpha);
                } else {
                    gl_.blend_func_separate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                }
                active_blend = desired_blend;
            }

            const auto ubo_offset = static_cast<GLintptr>(i * globals_stride_);
            gl_.bind_buffer_range(kGlUniformBuffer, 0, globals_ubo_, ubo_offset, sizeof(gpu::Globals));

            if (draw.page || draw.external) {
                const GLuint tex = draw.external
                    ? static_cast<GLuint>(reinterpret_cast<std::uintptr_t>(draw.external->native_srv))
                    : sync_atlas_texture(*draw.page);
                gl_.active_texture(kGlTexture1);
                glBindTexture(GL_TEXTURE_2D, tex);
                gl_.bind_sampler(1, draw.nearest ? point_sampler_ : linear_sampler_);
            }

            if (draw.instances > 1) {
                gl_.draw_arrays_instanced(GL_TRIANGLES, 0, static_cast<GLsizei>(draw.vertices),
                                          static_cast<GLsizei>(draw.instances));
            } else {
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(draw.vertices));
            }
        }

        gl_.bind_sampler(1, 0);
        gl_.active_texture(kGlTexture1);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl_.bind_vertex_array(0);
        gl_.use_program(0);

        if (!offscreen_) {
            SwapBuffers(dc_);
        } else {
            glFlush();
        }
        ready_ = true;
    }

    bool read_frame(const FrameReader& reader) override {
        if (!offscreen_ || !ready_ || !fbo_) return false;
        make_current();
        const std::size_t row_bytes = static_cast<std::size_t>(width_) * 4u;
        const std::size_t total_bytes = row_bytes * static_cast<std::size_t>(height_);
        raw_readback_.resize(total_bytes);
        flipped_readback_.resize(total_bytes);

        gl_.bind_framebuffer(kGlReadFramebuffer, fbo_);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width_, height_, kGlBgra, GL_UNSIGNED_BYTE, raw_readback_.data());
        gl_.bind_framebuffer(kGlReadFramebuffer, 0);

        // OpenGL glReadPixels returns bottom-up rows; flip vertically to top-down BGRA8.
        for (std::int32_t y = 0; y < height_; ++y) {
            const auto src_row = static_cast<std::size_t>(height_ - 1 - y);
            std::memcpy(flipped_readback_.data() + static_cast<std::size_t>(y) * row_bytes,
                        raw_readback_.data() + src_row * row_bytes, row_bytes);
        }

        const Size<DevicePixels> sz{DevicePixels{width_}, DevicePixels{height_}};
        return reader(BgraFrame{sz, static_cast<std::uint32_t>(row_bytes), flipped_readback_.data()});
    }

private:
    void make_current() const {
        if (wglGetCurrentContext() != rc_ || wglGetCurrentDC() != dc_) {
            if (!wglMakeCurrent(dc_, rc_)) {
                throw std::runtime_error("cgui OpenGL: wglMakeCurrent failed");
            }
        }
    }

    void init_context() {
        const auto ext = bootstrap_wgl_extensions();
        if (!ext.create_context_attribs) {
            throw std::runtime_error("cgui OpenGL: WGL_ARB_create_context_profile unavailable");
        }

        if (offscreen_) {
            owned_hwnd_ = create_hidden_window();
            target_hwnd_ = owned_hwnd_;
        }

        dc_ = GetDC(target_hwnd_);
        if (!dc_) {
            throw std::runtime_error("cgui OpenGL: GetDC failed");
        }

        if (GetPixelFormat(dc_) == 0) {
            int pixel_format = 0;
            PIXELFORMATDESCRIPTOR pfd = make_basic_pfd();
            if (ext.choose_pixel_format) {
                const int attribs[] = {
                    kWglDrawToWindowArb, GL_TRUE,
                    kWglSupportOpenglArb, GL_TRUE,
                    kWglDoubleBufferArb, GL_TRUE,
                    kWglAccelerationArb, kWglFullAccelerationArb,
                    kWglPixelTypeArb, kWglTypeRgbaArb,
                    kWglColorBitsArb, 32,
                    kWglAlphaBitsArb, 8,
                    0,
                };
                UINT num_formats = 0;
                if (!ext.choose_pixel_format(dc_, attribs, nullptr, 1, &pixel_format, &num_formats) || num_formats == 0) {
                    pixel_format = 0;
                }
            }
            if (pixel_format == 0) {
                pixel_format = ChoosePixelFormat(dc_, &pfd);
            }
            if (pixel_format == 0) {
                throw std::runtime_error("cgui OpenGL: ChoosePixelFormat failed");
            }
            DescribePixelFormat(dc_, pixel_format, sizeof(pfd), &pfd);
            if (!SetPixelFormat(dc_, pixel_format, &pfd)) {
                throw std::runtime_error("cgui OpenGL: SetPixelFormat failed");
            }
        }

        const int ctx_attribs[] = {
            kWglContextMajorVersionArb, 4,
            kWglContextMinorVersionArb, 3,
            kWglContextProfileMaskArb, kWglContextCoreProfileBitArb,
            0,
        };
        rc_ = ext.create_context_attribs(dc_, nullptr, ctx_attribs);
        if (!rc_) {
            throw std::runtime_error("cgui OpenGL: OpenGL 4.3 Core Profile context creation failed");
        }
        if (!wglMakeCurrent(dc_, rc_)) {
            throw std::runtime_error("cgui OpenGL: wglMakeCurrent failed");
        }
        if (!offscreen_ && ext.swap_interval) {
            ext.swap_interval(1);
        }
    }

    GLuint compile_shader(GLenum stage, const char* name, const char* body) const {
        const GLuint shader = gl_.create_shader(stage);
        const GLchar* parts[2] = {kCommonHeader, body};
        gl_.shader_source(shader, 2, parts, nullptr);
        gl_.compile_shader(shader);
        GLint ok = 0;
        gl_.get_shader_iv(shader, kGlCompileStatus, &ok);
        if (!ok) {
            GLint len = 0;
            gl_.get_shader_iv(shader, kGlInfoLogLength, &len);
            std::string log(static_cast<std::size_t>(std::max(len, 1)), '\0');
            if (len > 0) gl_.get_shader_info_log(shader, len, nullptr, log.data());
            gl_.delete_shader(shader);
            throw std::runtime_error(std::string("cgui OpenGL: shader compile failed (") + name + "): " + log);
        }
        return shader;
    }

    GLuint build_program(const ShaderSources& src) const {
        const GLuint vs = compile_shader(kGlVertexShader, src.name, src.vertex);
        GLuint fs = 0;
        try {
            fs = compile_shader(kGlFragmentShader, src.name, src.fragment);
        } catch (...) {
            gl_.delete_shader(vs);
            throw;
        }
        const GLuint prog = gl_.create_program();
        gl_.attach_shader(prog, vs);
        gl_.attach_shader(prog, fs);
        gl_.link_program(prog);
        gl_.delete_shader(vs);
        gl_.delete_shader(fs);
        GLint ok = 0;
        gl_.get_program_iv(prog, kGlLinkStatus, &ok);
        if (!ok) {
            GLint len = 0;
            gl_.get_program_iv(prog, kGlInfoLogLength, &len);
            std::string log(static_cast<std::size_t>(std::max(len, 1)), '\0');
            if (len > 0) gl_.get_program_info_log(prog, len, nullptr, log.data());
            gl_.delete_program(prog);
            throw std::runtime_error(std::string("cgui OpenGL: program link failed (") + src.name + "): " + log);
        }
        return prog;
    }

    void init_resources() {
        GLint ubo_align = 256;
        glGetIntegerv(kGlUniformBufferOffsetAlignment, &ubo_align);
        const auto align = static_cast<std::size_t>(std::max(ubo_align, 16));
        globals_stride_ = gpu::align_up(sizeof(gpu::Globals), align);

        gl_.gen_vertex_arrays(1, &vao_);
        gl_.gen_buffers(1, &globals_ubo_);

        gl_.gen_samplers(1, &linear_sampler_);
        gl_.sampler_parameter_i(linear_sampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl_.sampler_parameter_i(linear_sampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl_.sampler_parameter_i(linear_sampler_, GL_TEXTURE_WRAP_S, static_cast<GLint>(kGlClampToEdge));
        gl_.sampler_parameter_i(linear_sampler_, GL_TEXTURE_WRAP_T, static_cast<GLint>(kGlClampToEdge));

        gl_.gen_samplers(1, &point_sampler_);
        gl_.sampler_parameter_i(point_sampler_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl_.sampler_parameter_i(point_sampler_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl_.sampler_parameter_i(point_sampler_, GL_TEXTURE_WRAP_S, static_cast<GLint>(kGlClampToEdge));
        gl_.sampler_parameter_i(point_sampler_, GL_TEXTURE_WRAP_T, static_cast<GLint>(kGlClampToEdge));

        for (std::size_t i = 0; i < pipelines_.size(); ++i) {
            pipelines_[i].program = build_program(kPipelineShaders[i]);
            gl_.gen_buffers(1, &pipelines_[i].ssbo);
        }
    }

    void recreate_offscreen_fbo() {
        if (fbo_color_tex_) {
            glDeleteTextures(1, &fbo_color_tex_);
            fbo_color_tex_ = 0;
        }
        if (!fbo_) {
            gl_.gen_framebuffers(1, &fbo_);
        }
        glGenTextures(1, &fbo_color_tex_);
        glBindTexture(GL_TEXTURE_2D, fbo_color_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(kGlRgba8), width_, height_, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);

        gl_.bind_framebuffer(kGlFramebuffer, fbo_);
        gl_.framebuffer_texture_2d(kGlFramebuffer, kGlColorAttachment0, GL_TEXTURE_2D, fbo_color_tex_, 0);
        const GLenum status = gl_.check_framebuffer_status(kGlFramebuffer);
        gl_.bind_framebuffer(kGlFramebuffer, 0);
        if (status != kGlFramebufferComplete) {
            throw std::runtime_error("cgui OpenGL: offscreen framebuffer incomplete");
        }
    }

    std::size_t upload_stream(GlPipeline& pipe, gpu::Stream& stream) const {
        if (stream.values.empty()) return 0;
        const std::size_t bytes = stream.size();
        const bool replaced = bytes > pipe.capacity;
        gl_.bind_buffer(kGlShaderStorageBuffer, pipe.ssbo);
        if (replaced) {
            const std::size_t new_cap = std::max(bytes, std::max<std::size_t>(64u * stream.stride, pipe.capacity * 2));
            gl_.buffer_data(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(new_cap), nullptr, kGlDynamicDraw);
            pipe.capacity = new_cap;
        }
        const auto changed = stream.changes(pipe.previous, replaced);
        if (!changed.size()) return 0;
        gl_.buffer_sub_data(kGlShaderStorageBuffer, static_cast<GLintptr>(changed.begin),
                            static_cast<GLsizeiptr>(changed.size()), stream.data() + changed.begin);
        std::swap(pipe.previous, stream);
        return changed.size();
    }

    void upload_globals() {
        if (frame_.draws.empty()) return;
        const std::size_t needed = frame_.draws.size() * globals_stride_;
        globals_staging_.resize(needed);
        for (std::size_t i = 0; i < frame_.draws.size(); ++i) {
            const auto g = frame_.draws[i].globals(static_cast<std::uint32_t>(width_),
                                                   static_cast<std::uint32_t>(height_));
            std::memcpy(globals_staging_.data() + i * globals_stride_, &g, sizeof(g));
        }
        gl_.bind_buffer(kGlUniformBuffer, globals_ubo_);
        if (needed > globals_capacity_) {
            globals_capacity_ = std::max(needed, std::max<std::size_t>(32u * globals_stride_, globals_capacity_ * 2));
            gl_.buffer_data(kGlUniformBuffer, static_cast<GLsizeiptr>(globals_capacity_), nullptr, kGlStreamDraw);
        }
        gl_.buffer_sub_data(kGlUniformBuffer, 0, static_cast<GLsizeiptr>(needed), globals_staging_.data());
    }

    GLuint sync_atlas_texture(const AtlasTexturePage& page) {
        auto& entry = uploaded_atlases_[page.id];
        const bool recreate = !entry.texture || entry.width != page.width || entry.height != page.height;
        const GLint internal_fmt = (page.kind == AtlasKind::Monochrome) ? static_cast<GLint>(kGlR8) : static_cast<GLint>(kGlRgba8);
        const GLenum upload_fmt = (page.kind == AtlasKind::Monochrome) ? kGlRed : kGlBgra;

        if (recreate) {
            if (entry.texture) glDeleteTextures(1, &entry.texture);
            glGenTextures(1, &entry.texture);
            glBindTexture(GL_TEXTURE_2D, entry.texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(kGlClampToEdge));
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(kGlClampToEdge));
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glPixelStorei(kGlUnpackRowLength, 0);
            glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, page.width, page.height, 0,
                         upload_fmt, GL_UNSIGNED_BYTE, page.pixels.data());
            stats_.atlas_bytes_uploaded += page.pixels.size();
            entry.width = page.width;
            entry.height = page.height;
            entry.revision = page.revision;
        } else if (entry.revision != page.revision) {
            const auto dirty = page.dirty_since(entry.revision);
            const auto bpp = page.bytes_per_pixel();
            stats_.atlas_bytes_uploaded += static_cast<std::uint64_t>(dirty.size.width.value) * bpp * dirty.size.height.value;
            const auto pitch = static_cast<std::size_t>(page.width) * bpp;
            const auto* pixels = page.pixels.data() + static_cast<std::size_t>(dirty.top().value) * pitch +
                                 static_cast<std::size_t>(dirty.left().value) * bpp;
            glBindTexture(GL_TEXTURE_2D, entry.texture);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glPixelStorei(kGlUnpackRowLength, page.width);
            glTexSubImage2D(GL_TEXTURE_2D, 0, dirty.left().value, dirty.top().value,
                            dirty.size.width.value, dirty.size.height.value,
                            upload_fmt, GL_UNSIGNED_BYTE, pixels);
            glPixelStorei(kGlUnpackRowLength, 0);
            entry.revision = page.revision;
        }
        return entry.texture;
    }

    void clear_atlases() {
        for (auto& [id, entry] : uploaded_atlases_) {
            if (entry.texture) glDeleteTextures(1, &entry.texture);
        }
        uploaded_atlases_.clear();
    }

    void cleanup() noexcept {
        if (rc_ && dc_) {
            if (wglMakeCurrent(dc_, rc_)) {
                clear_atlases();
                for (auto& pipe : pipelines_) {
                    if (pipe.program && gl_.delete_program) gl_.delete_program(pipe.program);
                    if (pipe.ssbo && gl_.delete_buffers) gl_.delete_buffers(1, &pipe.ssbo);
                    pipe.program = 0;
                    pipe.ssbo = 0;
                }
                if (globals_ubo_ && gl_.delete_buffers) {
                    gl_.delete_buffers(1, &globals_ubo_);
                    globals_ubo_ = 0;
                }
                if (vao_ && gl_.delete_vertex_arrays) {
                    gl_.delete_vertex_arrays(1, &vao_);
                    vao_ = 0;
                }
                if (linear_sampler_ && gl_.delete_samplers) {
                    gl_.delete_samplers(1, &linear_sampler_);
                    linear_sampler_ = 0;
                }
                if (point_sampler_ && gl_.delete_samplers) {
                    gl_.delete_samplers(1, &point_sampler_);
                    point_sampler_ = 0;
                }
                if (fbo_color_tex_) {
                    glDeleteTextures(1, &fbo_color_tex_);
                    fbo_color_tex_ = 0;
                }
                if (fbo_ && gl_.delete_framebuffers) {
                    gl_.delete_framebuffers(1, &fbo_);
                    fbo_ = 0;
                }
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(rc_);
            rc_ = nullptr;
        }
        if (dc_ && target_hwnd_) {
            ReleaseDC(target_hwnd_, dc_);
            dc_ = nullptr;
        }
        if (owned_hwnd_) {
            DestroyWindow(owned_hwnd_);
            owned_hwnd_ = nullptr;
            target_hwnd_ = nullptr;
        }
    }

    HWND target_hwnd_ = nullptr;
    HWND owned_hwnd_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC rc_ = nullptr;
    bool offscreen_ = false;
    bool ready_ = false;
    std::int32_t width_ = 1;
    std::int32_t height_ = 1;

    GlFunctions gl_{};
    GLuint vao_ = 0;
    GLuint globals_ubo_ = 0;
    std::size_t globals_stride_ = 256;
    std::size_t globals_capacity_ = 0;
    std::vector<std::uint8_t> globals_staging_;
    GLuint linear_sampler_ = 0;
    GLuint point_sampler_ = 0;
    GLuint fbo_ = 0;
    GLuint fbo_color_tex_ = 0;

    gpu::Frame frame_;
    std::array<GlPipeline, gpu::kPipelineCount> pipelines_;
    std::uint64_t atlas_generation_ = 0;
    std::unordered_map<std::uint32_t, UploadedGlAtlas> uploaded_atlases_;
    std::vector<std::uint8_t> raw_readback_;
    std::vector<std::uint8_t> flipped_readback_;
    RenderStats stats_{};
};

} // namespace

std::unique_ptr<Renderer> create_opengl_renderer(const PlatformWindow& window) {
    auto* hwnd = static_cast<HWND>(window.native_handle());
    return std::make_unique<OpenGLRenderer>(hwnd, window.drawable_size());
}

} // namespace cgui
