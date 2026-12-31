// The last step of 3D: turns the frame into what a screen can show. Also paints the sky.
#include "common.hlsli"

struct VOut {
    float4 clip : SV_Position;
    float2 at : TEXCOORD0;  // -1 to 1 across and up
};

// One triangle that covers the whole window.
VOut vs_main(uint n : SV_VertexID) {
    VOut o;
    o.at = float2(n == 1 ? 3.0 : -1.0, n == 2 ? 3.0 : -1.0);
    o.clip = float4(o.at, 0.0, 1.0);
    return o;
}

[[vk::combinedImageSampler]] Texture2D<float4> frame : register(t0, space2);
[[vk::combinedImageSampler]] SamplerState frame_how : register(s0, space2);

cbuffer Settings : register(b0, space3) {
    float4 film;  // x: 1 for linear light, y: exposure, zw: the size of a window pixel
};

// Bright light is squeezed while mixing, so that one very bright dot does not swallow its neighbours.
float3 squeeze(float3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }
float3 release(float3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 0.002); }
float light_of(float3 c) { return dot(c, float3(0.3, 0.59, 0.11)); }

// Makes a small picture larger without blurring it, in the manner of AMD's FSR 1: it finds which way edges
// run, and mixes the twelve pixels around along the edge rather than across it.
float3 enlarge(float2 uv, float2 size) {
    float2 p = uv * size - 0.5, base = floor(p), f = p - base;
    static const int2 WHERE[12] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1), int2(0, -1), int2(1, -1), int2(-1, 0), int2(2, 0), int2(-1, 1), int2(2, 1), int2(0, 2), int2(1, 2) };
    float3 c[12];
    float l[12];
    for (int i = 0; i < 12; i++) {
        c[i] = squeeze(max(frame.Load(int3(clamp((int2)base + WHERE[i], int2(0, 0), (int2)size - 1), 0)).rgb * film.y, 0.0));
        l[i] = light_of(c[i]);
    }
    // Each of the four pixels in the middle, with its left, right, upper and lower neighbour.
    static const int4 NEAR[4] = { int4(6, 1, 4, 2), int4(0, 7, 5, 3), int4(8, 3, 0, 10), int4(2, 9, 1, 11) };
    float4 part = float4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    float2 way = 0.0;
    float edge = 0.0;
    for (int k = 0; k < 4; k++) {
        float left = l[NEAR[k].x], right = l[NEAR[k].y], up = l[NEAR[k].z], down = l[NEAR[k].w], here = l[k];
        float2 d = float2(right - left, down - up);
        float2 most = max(float2(max(abs(right - here), abs(here - left)), max(abs(down - here), abs(here - up))), 1e-5);
        float2 e = saturate(abs(d) / most);
        way += d * part[k];
        edge += dot(e * e, float2(1.0, 1.0)) * part[k];
    }
    float long2 = dot(way, way);
    way = long2 < 1e-8 ? float2(1.0, 0.0) : way * rsqrt(long2);
    edge = edge * 0.5;
    edge *= edge;
    float stretch = 1.0 / max(abs(way.x), abs(way.y));
    float2 shape = float2(1.0 + (stretch - 1.0) * edge, 1.0 - 0.5 * edge);
    float lobe = 0.5 - 0.29 * edge, end = 1.0 / lobe, all = 0.0;
    float3 sum = 0.0;
    for (int j = 0; j < 12; j++) {
        float2 o = (float2)WHERE[j] - f;
        float2 v = float2(dot(o, way), dot(o, float2(-way.y, way.x))) * shape;
        float d2 = min(dot(v, v), end), x = 0.4 * d2 - 1.0, y = lobe * d2 - 1.0;
        float w = (1.5625 * x * x - 0.5625) * y * y;
        sum += c[j] * w;
        all += w;
    }
    // Never brighter or darker than the pixels right beside it.
    return release(clamp(sum / all, min(min(c[0], c[1]), min(c[2], c[3])), max(max(c[0], c[1]), max(c[2], c[3]))));
}

float4 fs_main(VOut i) : SV_Target0 {
    float2 uv = i.clip.xy * film.zw, size;
    frame.GetDimensions(size.x, size.y);
    bool small = film.x > 0.5 && size.x * film.z < 0.995;
    float3 c = small ? enlarge(uv, size) : frame.SampleLevel(frame_how, uv, 0).rgb;
    if (film.x < 0.5) return float4(c, 1.0);
    if (!small) c = max(c * film.y, 0.0);
    // Bright light bends smoothly towards white, as on film.
    c = saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14));
    // A trace of noise hides bands in smooth skies.
    float noise = frac(52.9829189 * frac(dot(i.clip.xy, float2(0.06711056, 0.00583715)))) - 0.5;
    return float4(to_screen(c) + noise / 255.0, 1.0);
}
