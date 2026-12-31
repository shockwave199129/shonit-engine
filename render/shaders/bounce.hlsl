// Light that bounces between dull surfaces, for cards with ray tracing hardware. It works at half the size,
// from a guide that lit.hlsl draws first: which way each surface faces, how far away it is and what it is.
// A few rays leave each surface in all directions. What they find is mixed with the frames before, and then
// smoothed, but never across an edge.
#include "common.hlsli"
#include "light.hlsli"

struct VOut {
    float4 clip : SV_Position;
    float2 at : TEXCOORD0;  // -1 to 1 across and up
};

struct Both {
    float4 light : SV_Target0;  // rgb: the light that bounces, a: how many frames it is made of
    float4 sun : SV_Target1;    // x: how much of the sun can be seen, y: the same squared, z: how much x varies.
                                // From fs_trace w also holds how many frames, and what the shadow picture says as a fraction.
};

#ifdef HARD
[[vk::combinedImageSampler]] Texture2D<float4> guide : register(t0, space2);
[[vk::combinedImageSampler]] SamplerState guide_how : register(s0, space2);
[[vk::combinedImageSampler]] Texture2D<float4> old_guide : register(t1, space2);
[[vk::combinedImageSampler]] SamplerState old_guide_how : register(s1, space2);
[[vk::combinedImageSampler]] Texture2D<float4> old_light : register(t2, space2);
[[vk::combinedImageSampler]] SamplerState old_light_how : register(s2, space2);
[[vk::combinedImageSampler]] Texture2DArray<float4> thumbs : register(t3, space2);
[[vk::combinedImageSampler]] SamplerState thumbs_how : register(s3, space2);
[[vk::combinedImageSampler]] Texture2D<float4> old_sun : register(t4, space2);
[[vk::combinedImageSampler]] SamplerState old_sun_how : register(s4, space2);
[[vk::combinedImageSampler]] Texture2D<float> shade : register(t5, space2);
[[vk::combinedImageSampler]] SamplerComparisonState shade_how : register(s5, space2);

cbuffer Look : register(b1, space3) {
    float4 ahead;       // w: a number that is different in every frame
    float4 right;       // w: rays for each pixel
    float4 up;          // w: 1 when there is no frame before this one
    float4x4 old_camera;
    float4 old_eye;
};
cbuffer Lights : register(b2, space3) { Lamps lamps; };
#include "lamps.hlsli"

#define LIST_AT t6
#define WORLD_AT t7
#include "rays.hlsli"

uint scramble(uint v) {
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    return (v >> 22u) ^ v;
}
float next(inout uint seed) {
    seed = scramble(seed);
    return (seed >> 8) / 16777216.0;
}

// The light that arrives from one direction, from the sky or from what stands in the way.
float3 arriving(float3 o, float3 dir, float3 air, float power_up) {
    Hit h;
    if (!trace(o, dir, 60.0, false, h)) return sky_light(dir, air, power_up, 0.3) * bounced.w;
    float4 a = item(h.thing), b = item(h.thing + 1), c = item(h.thing + 2);
    float4 info = item(h.thing + 3), paint = item(h.thing + 4);
    float4 d0 = item(h.tri + 3), d1 = item(h.tri + 4), d2 = item(h.tri + 5), d3 = item(h.tri + 6);
    float w = 1.0 - h.at.x - h.at.y;
    float3 n = d0.xyz * w + d1.xyz * h.at.x + d2.xyz * h.at.y;
    n = normalize(a.xyz * n.x + b.xyz * n.y + c.xyz * n.z);
    if (dot(n, dir) > 0.0) n = -n;
    float2 uv = float2(d0.w, d1.w) * w + float2(d2.w, d3.x) * h.at.x + d3.yz * h.at.y;
    uint tint = tail(h.tri + 6);
    float3 color = paint.rgb * float3(tint & 255, tint >> 8 & 255, tint >> 16 & 255) / 255.0;
    if (info.y > 0.5) color *= thumbs.SampleLevel(thumbs_how, float3(uv, info.y - 1.0), 4.0).rgb;
    if (info.w > 0.5) color = to_linear(color);
    float3 at = o + dir * h.t + n * (0.004 + h.t * 0.0005);
    float nl = saturate(dot(n, sun.xyz)), lit = 0.0;
    if (nl > 0.0) {
        Hit s;
        if (!trace(at, sun.xyz, SUN_FAR, true, s)) lit = 1.0;
    }
    // Light that bounced more than once is only estimated.
    float3 around = lerp(sky_light(float3(0, -1, 0), air, power_up, 0.0), sky_light(float3(0, 0.6, 0), air, power_up, 0.0), n.y * 0.5 + 0.5) * bounced.w;
    return color * (nl * lit * power.x * sun_color(sun.y) * 1.4 + around * 0.8 + lamp_light(at, n, 0.1));
}

// What the shadow picture says. It is rough, but it has no grain, so a change in it means that something moved.
float shadow_says(float3 at, float3 n) {
    float3 p = mul(sun_view, float4(at + n * power.w * 3.0, 1.0)).xyz;
    if (max(abs(p.x), abs(p.y)) > 0.97 || p.z >= 1.0) return 1.0;
    float2 uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    float sum = 0.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) sum += shade.SampleCmpLevelZero(shade_how, (uv + float2(x, y) * power.z * 2.0) * SUN_PART, p.z - 0.0004);
    return sum / 9.0;
}

Both fs_trace(VOut i) {
    Both o = (Both)0;
    begin_rays();
    float4 g = guide.Load(int3((int2)i.clip.xy, 0));
    if (g.w < 0.5) return o;
    float3 n = open_normal(g.xy), dir = normalize(ahead.xyz + right.xyz * i.at.x + up.xyz * i.at.y), at = from.xyz + dir * g.z;
    // Rays know only a rough copy of what bends, so they start further away from it.
    bool bends = g.w > 1.5;
    float3 start = at + n * (bends ? 0.07 : 0.006 + g.z * 0.002);
    float3 a, b, air = to_linear(sky.rgb), sum = 0.0;
    sides_of(n, a, b);
    float power_up = power.x * saturate(sun.y);
    uint seed = scramble((uint)i.clip.x + scramble((uint)i.clip.y + scramble((uint)ahead.w)));
    int count = max((int)right.w, 1);
    float turn = next(seed), lift = next(seed);
    for (int k = 0; k < count; k++) {
        // Spread evenly, and each frame elsewhere. Rays along the surface matter less, so there are fewer.
        float r = frac(lift + k * 0.6180340), s, c;
        sincos((turn + (float)k / count) * 6.2831853, s, c);
        float3 d = (a * c + b * s) * sqrt(r) + n * sqrt(max(1.0 - r, 0.0004));
        sum += min(arriving(start, normalize(d), air, power_up), 4.0);
    }
    float3 light = sum / count;

    // The sun, by a few rays to different places on it.
    float see = 0.0;
    if (dot(n, sun.xyz) > 0.0) {
        float3 sa, sb;
        sides_of(sun.xyz, sa, sb);
        float around_sun = next(seed) * 6.2831853, part = next(seed);
        for (int m = 0; m < 4; m++) {
            float s, c, r = sqrt((m + part) / 4.0) * rays.y;
            sincos(around_sun + m * 2.3999632, s, c);
            Hit h;
            if (!trace(start, normalize(sun.xyz + (sa * c + sb * s) * r), SUN_FAR, true, h)) see += 0.25;
        }
    }

    // Where this place was in the frame before, unless something else was there.
    float4 p = mul(old_camera, float4(at, 1.0));
    float2 uv = float2(p.x / p.w * 0.5 + 0.5, 0.5 - p.y / p.w * 0.5), size;
    old_guide.GetDimensions(size.x, size.y);
    float4 old = 0.0;
    float2 before = 0.0;
    float says = shadow_says(at, n), said = 0.0, sun_frames = 0.0;
    if (up.w < 0.5 && p.w > 0.0 && all(uv > 0.0) && all(uv < 1.0)) {
        float2 q = uv * size - 0.5, base = floor(q), f = q - base;
        float was = length(at - old_eye.xyz), total = 0.0;
        for (int t = 0; t < 4; t++) {
            int2 o = int2(t & 1, t >> 1);
            int3 spot = int3(clamp((int2)base + o, int2(0, 0), (int2)size - 1), 0);
            float4 gg = old_guide.Load(spot);
            if (gg.w < 0.5 || abs(gg.z - was) > 0.02 * was + 0.03 || dot(open_normal(gg.xy), n) < 0.85) continue;
            float w = (o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 0.0001;
            old += old_light.Load(spot) * w;
            float4 os = old_sun.Load(spot);
            before += os.xy * w;
            sun_frames += floor(os.w) * w;
            said += frac(os.w) / 0.9 * w;
            total += w;
        }
        old = total > 0.01 ? old / total : 0.0;
        total = max(total, 0.01);
        before /= total;
        sun_frames /= total;
        said /= total;
    }
    // Things that move forget sooner.
    float frames = min(old.a + 1.0, bends ? 10.0 : 40.0);
    o.light = float4(lerp(old.rgb, light, 1.0 / frames), frames);
    // Shadows move, so they are made of fewer frames. The mean and the mean square tell how much it varies.
    // Where one has just moved, what came before no longer counts.
    sun_frames = clamp(round(sun_frames * (1.0 - saturate(abs(says - said) * 5.0 - 0.1))) + 1.0, 1.0, min(frames, 8.0));
    float2 mean = lerp(before, float2(see, see * see), 1.0 / sun_frames);
    float varies = max(mean.y - mean.x * mean.x, 0.0);
    // With hardly any frames to go by, assume the worst that so few rays can do.
    if (sun_frames < 4.0) varies = max(varies, 0.06);
    o.sun = float4(mean, varies, sun_frames + says * 0.9);
    return o;
}
#else
[[vk::combinedImageSampler]] Texture2D<float4> light : register(t0, space2);
[[vk::combinedImageSampler]] SamplerState light_how : register(s0, space2);
[[vk::combinedImageSampler]] Texture2D<float4> guide : register(t1, space2);
[[vk::combinedImageSampler]] SamplerState guide_how : register(s1, space2);
[[vk::combinedImageSampler]] Texture2D<float4> seen_sun : register(t2, space2);
[[vk::combinedImageSampler]] SamplerState seen_sun_how : register(s2, space2);
cbuffer Look : register(b1, space3) {
    float4 ahead;  // w: how far apart to look
    float4 right, up;
};

Both fs_blur(VOut i) {
    Both o = (Both)0;
    int2 here = (int2)i.clip.xy;
    float4 g = guide.Load(int3(here, 0)), c = light.Load(int3(here, 0));
    if (g.w < 0.5) return o;
    float2 size;
    guide.GetDimensions(size.x, size.y);
    float3 n = open_normal(g.xy), at = normalize(ahead.xyz + right.xyz * i.at.x + up.xyz * i.at.y) * g.z;
    // Light that is made of many frames is smooth already.
    float reach = ahead.w * (c.a < 8.0 ? 1.5 : 1.0);
    float3 sum = c.rgb;
    float total = 1.0;
    // The sun is smoothed as far as chance explains the difference between neighbours, and no further, so
    // sharp shadows stay sharp. How much it varies is itself uncertain, so it is taken from a few pixels.
    float3 s0 = seen_sun.Load(int3(here, 0)).xyz;
    float varies = s0.z * 0.4;
    for (int k = 0; k < 4; k++) varies += seen_sun.Load(int3(clamp(here + int2((k & 1) * 2 - 1, (k >> 1) * 2 - 1), int2(0, 0), (int2)size - 1), 0)).z * 0.15;
    float chance = 1.0 / (3.0 * sqrt(varies) + 0.02), sun_total = 1.0;
    float2 sun_sum = s0.xz;
    for (int y = -2; y <= 2; y++) {
        for (int x = -2; x <= 2; x++) {
            if (x == 0 && y == 0) continue;
            int2 there = here + (int2)round(float2(x, y) * reach);
            if (any(there < 0) || any(there >= (int2)size)) continue;
            float4 gg = guide.Load(int3(there, 0));
            if (gg.w < 0.5) continue;
            float2 ndc = (there + 0.5) / size * float2(2.0, -2.0) + float2(-1.0, 1.0);
            float3 where = normalize(ahead.xyz + right.xyz * ndc.x + up.xyz * ndc.y) * gg.z;
            // Only what lies in the same plane and faces the same way.
            float w = exp(-abs(dot(where - at, n)) * 40.0 / (1.0 + g.z * 0.15)) * pow(saturate(dot(open_normal(gg.xy), n)), 16.0) * exp(-(x * x + y * y) * 0.35);
            sum += light.Load(int3(there, 0)).rgb * w;
            total += w;
            float3 s = seen_sun.Load(int3(there, 0)).xyz;
            w *= exp(-abs(s.x - s0.x) * chance);
            sun_sum += float2(s.x * w, s.z * w * w);
            sun_total += w;
        }
    }
    o.light = float4(sum / total, c.a);
    // A mean of many varies less than each of them.
    o.sun = float4(sun_sum.x / sun_total, 0.0, sun_sum.y / (sun_total * sun_total), 0.0);
    return o;
}
#endif
