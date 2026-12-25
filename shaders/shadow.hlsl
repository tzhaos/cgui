#include "globals.hlsli"

struct GpuShadow {
    float4 bounds;       // x, y, width, height
    float4 corner_radii; // tl, tr, br, bl
    float4 color;        // rgba
    float4 mask_bounds;  // x, y, width, height
    float4 mask_radii;   // tl, tr, br, bl
    float4 params;       // x: blur_radius, yzw: unused
};

StructuredBuffer<GpuShadow> shadows : register(t0);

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

// Fast polynomial approximation of error function erf(x) (Abramowitz & Stegun / Evan Wallace).
float2 erf_approx(float2 x) {
    float2 s = sign(x);
    float2 a = abs(x);
    float2 x2 = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    float2 x4 = x2 * x2;
    return s - s / (x4 * x4);
}

// Analytic 1D Gaussian integral of rounded box profile along X for a given Y offset.
float blur_along_x(float x, float y, float sigma, float corner, float2 half_size) {
    float delta = min(half_size.y - corner - abs(y), 0.0);
    float curved = half_size.x - corner + sqrt(max(0.0, corner * corner - delta * delta));
    float2 integral = 0.5 + 0.5 * erf_approx((x + float2(-curved, curved)) * (sqrt(0.5) / sigma));
    return integral.y - integral.x;
}

VsOut vs_main(uint vertex_id : SV_VertexID, uint instance_id : SV_InstanceID) {
    instance_id += globals.base_index;
    GpuShadow s = shadows[instance_id];
    float2 unit = kQuadCorners[vertex_id];
    float margin = 3.0 * max(s.params.x, 1.0);

    float2 min_pt = s.bounds.xy - float2(margin, margin);
    float2 max_pt = s.bounds.xy + s.bounds.zw + float2(margin, margin);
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
    GpuShadow s = shadows[inp.instance_id];

    // Rounded ContentMask clipping with 1px analytic antialiasing.
    float2 mask_half = s.mask_bounds.zw * 0.5;
    float2 mask_center = s.mask_bounds.xy + mask_half;
    float mask_dist = rounded_box_sdf(inp.pixel_pos - mask_center, mask_half, s.mask_radii);
    float mask_alpha = saturate(0.5 - mask_dist);
    if (mask_alpha <= 0.0) {
        discard;
    }

    float2 half_size = s.bounds.zw * 0.5;
    float2 center = s.bounds.xy + half_size;
    float2 p = inp.pixel_pos - center;

    float sigma = max(s.params.x * 0.5, 0.5);
    float corner = min(pick_corner_radius(p, s.corner_radii), min(half_size.x, half_size.y));

    // Integrate vertically over [-3*sigma, +3*sigma] using 4-tap midpoint quadrature (matches GPUI).
    float low = p.y - half_size.y;
    float high = p.y + half_size.y;
    float start = clamp(-3.0 * sigma, low, high);
    float end = clamp(3.0 * sigma, low, high);

    float step = (end - start) / 4.0;
    float y = start + step * 0.5;
    float alpha = 0.0;
    const float inv_sqrt_2pi = 0.39894228;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        float weight = exp(-0.5 * (y / sigma) * (y / sigma)) * (inv_sqrt_2pi / sigma);
        alpha += blur_along_x(p.x, p.y - y, sigma, corner, half_size) * weight * step;
        y += step;
    }

    float4 color = s.color;
    color.a *= saturate(alpha) * mask_alpha;
    if (color.a <= 1e-4) {
        discard;
    }
    return color;
}
