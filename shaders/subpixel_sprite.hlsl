#include "globals.hlsli"

struct GpuSubpixelSprite {
    float4 bounds;      // x, y, w, h (snapped physical pixels)
    float4 tile_bounds; // x, y, w, h (texels)
    float4 color;       // foreground sRGB rgba
    float4 mask_bounds; // x, y, w, h
    float4 mask_radii;  // tl, tr, br, bl
    float4 params;      // x: inv_gamma (1.0 / blendGamma), yzw: unused
};

StructuredBuffer<GpuSubpixelSprite> sprites : register(t0);
Texture2D<float4> atlas_tex : register(t1);
SamplerState point_sampler : register(s0);

struct VsOut {
    float4 position : SV_Position;
    float2 pixel_pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    nointerpolation uint instance_id : TEXCOORD2;
};

struct PsOut {
#ifdef __spirv__
    [[vk::location(0)]] [[vk::index(0)]]
#endif
    float4 color : SV_Target0;
#ifdef __spirv__
    [[vk::location(0)]] [[vk::index(1)]]
#endif
    float4 blend : SV_Target1;
};

static const float2 kQuadCorners[6] = {
    float2(0.0, 0.0),
    float2(1.0, 0.0),
    float2(0.0, 1.0),
    float2(0.0, 1.0),
    float2(1.0, 0.0),
    float2(1.0, 1.0),
};

float pick_corner_radius(float2 p, float4 radii) {
    float2 r_pair = (p.x > 0.0) ? float2(radii.y, radii.z) : float2(radii.x, radii.w);
    return (p.y > 0.0) ? r_pair.y : r_pair.x;
}

float rounded_box_sdf(float2 p, float2 half_size, float4 radii) {
    float r = pick_corner_radius(p, radii);
    float2 q = abs(p) - half_size + float2(r, r);
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

VsOut vs_main(uint vertex_id : SV_VertexID, uint instance_id : SV_InstanceID) {
    instance_id += globals.base_index;
    GpuSubpixelSprite s = sprites[instance_id];
    float2 unit = kQuadCorners[vertex_id];
    float2 pos = s.bounds.xy + s.bounds.zw * unit;
    float2 texel = s.tile_bounds.xy + s.tile_bounds.zw * unit;

    float2 ndc = float2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );

    VsOut o;
    o.position = float4(ndc, 0.0, 1.0);
    o.pixel_pos = pos;
    o.uv = texel / max(globals.atlas_size, float2(1.0, 1.0));
    o.instance_id = instance_id;
    return o;
}

PsOut ps_main(VsOut inp) {
    GpuSubpixelSprite s = sprites[inp.instance_id];

    float2 mask_half = s.mask_bounds.zw * 0.5;
    float2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) {
        discard;
    }

    float3 cov = saturate(atlas_tex.Sample(point_sampler, inp.uv).rgb);
    float inv_gamma = clamp(s.params.x, 0.30, 1.0);
    float fg_lum = saturate(dot(s.color.rgb, float3(0.2126, 0.7152, 0.0722)));

    // Luminance-aware gamma correction matching DirectWrite/Direct2D ClearType blending in UNORM targets:
    // dark text on light surface uses 1 - (1 - cov)^(1/gamma); light text on dark surface uses cov^(1/gamma).
    float3 a_dark = 1.0 - pow(max(1.0 - cov, 0.0), inv_gamma);
    float3 a_light = pow(max(cov, 0.0), inv_gamma);
    float3 sub_alpha = saturate(lerp(a_dark, a_light, fg_lum) * (s.color.a * mask_alpha));

    float max_a = max(sub_alpha.r, max(sub_alpha.g, sub_alpha.b));
    if (max_a <= 1e-4) {
        discard;
    }

    PsOut outp;
    outp.color = float4(s.color.rgb * sub_alpha, max_a);
    outp.blend = float4(sub_alpha, max_a);
    return outp;
}
