// Steam, smoke, sparks, dust, drips and fire. The graphics card works out every speck from nothing but the time, so the
// processor only says where they come from. Each lives, dies and begins again somewhere else.
#include "common.hlsli"

cbuffer View : register(b0, space1) { float4x4 camera; float4 eye; };
cbuffer Air : register(b1, space1) {
    float4 at;       // the middle of the box they start in; w: the look, 0 a soft puff, 1 a streak, 2 a flame, 3 a speck
    float4 half_box; // w: seconds
    float4 push;     // metres a second; w: how much of that in any direction
    float4 motion;   // x: metres a second gained upwards each second, y: how quickly air stops them, z: how long they live, w: a number for this place
    float4 size;     // at the start and the end, how long a streak is for its speed, and how solid
    float4 first;    // colour at the start; w: how brightly it shines by itself
    float4 last;     // colour at the end; w: seconds between bursts, or 0 for a steady stream
    float4 more;     // how high the floor is, how much lamps light it, how much it swirls, and 1 to cover what is behind
    float4 around;   // the light from everywhere
    float4 right;    // w: how strongly it fades close to the floor
    float4 up;
};
cbuffer Lights : register(b2, space1) { Lamps lamps; };
[[vk::combinedImageSampler]] Texture2D<float> shade : register(t0, space0);
[[vk::combinedImageSampler]] SamplerComparisonState shade_how : register(s0, space0);
#include "lamps.hlsli"

struct VOut {
    float4 clip : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    nointerpolation float4 how : TEXCOORD2;  // look, a number of its own, age from 0 to 1, whether it covers
};

float hash1(float n) { return frac(sin(n * 12.9898) * 43758.5453); }
float3 hash3(float n) { return float3(hash1(n + 0.31), hash1(n + 17.17), hash1(n + 41.93)); }

VOut vs_main(uint id : SV_VertexID) {
    VOut o = (VOut)0;
    uint corner = id % 6, me = id / 6;
    static const float2 CORNERS[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };
    float2 q = CORNERS[corner];
    float own = hash1(me * 0.731 + motion.w), time = half_box.w, life = motion.z * (0.7 + 0.6 * hash1(me * 1.37 + motion.w + 3.0)), t, turn;
    if (last.w > 0.0) {
        // Bursts come at uneven times.
        turn = floor(time / last.w);
        float begin = turn * last.w + hash1(turn + motion.w) * max(last.w - motion.z * 1.3, 0.0) + own * 0.05;
        t = time - begin;
    } else {
        float beat = time / life + own;
        turn = floor(beat);
        t = (beat - turn) * life;
    }
    float age = t / life;
    o.clip = float4(0, 0, -2, 1);
    if (age < 0.0 || age >= 1.0) return o;
    float n = me * 1.618 + turn * 7.77 + motion.w;
    float3 start = at.xyz + (hash3(n) * 2.0 - 1.0) * half_box.xyz, way = normalize(hash3(n + 5.5) * 2.0 - 1.0 + 1e-4);
    float3 vel = push.xyz * (0.75 + 0.5 * hash1(n + 2.2)) + way * push.w * (0.3 + 0.7 * hash1(n + 9.1));
    float drag = max(motion.y, 0.01), slowed = (1.0 - exp(-drag * t)) / drag;
    float3 p = start + vel * slowed;
    p.y += motion.x * t * t * 0.5 / (1.0 + drag * t * 0.5);
    float3 now = vel * exp(-drag * t) + float3(0, motion.x * t / (1.0 + drag * t * 0.5), 0);
    p += more.z * min(t, 3.0) * float3(sin(time * 0.9 + n * 6.0 + p.y * 1.7), 0.35 * sin(time * 0.7 + n * 4.0), cos(time * 0.8 + n * 5.0 + p.y * 1.3));
    float high = p.y - more.x;
    if (motion.x < 0.0 && high < 0.0) {
        // Falling ones hop once and then lie there.
        p.y = more.x + 0.01 + abs(high) * 0.12 * saturate(1.0 - age * 1.2);
        now.y = abs(now.y) * 0.1;
    }
    float large = lerp(size.x, size.y, sqrt(age)) * (0.7 + 0.6 * hash1(n + 3.3));
    float3 a = right.xyz, b = up.xyz;
    if (at.w > 0.5 && at.w < 1.5) {
        // Streaks point where they fly.
        float3 to = normalize(eye.xyz - p), along = normalize(now + 1e-4);
        a = normalize(cross(along, to) + 1e-4);
        b = along * (1.0 + length(now) * size.z / max(large, 1e-3));
    } else if (at.w < 0.5) {
        float s, c;
        sincos(hash1(n + 8.8) * 6.283 + (own - 0.5) * t * 0.8, s, c);
        float3 k = a * c + b * s;
        b = b * c - a * s;
        a = k;
    }
    float3 world = p + (a * q.x + b * q.y) * large;
    float away = length(p - eye.xyz);
    float solid = size.w * smoothstep(0.0, at.w < 0.5 ? 0.18 : 0.04, age) * (1.0 - smoothstep(0.45, 1.0, age));
    // They thin out where they would cut through the floor or the eye.
    if (right.w > 0.0) solid *= smoothstep(0.0, right.w * large, p.y - more.x + large * 0.25);
    solid *= smoothstep(0.15, 0.6 + large, away);
    float3 color = lerp(first.rgb, last.rgb, age), light = first.w;
    if (more.y > 0.0) {
        light += around.rgb;
        for (int i = 0; i < (int)lamps.count.x; i++) {
            float4 l = lamps.at[i * 4];
            float3 to = lamp_near(i, p) - p;
            float far2 = dot(to, to), k = saturate(1.0 - far2 * far2 / (l.w * l.w * l.w * l.w));
            // A puff is as large as it is: a lamp beside it lights one side of it, never all of it as if it were at one place.
            k = k * k / (far2 + 0.25 + (at.w < 0.5 ? 0.6 + large * large * 2.0 : 0.0));
            if (k > 0.001) light += lamps.at[i * 4 + 1].rgb * (k * more.y * lamp_open(i, p, normalize(to) * 0.05));
        }
    }
    // Steam and smoke are lit by lamps but never look like one: bright light on them levels off.
    if (at.w < 0.5 && first.w <= 0.0) light /= 1.0 + max(light.r, max(light.g, light.b)) * 0.55;
    o.clip = mul(camera, float4(world, 1.0));
    o.uv = q;
    o.color = float4(color * light, solid);
    o.how = float4(at.w, hash1(n + 6.6) * 50.0, age, more.w);
    return o;
}

float hash2(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float hills(float2 p) {
    float2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash2(i), hash2(i + float2(1, 0)), f.x), lerp(hash2(i + float2(0, 1)), hash2(i + float2(1, 1)), f.x), f.y);
}

float4 fs_main(VOut i) : SV_Target0 {
    float r = dot(i.uv, i.uv), a;
    if (r >= 1.0) discard;
    float look = i.how.x, age = i.how.z;
    if (look < 0.5) {
        float n = hills(i.uv * 1.6 + i.how.y) * 0.65 + hills(i.uv * 4.1 + i.how.y * 1.7) * 0.35;
        a = (1.0 - r) * (1.0 - r) * smoothstep(0.15 + age * 0.35, 0.75 + age * 0.2, n + 0.25 * (1.0 - r));
    } else if (look < 1.5) a = (1.0 - abs(i.uv.x)) * (1.0 - i.uv.y * i.uv.y);
    else if (look < 2.5) {
        // Tongues that lick upwards and tear off.
        float2 p = float2(i.uv.x * (1.25 + 0.5 * i.uv.y), i.uv.y);
        float n = hills(p * float2(2.4, 1.5) + float2(i.how.y, i.how.y - age * 3.5)) * 0.7 + hills(p * float2(5.5, 3.2) + float2(i.how.y, -age * 7.0)) * 0.3;
        a = saturate((1.0 - length(p)) * 1.9 - (1.0 - n) * 1.05);
        a *= a * 2.2;
    } else a = (1.0 - r) * (1.0 - r);
    a *= i.color.a;
    return float4(i.color.rgb * a, saturate(a) * i.how.w);
}
