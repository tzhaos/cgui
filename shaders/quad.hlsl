#include "globals.hlsli"

struct GpuQuad {
    float4 bounds;        // x, y, width, height (physical pixels)
    float4 corner_radii;  // tl, tr, br, bl
    float4 background;    // rgba
    float4 background_end;// rgba (gradient end)
    float4 border_color;  // rgba
    float4 border_widths; // top, right, bottom, left
    float4 mask_bounds;   // x, y, width, height
    float4 mask_radii;    // tl, tr, br, bl
    float4 extra;         // x: has_gradient, y: cos(angle), z: sin(angle), w: unused
};

StructuredBuffer<GpuQuad> quads : register(t0);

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
    // p is relative to box center: x>0 right, y>0 bottom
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
    GpuQuad q = quads[instance_id];
    float2 unit = kQuadCorners[vertex_id];

    // Expand by 1px for crisp anti-aliased outer edge.
    float2 min_pt = q.bounds.xy - float2(1.0, 1.0);
    float2 max_pt = q.bounds.xy + q.bounds.zw + float2(1.0, 1.0);
    float2 pos = lerp(min_pt, max_pt, unit);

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
    GpuQuad q = quads[inp.instance_id];

    // Rounded ContentMask clipping with 1px analytic antialiasing.
    float2 mask_half = q.mask_bounds.zw * 0.5;
    float2 mask_center = q.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, q.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) {
        discard;
    }

    float2 half_size = q.bounds.zw * 0.5;
    float2 center = q.bounds.xy + half_size;
    float2 local = inp.pixel_pos - center;

    float outer_dist = rounded_box_sdf(local, half_size, q.corner_radii);
    float outer_alpha = saturate(0.5 - outer_dist) * mask_alpha;
    if (outer_alpha <= 0.0) {
        discard;
    }

    float4 fill_color = q.background;
    if (q.extra.x > 0.5) {
        float2 dir = float2(q.extra.y, q.extra.z);
        float2 norm_pos = (inp.pixel_pos - q.bounds.xy) / max(q.bounds.zw, float2(1.0, 1.0)) - 0.5;
        float t = saturate(dot(norm_pos, dir) + 0.5);
        fill_color = lerp(q.background, q.background_end, t);
    }

    float4 color = fill_color;
    float4 bw = q.border_widths; // top, right, bottom, left
    if (bw.x > 0.0 || bw.y > 0.0 || bw.z > 0.0 || bw.w > 0.0) {
        float2 inner_min = q.bounds.xy + float2(bw.w, bw.x);
        float2 inner_max = q.bounds.xy + q.bounds.zw - float2(bw.y, bw.z);
        float2 inner_size = max(inner_max - inner_min, float2(0.0, 0.0));
        float2 inner_half = inner_size * 0.5;
        float2 inner_center = inner_min + inner_half;
        float4 inner_radii = max(
            q.corner_radii - float4(max(bw.w, bw.x), max(bw.y, bw.x), max(bw.y, bw.z), max(bw.w, bw.z)),
            float4(0.0, 0.0, 0.0, 0.0)
        );
        float inner_dist = rounded_box_sdf(inp.pixel_pos - inner_center, inner_half, inner_radii);
        float border_factor = saturate(inner_dist + 0.5);

        // Composite border over background (source-over) so translucent borders over opaque
        // fills stay opaque and do not bleed the outer background through rounded corners.
        float3 fill_pm = fill_color.rgb * fill_color.a;
        float3 border_pm = q.border_color.rgb * q.border_color.a;
        float inv_ba = 1.0 - q.border_color.a;
        float3 over_rgb = border_pm + fill_pm * inv_ba;
        float over_a = q.border_color.a + fill_color.a * inv_ba;
        float3 blended_rgb = lerp(fill_pm, over_rgb, border_factor);
        float blended_a = lerp(fill_color.a, over_a, border_factor);
        color = float4(blended_a > 1e-5 ? blended_rgb / blended_a : 0.0, blended_a);
    }

    color.a *= outer_alpha;
    if (color.a <= 1e-4) {
        discard;
    }
    return color;
}
