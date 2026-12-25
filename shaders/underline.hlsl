#include "globals.hlsli"

struct GpuUnderline {
    float4 bounds;      // x, y, w, h
    float4 color;       // rgba
    float4 mask_bounds; // x, y, w, h
    float4 mask_radii;  // tl, tr, br, bl
    float4 params;      // x: thickness, y: wavy (0 or 1), zw: unused
};

StructuredBuffer<GpuUnderline> underlines : register(t0);

struct VsOut {
    float4 position : SV_Position;
    float2 pixel_pos : TEXCOORD0;
    nointerpolation uint instance_id : TEXCOORD1;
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
    GpuUnderline u = underlines[instance_id];
    float2 unit = kQuadCorners[vertex_id];
    float2 pos = u.bounds.xy + u.bounds.zw * unit;

    float2 ndc = float2(
        (pos.x / globals.viewport_size.x) * 2.0 - 1.0,
        1.0 - (pos.y / globals.viewport_size.y) * 2.0
    );

    VsOut o;
    o.position = float4(ndc, 0.0, 1.0);
    o.pixel_pos = pos;
    o.instance_id = instance_id;
    return o;
}

float4 ps_main(VsOut inp) : SV_Target {
    GpuUnderline u = underlines[inp.instance_id];

    float2 mask_half = u.mask_bounds.zw * 0.5;
    float2 mask_center = u.mask_bounds.xy + mask_half;
    float mask_alpha = saturate(0.5 - rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, u.mask_radii));
    if (mask_alpha <= 0.0) {
        discard;
    }

    float thickness = max(u.params.x, 1.0);
    float alpha = 1.0;
    if (u.params.y > 0.5) {
        float2 local = inp.pixel_pos - u.bounds.xy;
        float half_h = max(u.bounds.w * 0.5, 1.5);
        float amp = max(half_h - thickness * 0.5, 0.5);
        float freq = 6.2831853 / max(half_h * 3.0, 4.0);
        float wave_y = half_h + sin(local.x * freq) * amp;
        float dist = abs(local.y - wave_y) - thickness * 0.5;
        alpha = saturate(0.5 - dist);
    }

    float4 color = u.color;
    color.a *= alpha * mask_alpha;
    if (color.a <= 1e-4) {
        discard;
    }
    return color;
}
