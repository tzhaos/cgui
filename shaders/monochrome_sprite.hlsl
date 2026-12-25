#include "globals.hlsli"

struct GpuMonoSprite {
    float4 bounds;      // x, y, w, h (physical pixels)
    float4 tile_bounds; // x, y, w, h (texels)
    float4 color;       // rgba
    float4 mask_bounds; // x, y, w, h
    float4 mask_radii;  // tl, tr, br, bl
};

StructuredBuffer<GpuMonoSprite> sprites : register(t0);
Texture2D<float> atlas_tex : register(t1);
SamplerState linear_sampler : register(s0);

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
    GpuMonoSprite s = sprites[instance_id];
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

float4 ps_main(VsOut inp) : SV_Target {
    GpuMonoSprite s = sprites[inp.instance_id];

    float2 mask_half = s.mask_bounds.zw * 0.5;
    float2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) {
        discard;
    }

    float2 uv_min = (s.tile_bounds.xy + 0.5) / globals.atlas_size;
    float2 uv_max = (s.tile_bounds.xy + s.tile_bounds.zw - 0.5) / globals.atlas_size;
    float coverage = atlas_tex.Sample(linear_sampler, clamp(inp.uv, uv_min, uv_max));
    float alpha = s.color.a * coverage * mask_alpha;
    if (alpha <= 1e-4) {
        discard;
    }
    return float4(s.color.rgb, alpha);
}
