#include "globals.hlsli"

struct GpuExternalTexture {
    float4 bounds;       // x, y, w, h
    float4 uv_bounds;    // u0, v0, uw, vh
    float4 corner_radii; // tl, tr, br, bl
    float4 mask_bounds;  // x, y, w, h
    float4 mask_radii;   // tl, tr, br, bl
    float4 params;       // x: opacity, y: exposure, z: channel_mode, w: checkerboard
    float4 uv_limits;
};

StructuredBuffer<GpuExternalTexture> items : register(t0);
Texture2D<float4> ext_tex : register(t1);
SamplerState active_sampler : register(s0);

struct VsOut {
    float4 position : SV_Position;
    float2 pixel_pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    nointerpolation uint instance_id : TEXCOORD2;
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
    GpuExternalTexture s = items[instance_id];
    float2 unit = kQuadCorners[vertex_id];
    float2 pos = s.bounds.xy + s.bounds.zw * unit;

    float2 ndc = float2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );

    VsOut o;
    o.position = float4(ndc, 0.0, 1.0);
    o.pixel_pos = pos;
    o.uv = s.uv_bounds.xy + s.uv_bounds.zw * unit;
    o.instance_id = instance_id;
    return o;
}

float4 ps_main(VsOut inp) : SV_Target {
    GpuExternalTexture s = items[inp.instance_id];

    float2 mask_half = s.mask_bounds.zw * 0.5;
    float2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, s.mask_radii));

    float2 half_size = s.bounds.zw * 0.5;
    float2 center = s.bounds.xy + half_size;
    float box_alpha = saturate(0.5 - rounded_box_sdf(inp.pixel_pos - center, half_size, s.corner_radii));
    float clip_alpha = mask_alpha * box_alpha;
    if (clip_alpha <= 0.0) {
        discard;
    }

    float4 texel = ext_tex.Sample(active_sampler, clamp(inp.uv, s.uv_limits.xy, s.uv_limits.zw));
    float exposure = max(s.params.y, 0.0);
    int mode = (int)round(s.params.z);

    float4 out_col = float4(saturate(texel.rgb * exposure), saturate(texel.a));
    if (mode == 1) {
        float v = saturate(texel.r * exposure);
        out_col = float4(v, 0.0, 0.0, 1.0);
    } else if (mode == 2) {
        float v = saturate(texel.g * exposure);
        out_col = float4(0.0, v, 0.0, 1.0);
    } else if (mode == 3) {
        float v = saturate(texel.b * exposure);
        out_col = float4(0.0, 0.0, v, 1.0);
    } else if (mode == 4) {
        float v = saturate(texel.a);
        out_col = float4(v, v, v, 1.0);
    } else if (mode == 5) {
        float lum = saturate(dot(texel.rgb * exposure, float3(0.2126, 0.7152, 0.0722)));
        out_col = float4(lum, lum, lum, 1.0);
    }

    if (s.params.w > 0.5) {
        int2 cell = (int2)floor((inp.pixel_pos - s.bounds.xy) / 8.0);
        float checker = (((cell.x + cell.y) & 1) == 0) ? 0.18 : 0.12;
        out_col.rgb = lerp(float3(checker, checker, checker), out_col.rgb, out_col.a);
        out_col.a = 1.0;
    }

    out_col.a *= s.params.x * clip_alpha;
    if (out_col.a <= 1e-4) {
        discard;
    }
    return out_col;
}
