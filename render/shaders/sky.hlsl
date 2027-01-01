// The sky behind a scene in linear light, with the sun in it.
#include "common.hlsli"

struct VOut {
    float4 clip : SV_Position;
    float2 at : TEXCOORD0;
};

cbuffer Settings : register(b0, space3) {
    float4 ahead;
    float4 right;  // scaled to the edge of the window
    float4 up;
    float4 sun;  // w: its strength
    float4 sky;
    float4 eye;
    float4 backdrop;  // the lowest and highest angle that the picture shows, how bright it is or 0 for none, and how far it is turned
};
Texture2D picture : register(t0, space2);
SamplerState around : register(s0, space2);
cbuffer Lights : register(b1, space3) { Lamps lamps; };

float speck(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float smooth_specks(float2 p) {
    float2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(speck(i), speck(i + float2(1, 0)), f.x), lerp(speck(i + float2(0, 1)), speck(i + 1.0), f.x), f.y);
}
// How thick the clouds are at a place on their layer, from 0 to about 1.
float billows(float2 p, int rounds) {
    float sum = 0.0, k = 0.5;
    for (int o = 0; o < rounds; o++) {
        sum += smooth_specks(p) * k;
        p = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8) * 2.04 + 7.3;
        k *= 0.5;
    }
    return sum;
}

// The sky of an evening with the sun low: deep blue above, rose, then gold where the sun goes down.
float3 evening_sky(float3 c, float3 dir) {
    float h = max(dir.y, 0.0), side = dot(normalize(dir.xz + 1e-5), normalize(sun.xz + 1e-5)) * 0.5 + 0.5, near = saturate(dot(dir, sun.xyz));
    float3 high = float3(0.055, 0.095, 0.26), middle = lerp(float3(0.30, 0.22, 0.42), float3(0.50, 0.19, 0.24), side), low = lerp(float3(0.55, 0.28, 0.33), float3(1.25, 0.38, 0.05), side * side);
    float3 deep = lerp(low, middle, smoothstep(0.0, lerp(0.20, 0.34, side), h));
    deep = lerp(deep, high, smoothstep(0.14, 0.85, h));
    deep += float3(1.0, 0.36, 0.06) * pow(near, 6.0) * 0.40;

    // The first stars, where it is darkest.
    float dark = smoothstep(0.30, 0.75, h) * (1.0 - side * 0.75);
    float3 a = abs(dir), q = a.y > max(a.x, a.z) ? float3(dir.xz / a.y, 1.0) : a.x > a.z ? float3(dir.yz / a.x, 2.0) : float3(dir.xy / a.z, 3.0);
    float2 cell = floor(q.xy * 90.0), in_cell = frac(q.xy * 90.0) - 0.5;
    float pick = speck(cell + q.z * 17.0);
    float2 off = float2(speck(cell + 3.1), speck(cell + 8.7)) - 0.5;
    float star = pick > 0.965 ? smoothstep(0.12, 0.0, length(in_cell - off * 0.7)) * (pick - 0.965) * 28.0 : 0.0;

    // A thin moon across from the sun, lit on the side that looks at it.
    float3 moon = normalize(float3(-sun.x * 0.55, 0.62, -abs(sun.z) - 0.75)), over = normalize(cross(moon, float3(0, 1, 0))), top = cross(over, moon);
    float2 m = float2(dot(dir, over), dot(dir, top)) / 0.026;
    float moonlit = 0.0;
    if (dot(dir, moon) > 0.99) {
        float disc = smoothstep(1.03, 0.97, length(m)), bite = smoothstep(0.95, 1.05, length(m - normalize(float2(dot(-sun.xyz, over), dot(-sun.xyz, top))) * 0.42));
        moonlit = disc * bite;
        star *= 1.0 - disc;
        deep += float3(0.55, 0.62, 0.85) * exp(-length(m) * 0.55) * 0.10;
    }

    // Thin high streaks.
    float2 p = dir.xz / (h + 0.20);
    float2 way = normalize(float2(0.85, 0.5));
    float2 s = float2(dot(p, way) * 0.55, dot(p, float2(-way.y, way.x)) * 3.2);
    float streak = smoothstep(0.42, 0.95, billows(s + billows(p * 1.3, 3) * 1.6, 5)) * smoothstep(0.03, 0.22, h);
    deep = lerp(deep, lerp(float3(0.48, 0.26, 0.40), float3(1.30, 0.45, 0.18), side), streak * 0.60);

    // Banks of cloud below them, bright towards the sun, dark and violet away from it.
    float2 b = dir.xz / (h + 0.10) * 0.62 + float2(3.7, 1.9);
    float thick = billows(b, 6), cover = smoothstep(0.50, 0.66, thick) * smoothstep(0.015, 0.09, h) * (1.0 - smoothstep(0.38, 0.75, h));
    if (cover > 0.0) {
        float lee = billows(b + normalize(sun.xz) * 0.16, 5);
        float edge = saturate((thick - lee) * 4.5 + 0.42), core = smoothstep(0.55, 0.80, thick);
        float3 shade = lerp(float3(0.20, 0.17, 0.30), float3(0.36, 0.20, 0.26), side), bright = lerp(float3(0.70, 0.33, 0.40), float3(1.9, 0.68, 0.18), side * side);
        float3 cloud = lerp(shade, bright, edge * (1.0 - core * 0.45));
        // Thin rims glow when the sun is behind them.
        cloud += float3(1.8, 0.9, 0.35) * pow(near, 10.0) * (1.0 - core);
        deep = lerp(deep, cloud, cover * 0.92);
        star *= 1.0 - cover;
        moonlit *= 1.0 - cover * 0.9;
    }
    star *= 1.0 - streak * 0.7;
    deep += float3(0.85, 0.92, 1.0) * star * dark + float3(1.5, 1.45, 1.3) * moonlit;
    return lerp(c, deep, low_sun(sun.y));
}

float4 fs_main(VOut i) : SV_Target0 {
    float3 dir = normalize(ahead.xyz + right.xyz * i.at.x + up.xyz * i.at.y);
    float3 c = sky_light(dir, to_linear(sky.rgb), sun.w * saturate(sun.y), 0.0);
    if (low_sun(sun.y) > 0.0 && dir.y > -0.05) c = evening_sky(c, dir);
    if (backdrop.z > 0.0) {
        float u = (atan2(dir.x, -dir.z) + backdrop.w) / 6.2831853, v = (backdrop.y - asin(clamp(dir.y, -1.0, 1.0))) / (backdrop.y - backdrop.x);
        // Right overhead and below, its edge goes over into one colour.
        float3 land = to_linear(picture.SampleLevel(around, float2(u, clamp(v, 0.002, 0.998)), 0).rgb);
        float3 even = to_linear(picture.SampleLevel(around, float2(0.5, v < 0.5 ? 0.01 : 0.99), 7).rgb);
        land = lerp(land, even, smoothstep(0.0, 0.5, max(-v, v - 1.0)));
        c = land * backdrop.z + lamp_haze(lamps, eye.xyz, dir, 300.0);
        return float4(c, 1.0);
    }
    float near = saturate(dot(dir, sun.xyz));
    c += sun_color(sun.y) * (pow(near, 64.0) * 0.25 + smoothstep(0.9994, 0.9997, near) * 20.0);
    c += lamp_haze(lamps, eye.xyz, dir, 300.0);
    return float4(c, 1.0);
}
