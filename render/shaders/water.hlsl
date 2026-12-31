// Standing water: small waves, rings round whatever moves in it, foam at its edges, and darker the deeper one looks.
// With RAYS it mirrors the room.
#include "common.hlsli"

cbuffer View : register(b0, space1) { float4x4 camera; float4 eye; };
#define POOL float4 mid; float4 wide; float4 tint; float4 more; float4 movers[8];
// mid: the middle of its surface; w: how deep. wide: half its width and depth, how rough it is, seconds. tint: colour; w: how many
// metres one sees through it. more: how many move in it. movers: where, how large, and how fast.
cbuffer PoolV : register(b1, space1) { float4 v_mid; float4 v_wide; };

struct VOut { float4 clip : SV_Position; float3 world : TEXCOORD0; };

VOut vs_main(uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { float2(-1, -1), float2(1, 1), float2(1, -1), float2(-1, -1), float2(-1, 1), float2(1, 1) };
    VOut o;
    float2 q = CORNERS[id];
    o.world = float3(v_mid.x + q.x * v_wide.x, v_mid.y, v_mid.z + q.y * v_wide.y);
    o.clip = mul(camera, float4(o.world, 1.0));
    return o;
}

#include "light.hlsli"
cbuffer Pool : register(b1, space3) { POOL };
cbuffer Lights : register(b2, space3) { Lamps lamps; };
[[vk::combinedImageSampler]] Texture2D<float> shade : register(t0, space2);
[[vk::combinedImageSampler]] SamplerComparisonState shade_how : register(s0, space2);
#ifdef RAYS
[[vk::combinedImageSampler]] Texture2DArray<float4> thumbs : register(t1, space2);
[[vk::combinedImageSampler]] SamplerState thumbs_how : register(s1, space2);
#define LIST_AT t2
#define WORLD_AT t3
#endif
#include "lamps.hlsli"
#include "wet.hlsli"
#ifdef RAYS
#include "rays.hlsli"
#endif

float2 waves(float2 p, float time) {
    // The slope of a few layers of soft hills that drift past each other.
    float2 slope = 0.0;
    float strong = 1.0, fine = 1.1;
    for (int k = 0; k < 4; k++) {
        float2 q = p * fine + float2(time * (0.21 + 0.09 * k), time * (k & 1 ? -0.17 : 0.13)) + k * 13.7;
        float h = wet_hills(q);
        slope += float2(wet_hills(q + float2(0.05, 0)) - h, wet_hills(q + float2(0, 0.05)) - h) * (20.0 * strong * fine);
        strong *= 0.42;
        fine *= 2.3;
    }
    return slope;
}

float4 fs_main(VOut i) : SV_Target0 {
#ifdef RAYS
    begin_rays();
#endif
    float3 v = normalize(from.xyz - i.world);
    float away = length(from.xyz - i.world), time = wide.w;
    float2 slope = waves(i.world.xz, time) * 0.030 * wide.z * saturate(1.3 - away / 45.0);
    float churn = 0.0;
    for (int m = 0; m < (int)more.x; m++) {
        float2 d = i.world.xz - movers[m].xy;
        float far = length(d), edge = max(far - movers[m].z, 0.0), force = movers[m].w * exp(-edge * 1.15);
        slope += d / max(far, 0.01) * sin(edge * 11.0 - time * 9.0) * 0.16 * force;
        churn += force * exp(-edge * 5.0);
    }
    // Rain makes its rings here too.
    float2 wet = wet_at(float3(i.world.x, i.world.y, i.world.z));
    if (wet.y > 0.01) slope += rain_rings(i.world.xz, lamps.wet[0].y) * 0.16 * wet.y * saturate(1.0 - away / 22.0);
    float3 n = normalize(float3(-slope.x, 1.0, -slope.y));
    float nv = max(dot(n, v), 0.02), fresnel = 0.02 + 0.98 * pow(1.0 - nv, 5.0);
    float3 air = to_linear(sky.rgb);
    float bounce = power.x * saturate(sun.y);
    float3 dir = reflect(-v, n);
    dir.y = max(dir.y, 0.02);
    dir = normalize(dir);
#ifdef RAYS
    float3 mirrored = seen_along(i.world + float3(0, 0.004, 0), dir, air, bounce);
#else
    float3 mirrored = sky_light(dir, air, bounce, 0.0) * bounced.w;
#endif
    // How much of the floor still shows. The light bends at the surface, so one looks down steeper.
    float path = mid.w / max(sqrt(1.0 - (1.0 - v.y * v.y) / 1.77), 0.2), hidden = 1.0 - exp(-path / max(tint.w, 0.02) * 1.6);
    float3 lit = sky_light(float3(0, 0.6, 0), air, bounce, 0.0) * bounced.w + lamp_light(i.world, float3(0, 1, 0), 0.3);
    // Foam gathers at walls and round what moves.
    float2 side = wide.xy - abs(i.world.xz - mid.xz);
    float rim = min(side.x, side.y), bubbles = wet_hills(i.world.xz * 7.0 + time * 0.10) * 0.6 + wet_hills(i.world.xz * 19.0 - time * 0.14) * 0.4;
    float foam = smoothstep(0.50, 0.78, bubbles + 0.42 * exp(-rim * 7.0) + 0.5 * saturate(churn) - 0.16) * saturate(exp(-rim * 5.0) + churn) * saturate(wide.z * 2.0) * 0.7;
    float3 below = to_linear(tint.rgb) * lit;
    // Only the shine of lamps: nothing of their light stays on the surface itself.
    float3 shine = lamp_shine(i.world, float3(0, 1, 0), n, v, (float3)0.0, 0.0, 0.10, 0.0);
    float3 h = normalize(sun.xyz + v);
    shine += sun_color(sun.y) * power.x * pow(saturate(dot(n, h)), 700.0) * 14.0 * fresnel * saturate(sun.y * 6.0);
    float cover = 1.0 - (1.0 - hidden) * (1.0 - fresnel);
    float3 color = below * hidden * (1.0 - fresnel) + mirrored * fresnel + shine;
    color = lerp(color, 0.55 * lit, foam);
    cover = lerp(cover, 1.0, foam);
    color += lamp_haze_here(from.xyz, -v, away, i.clip.xy) * cover;
    return float4(color, cover);
}
