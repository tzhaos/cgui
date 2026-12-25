#include "globals.hlsli"

struct GpuPathVertex {
    float2 position;
    float2 _pad;
    float4 color;
    float4 mask_bounds;
    float4 mask_radii;
};

StructuredBuffer<GpuPathVertex> vertices : register(t0);

struct VsOut {
    float4 position : SV_Position;
    float2 pixel_pos : TEXCOORD0;
    float4 color : COLOR0;
    nointerpolation float4 mask_bounds : TEXCOORD1;
    nointerpolation float4 mask_radii : TEXCOORD2;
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

VsOut vs_main(uint vertex_id : SV_VertexID) {
    vertex_id += globals.base_index;
    GpuPathVertex v = vertices[vertex_id];
    float2 ndc = float2(
        (v.position.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (v.position.y / globals.viewport_size.y) * 2.0
    );

    VsOut o;
    o.position = float4(ndc, 0.0, 1.0);
    o.pixel_pos = v.position;
    o.color = v.color;
    o.mask_bounds = v.mask_bounds;
    o.mask_radii = v.mask_radii;
    return o;
}

float4 ps_main(VsOut inp) : SV_Target {
    float2 mask_half = inp.mask_bounds.zw * 0.5;
    float2 mask_center = inp.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, inp.mask_radii));
    if (mask_alpha <= 0.0) {
        discard;
    }

    float4 col = inp.color;
    col.a *= mask_alpha;
    if (col.a <= 1e-4) {
        discard;
    }
    return col;
}
