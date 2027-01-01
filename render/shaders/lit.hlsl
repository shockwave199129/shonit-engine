// 3D things. "Simple" materials are a texture and a tint with soft shading. "Real" ones, from model
// files, follow how light behaves on metal, stone and so on. With RAYS defined, shadows and mirrors are
// traced instead of coming from the shadow picture and the sky.
#include "common.hlsli"

cbuffer View : register(b0, space1) {
    float4x4 camera;
    float4 eye;
};
cbuffer Skeleton : register(b1, space1) {
    float4 first_bone;  // x: where this character's bones start
};
// Three rows for each bone.
ByteAddressBuffer bones : register(t0, space0);

struct VIn {
    float3 pos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 color : TEXCOORD3;
    // One set for each copy drawn: the four columns that place it, and its tint.
    float4 x_axis : TEXCOORD4;
    float4 y_axis : TEXCOORD5;
    float4 z_axis : TEXCOORD6;
    float4 origin : TEXCOORD7;
    float4 tint : TEXCOORD8;
};
struct Bent {
    float4 joints : TEXCOORD9;
    float4 weights : TEXCOORD10;
};

struct VOut {
    // Exactly the same as in shadow.hlsl, which fills in the depth first when rays are on.
    precise float4 clip : SV_Position;
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 tint : TEXCOORD2;
    float3 world : TEXCOORD3;
};

VOut place(VIn v) {
    VOut o;
    precise float4 world = v.x_axis * v.pos.x + v.y_axis * v.pos.y + v.z_axis * v.pos.z + v.origin;
    o.clip = mul(camera, world);
    // Stays at right angles to the surface even when a mesh is stretched more one way than another.
    o.normal = cross(v.y_axis.xyz, v.z_axis.xyz) * v.normal.x
             + cross(v.z_axis.xyz, v.x_axis.xyz) * v.normal.y
             + cross(v.x_axis.xyz, v.y_axis.xyz) * v.normal.z;
    o.uv = v.uv;
    o.tint = float4(v.tint.rgb * v.color, v.tint.a);
    o.world = world.xyz;
    return o;
}

VOut vs_main(VIn v) { return place(v); }

VOut vs_bent(VIn v, Bent b) {
    precise float4 rows[3] = { (float4)0, (float4)0, (float4)0 };
    for (int i = 0; i < 4; i++) {
        uint at = (uint)(first_bone.x + b.joints[i]) * 3;
        for (int r = 0; r < 3; r++) rows[r] += asfloat(bones.Load4((at + r) * 16)) * b.weights[i];
    }
    float4 p = float4(v.pos, 1.0);
    precise float3 to = float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
    v.pos = to;
    v.normal = float3(dot(rows[0].xyz, v.normal), dot(rows[1].xyz, v.normal), dot(rows[2].xyz, v.normal));
    return place(v);
}

[[vk::combinedImageSampler]] Texture2D<float4> picture : register(t0, space2);
[[vk::combinedImageSampler]] SamplerState picture_how : register(s0, space2);
[[vk::combinedImageSampler]] Texture2D<float4> bumps : register(t1, space2);
[[vk::combinedImageSampler]] SamplerState bumps_how : register(s1, space2);
[[vk::combinedImageSampler]] Texture2D<float4> finish : register(t2, space2);
[[vk::combinedImageSampler]] SamplerState finish_how : register(s2, space2);
[[vk::combinedImageSampler]] Texture2D<float> shade : register(t3, space2);
[[vk::combinedImageSampler]] SamplerComparisonState shade_how : register(s3, space2);

#ifdef RAYS
// Small copies of the colour pictures, for what is seen in mirrors.
[[vk::combinedImageSampler]] Texture2DArray<float4> thumbs : register(t4, space2);
[[vk::combinedImageSampler]] SamplerState thumbs_how : register(s4, space2);
#endif
#ifdef HARD
// From bounce.hlsl.
[[vk::combinedImageSampler]] Texture2D<float4> bounce : register(t5, space2);
[[vk::combinedImageSampler]] SamplerState bounce_how : register(s5, space2);
[[vk::combinedImageSampler]] Texture2D<float4> guide : register(t6, space2);
[[vk::combinedImageSampler]] SamplerState guide_how : register(s6, space2);
[[vk::combinedImageSampler]] Texture2D<float4> smooth_sun : register(t7, space2);
[[vk::combinedImageSampler]] SamplerState smooth_sun_how : register(s7, space2);
#define LIST_AT t8
#define WORLD_AT t9
#else
#define LIST_AT t5
#endif

#include "light.hlsli"
cbuffer Material : register(b1, space3) {
    float4 base;
    float4 nums;  // metal, roughness, bump strength, see-through cutoff
    float4 kind;  // x: 0 simple, 1 real, 2 real and moved by bones; y: 1 when a real one's colours are as on screen; z: above 0 for things
                  // that shine by themselves; w: 1 when the surface picture also holds skin (red) and hair (alpha), 2 for
                  // leaves, which the sun shines through; 3 for hills and the like, 4 for both
    float4 lay;   // x: above 0, one copy of the pictures covers that many metres of the world
};

cbuffer Lights : register(b2, space3) { Lamps lamps; };
#include "lamps.hlsli"
#include "wet.hlsli"

#ifdef RAYS
#include "rays.hlsli"
#endif

float shadow_at(float3 world, float3 normal) {
    if (power.y < 0.5) return 1.0;
    // Looking up from just above the surface stops it from shading itself.
    float slope = 1.0 - saturate(dot(normal, sun.xyz));
    float3 p = mul(sun_view, float4(world + normal * power.w * (1.0 + 2.0 * slope), 1.0)).xyz;
    float2 uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    float2 edge = abs(p.xy);
    float inside = saturate((1.0 - max(edge.x, edge.y)) * 12.0);
    if (inside <= 0.0 || p.z >= 1.0) return 1.0;
    float lit = 0.0;
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++)
            lit += shade.SampleCmpLevelZero(shade_how, (uv + float2(x, y) * power.z) * SUN_PART, p.z - 0.0002);
    return lerp(1.0, lit / 25.0, inside);
}

#ifdef RAYS
// Looks round a point in the shadow picture: 1 where the sun surely shines, 0 where it surely does not, and
// in between near the edge of a shadow, where only rays tell exactly. Below 0 is outside the picture.
float shadow_guess(float3 world, float3 normal, float2 pixel) {
    float slope = 1.0 - saturate(dot(normal, sun.xyz));
    float3 p = mul(sun_view, float4(world + normal * power.w * (1.5 + 2.5 * slope), 1.0)).xyz;
    float2 uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5), edge = abs(p.xy);
    if (max(edge.x, edge.y) > 0.97 || p.z >= 1.0 || p.z <= 0.0) return -1.0;
    // The surface itself rises and falls from one place in the picture to the next.
    float2 rise = float2(dot(normal, sun_view[0].xyz), -dot(normal, sun_view[1].xyz)) / length(sun_view[0].xyz);
    rise *= power.w * length(sun_view[2].xyz) / max(dot(normal, sun.xyz), 0.06);
    float sum = 0.0, z = p.z - 0.0003;
    for (int k = 0; k < 4; k++) {
        float2 o = float2((k & 1) * 3 - 1.5, (k >> 1) * 3 - 1.5);
        sum += shade.SampleCmpLevelZero(shade_how, (uv + o * power.z) * SUN_PART, z + dot(o, rise));
    }
    // As wide as the soft edge of something about ten metres away.
    float turn = noise_at(pixel) * 6.2831853, wide = max(rays.y * 11.0 / max(power.w, 0.0001), 5.0);
    for (int i = 0; i < 12; i++) {
        float s, c;
        sincos(turn + i * 2.3999632, s, c);
        float2 o = float2(c, s) * sqrt((i + 0.7) / 12.0) * wide;
        sum += shade.SampleCmpLevelZero(shade_how, (uv + o * power.z) * SUN_PART, z + dot(o, rise));
    }
    return sum / 16.0;
}
#endif

// The light around a surface, from everywhere but the sun. The estimate knows only the sky and the ground.
static float3 light_here;
static float light_known = 0.0, sun_here = 0.0;
static float3 smooth_side;

float3 estimate(float3 n, float3 air, float bounce) {
    return lerp(sky_light(float3(0, -1, 0), air, bounce, 0.0), sky_light(float3(0, 0.6, 0), air, bounce, 0.0), n.y * 0.5 + 0.5) * bounced.w;
}
float3 light_around(float3 n, float3 air, float bounce) {
    float3 e = estimate(n, air, bounce);
    // What bounced was worked out for the smooth shape, and the bumps on it shade it a little.
    if (light_known > 0.0) e = lerp(e, light_here * e / max(estimate(smooth_side, air, bounce), 0.001), light_known);
    return e;
}

#ifdef HARD
// Takes the light that bounces from the four nearest places that belong to the same surface.
void find_bounce(float3 world, float3 n, float2 pixel) {
    smooth_side = n;
    if (bounced.x < 0.5) return;
    float2 size;
    guide.GetDimensions(size.x, size.y);
    float2 q = pixel * bounced.yz * size - 0.5, base = floor(q), f = q - base;
    float away = length(world - from.xyz), total = 0.0;
    float3 sum = 0.0;
    for (int k = 0; k < 4; k++) {
        int2 o = int2(k & 1, k >> 1);
        int3 spot = int3(clamp((int2)base + o, int2(0, 0), (int2)size - 1), 0);
        float4 g = guide.Load(spot);
        if (g.w < 0.5) continue;
        float w = ((o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 0.01) * exp(-abs(g.z - away) * 12.0 / (0.3 + away * 0.15)) * pow(saturate(dot(open_normal(g.xy), n)), 8.0);
        sum += bounce.Load(spot).rgb * w;
        sun_here += smooth_sun.Load(spot).x * w;
        total += w;
    }
    light_known = saturate(total * 50.0);
    sun_here /= max(total, 1e-6);
    // The camera opens a little for places that the sky does not reach.
    light_here = sum / max(total, 1e-6) * 1.25;
}
#endif

// Where the pictures go: as the mesh says, or over the world from the side that it faces.
float2 picture_at(float2 uv, float3 world, float3 n) {
    if (lay.x <= 0.0) return uv;
    float3 a = abs(n);
    float2 p = a.y > a.x && a.y > a.z ? float2(world.x, world.z) : a.x > a.z ? float2(n.x > 0.0 ? -world.z : world.z, -world.y) : float2(n.z > 0.0 ? world.x : -world.x, -world.y);
    return p / lay.x;
}

// Tilts the surface by a bump picture, without needing extra data in the mesh.
float3 bump(float3 n, float3 world, float2 uv) {
    float3 t = bumps.Sample(bumps_how, uv).xyz * 2.0 - 1.0;
    t.xy *= nums.z;
    float3 dp1 = ddx(world), dp2 = ddy(world);
    float2 du1 = ddx(uv), du2 = ddy(uv);
    float3 a = cross(dp2, n), b = cross(n, dp1);
    float3 tangent = a * du1.x + b * du2.x;
    float3 along = a * du1.y + b * du2.y;
    float big = max(dot(tangent, tangent), dot(along, along));
    if (big <= 1e-20) return n;
    // Which way round the picture lies on screen decides the sign.
    float k = rsqrt(big) * (dot(dp1, a) < 0.0 ? -1.0 : 1.0);
    // Model files count v downwards, so the green channel points the other way.
    return normalize(tangent * k * t.x - along * k * t.y + n * t.z);
}

#ifdef RAYS
// How much the direction to the eye, the normal and the place change from one pixel to the next.
static float3 dv[2], dn[2], dp[2];
#endif

float3 real_light(float3 albedo, float metal, float rough, float3 n, float3 v, float lit, float3 from, float2 pixel) {
    float3 l = sun.xyz, h = normalize(l + v);
    float nl = saturate(dot(n, l)), nv = max(dot(n, v), 0.001), nh = saturate(dot(n, h)), vh = saturate(dot(v, h));
    float a = rough * rough, a2 = a * a;
    float3 f0 = lerp((float3)0.04, albedo, metal);
    float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vh, 5.0);
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float spread = a2 / (3.14159 * d * d);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float hide = 1.0 / ((nl * (1.0 - k) + k) * (nv * (1.0 - k) + k) * 4.0);
    float3 matte = albedo * (1.0 - metal);
    float3 direct = ((1.0 - fresnel) * matte / 3.14159 + fresnel * spread * hide) * nl * lit * power.x * 3.14159 * sun_color(sun.y);
    // Light from the whole sky: spread out for the matte part, mirrored for the shiny part.
    float3 air = to_linear(sky.rgb);
    float bounce = power.x * saturate(sun.y);
    float3 around = light_around(n, air, bounce);
    float4 c0 = float4(-1, -0.0275, -0.572, 0.022), c1 = float4(1, 0.0425, 1.04, -0.04);
    float4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    float3 mirrored = lerp(sky_light(reflect(-v, n), air, bounce, rough) * bounced.w, around, rough);
#ifdef RAYS
    // Dull surfaces blur what they mirror so much that a ray would tell nothing new.
    float sharp = 1.0 - smoothstep(0.15, 0.4, rough);
    // A mirror that shows next to nothing is not worth its rays, and a dull one needs only a few.
    float weight = sharp * max(max(f0.r, f0.g), max(f0.b, 0.25 * pow(1.0 - nv, 3.0)));
    if (weight > 0.03) {
        // Several rays through one pixel smooth the edges of what is mirrored.
        static const float2 WHERE[8] = {
            float2(0.125, -0.375), float2(-0.125, 0.375), float2(-0.375, -0.125), float2(0.375, 0.125),
            float2(-0.3125, -0.4375), float2(0.4375, -0.1875), float2(-0.4375, 0.1875), float2(0.1875, 0.4375),
        };
        int many = clamp((int)ceil(rays.w * saturate(weight * 3.0)), 1, 8);
        float3 seen = 0.0;
        for (int k = 0; k < many; k++) {
            float2 at = many > 1 ? WHERE[k] : float2(0.0, 0.0);
            float3 dir = reflect(-normalize(v + dv[0] * at.x + dv[1] * at.y), normalize(n + dn[0] * at.x + dn[1] * at.y)), side, other;
            sides_of(dir, side, other);
            float s, c, r = sqrt(noise_at(pixel + 17.0 + k * 5.0)) * a * 0.7;
            sincos(noise_at(pixel + 71.0 + k * 9.0) * 6.2831853, s, c);
            dir = normalize(dir + (side * c + other * s) * r);
            seen += seen_along(from + dp[0] * at.x + dp[1] * at.y, dir, air, bounce);
        }
        mirrored = lerp(mirrored, seen / many, sharp);
    }
#endif
    return direct + (matte * around + mirrored * (f0 * ab.x + ab.y)) * 0.75;
}

// People: light goes a little way into skin, runs along hair, and catches on the loose threads of cloth.
// `n` has the fine bumps, `g` is the smooth shape below them.
float3 living_light(float3 albedo, float metal, float rough, float skin, float hair, float3 n, float3 g, float3 v, float lit) {
    float3 l = sun.xyz, h = normalize(l + v);
    float nl = dot(n, l), gl = dot(g, l), nv = max(dot(n, v), 0.001), nh = saturate(dot(n, h)), vh = saturate(dot(v, h)), up = saturate(nl);
    float cloth = saturate(1.0 - skin - hair) * (1.0 - metal) * smoothstep(0.45, 0.7, rough);
    float3 matte = albedo * (1.0 - metal);
    // Red light goes furthest in, so it smooths out bumps and reaches past the edge of the shade.
    float3 deep = lerp((float3)nl, (float3)gl, float3(0.75, 0.40, 0.25));
    float3 wrap = float3(0.20, 0.10, 0.08);
    float3 soft = saturate((deep + wrap) / (1.0 + wrap)) / (1.0 + wrap * 0.5);
    float3 spread = lerp((float3)up, soft * lerp(float3(1.0, 0.9, 0.86), (float3)1.0, smoothstep(0.0, 0.5, gl)), skin);
    spread = lerp(spread, (float3)(saturate((nl + 0.3) / 1.3) * 0.6), hair);
    // Shine: one tight and one wide for skin, whose oil lies unevenly.
    float3 f0 = lerp(lerp((float3)0.04, (float3)0.028, skin), albedo, metal);
    float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vh, 5.0);
    float shine = 0.0;
    for (int k = 0; k < 2; k++) {
        float r = k == 0 ? rough : saturate(rough * 1.45), a2 = r * r * r * r, d = nh * nh * (a2 - 1.0) + 1.0, m = (r + 1.0) * (r + 1.0) / 8.0;
        shine += a2 / (3.14159 * d * d * (up * (1.0 - m) + m) * (nv * (1.0 - m) + m) * 4.0) * (k == 0 ? 1.0 - 0.55 * skin : 0.55 * skin);
    }
    float3 glint = fresnel * shine * up * (1.0 - hair) * (1.0 - 0.6 * cloth);
    // Hair shines in bands across the strands, which hang down.
    float3 strand = float3(0.0, -1.0, 0.0) + n * n.y;
    strand = normalize(strand + g * 0.12 + float3(0.0001, 0.0, 0.0));
    float th = dot(strand, h), th2 = dot(normalize(strand - g * 0.30), h);
    float band = pow(sqrt(saturate(1.0 - th * th)), 110.0) * smoothstep(-1.0, 0.0, th), wide = pow(sqrt(saturate(1.0 - th2 * th2)), 26.0) * smoothstep(-1.0, 0.0, th2);
    glint += hair * (band * 0.007 + wide * (albedo * 0.35 + 0.0015)) * saturate(gl * 2.0 + 0.35);
    // Loose threads catch light at the edges.
    float sh = sqrt(saturate(1.0 - nh * nh));
    float fuzz = pow(sh, 2.5) * 0.71 / (4.0 * (up + nv - up * nv) + 0.01) * up;
    glint += cloth * fuzz * (0.03 + 0.22 * sqrt(max(albedo, 0.0)));
    float3 direct = (spread * matte / 3.14159 + glint) * lit * power.x * 3.14159 * sun_color(sun.y);

    float3 air = to_linear(sky.rgb);
    float bounce = power.x * saturate(sun.y);
    float3 calm = normalize(lerp(n, g, 0.5 * skin));
    float3 around = light_around(calm, air, bounce);
    float4 r4 = rough * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
    float2 ab = float2(-1.04, 1.04) * (min(r4.x * r4.x, exp2(-9.28 * nv)) * r4.x + r4.y) + r4.zw;
    float3 mirrored = lerp(sky_light(reflect(-v, n), air, bounce, rough) * bounced.w, around, rough) * (f0 * ab.x + ab.y) * (1.0 - 0.65 * hair) * (1.0 - 0.5 * cloth);
    float3 rim = cloth * around * albedo * pow(1.0 - nv, 3.0) * 0.35;
    // In the shade, hair still shows the light of the sky along its strands and its edge.
    rim += hair * around * (albedo * 0.55 + 0.012 * pow(saturate(1.0 - abs(dot(strand, v))), 2.0) + 0.10 * pow(1.0 - nv, 3.0));
    float3 warm = lerp((float3)1.0, float3(1.06, 0.98, 0.95), skin);
    return direct + (matte * around * warm + mirrored + rim) * 0.75;
}

// What bounce.hlsl needs to know of each surface.
float4 fs_guide(VOut i, bool front : SV_IsFrontFace) : SV_Target0 {
    if (picture.Sample(picture_how, i.uv).a * i.tint.a * base.a < nums.w) discard;
    float3 n = normalize(i.normal);
    if (!front) n = -n;
    bool leaf = (kind.w > 1.5 && kind.w < 2.5) || kind.w > 3.5;
    return float4(pack_normal(n), length(i.world - from.xyz), leaf || kind.z > 0.0 || kind.x < 0.5 ? 0.0 : kind.x > 1.5 ? 2.0 : 1.0);
}

float4 fs_main(VOut i, bool front : SV_IsFrontFace) : SV_Target0 {
#ifdef RAYS
    begin_rays();
#endif
    float3 n = normalize(i.normal);
    if (!front) n = -n;
    if (i.tint.a > 2.0) {
        // A ghost: light at its edges, in thin lines that wander up.
        float3 to_eye = normalize(from.xyz - i.world);
        float rim = pow(1.0 - abs(dot(n, to_eye)), 1.6), part = i.tint.a - 2.0, when = lamps.wet[0].y;
        float lines = 0.72 + 0.28 * sin(i.world.y * 130.0 - when * 5.0), wave = 0.82 + 0.18 * sin(i.world.y * 5.0 + when * 2.3);
        float3 detail = to_linear(picture.Sample(picture_how, i.uv).rgb);
        float seen = saturate((0.16 + 0.95 * rim + 0.35 * dot(detail, 0.333)) * lines * wave) * part;
        float3 own = (from.w > 0.5 ? to_linear(i.tint.rgb) : i.tint.rgb) * (1.3 + 2.2 * rim);
        return float4(own, seen);
    }
    i.uv = picture_at(i.uv, i.world, n);
    float4 c = picture.Sample(picture_how, i.uv) * i.tint * base;
    if (c.a < nums.w) discard;
    if (kind.z > 0.0) return float4(from.w > 0.5 ? to_linear(c.rgb) * kind.z : c.rgb, c.a);
    float3 v = normalize(from.xyz - i.world);
    float4 f = finish.Sample(finish_how, i.uv);
    // Light comes out of skin a little beside where it went in.
    float skin = kind.w > 0.5 && kind.w < 1.5 ? f.r : 0.0;
    bool leaf = (kind.w > 1.5 && kind.w < 2.5) || kind.w > 3.5, scenery = kind.w > 2.5;
#ifdef RAYS
    // The true side of the triangle, whatever the smooth normal says.
    float3 flat_side = normalize(cross(ddx(i.world), ddy(i.world)));
    if (dot(flat_side, v) < 0.0) flat_side = -flat_side;
    float3 start = i.world + flat_side * (0.003 + length(i.world - from.xyz) * 0.0004);
    start += flat_side * skin * 0.006;
    float lit = 0.0;
#ifdef HARD
    if (!scenery && !leaf && kind.x > 0.5) find_bounce(i.world, n, i.clip.xy);
#endif
    if (scenery) lit = 1.0;
    // Rays know only a rough copy of what bends, so its own surface uses the shadow picture.
    else if (kind.x > 1.5) lit = shadow_at(i.world + n * skin * 0.006, dot(n, sun.xyz) < 0.0 ? -n : n);
    else if (dot(n, sun.xyz) > -0.3 * skin || leaf) {
#ifdef HARD
        // The guess differs from pixel to pixel in the shade of leaves. The hardware is quick enough without it.
        float guess = leaf ? shadow_guess(i.world, dot(n, sun.xyz) < 0.0 ? -n : n, i.clip.xy) : -1.0;
#else
        float guess = shadow_guess(i.world, dot(n, sun.xyz) < 0.0 ? -n : n, i.clip.xy);
#endif
        // Among leaves nobody can tell the difference, and there are a great many edges.
        if (leaf) lit = guess < 0.0 ? 1.0 : guess;
        else if (guess < 0.0 || (guess > 0.01 && guess < 0.99)) {
            lit = sun_seen(start, i.clip.xy, light_known > 0.5);
            // Mixing in the guess hides the grain of so few rays.
            if (guess >= 0.0) lit = lerp(guess, lit, 0.65);
#ifdef HARD
            // The smoothed sun is better, but late when things move. The six rays of this very frame say
            // between which limits the truth must lie.
            if (light_known > 0.5) lit = clamp(sun_here, lit - 0.3, lit + 0.3);
#endif
        } else lit = round(guess);
    }
#else
    float3 start = i.world;
    float lit = shadow_at(i.world + n * skin * 0.006, n);
#endif
    float away = length(i.world - from.xyz);
    float fog = sky.w > 0.0 ? saturate(away / sky.w) : 0.0;
    float3 color;
    if (kind.x < 0.5) {
        bool photo = from.w > 0.5;
        color = c.rgb * (sun.w * (photo ? min(bounced.w, 1.0) : 1.0) + (1.0 - sun.w) * saturate(dot(n, sun.xyz)) * lit * (photo ? saturate(power.x) : 1.0));
        if (photo && lamps.count.x > 0.5) color = to_screen(to_linear(color) + to_linear(c.rgb) * lamp_light(i.world, n, 0.1));
        color = lerp(color, sky.rgb, fog * fog);
        return float4(from.w > 0.5 ? to_linear(color) : color, c.a);
    }
    float rough = clamp(f.g * nums.y, 0.06, 1.0), metal = saturate(f.b * nums.x);
#ifdef RAYS
    dv[0] = ddx(v); dv[1] = ddy(v);
    dn[0] = ddx(n); dn[1] = ddy(n);
    dp[0] = ddx(i.world); dp[1] = ddy(i.world);
#endif
    float3 own = kind.y > 0.5 ? to_linear(c.rgb) : c.rgb, fine = bump(n, i.world, i.uv);
    if (kind.w < 0.5) make_wet(i.world, away, n, kind.x > 1.5, fine, own, metal, rough);
    if (kind.w > 0.5 && !leaf) color = living_light(c.rgb, metal, rough, skin, f.a, fine, n, v, lit);
    else color = real_light(own, metal, rough, fine, v, lit, start, i.clip.xy);
    if (leaf) color += own * float3(1.0, 0.85, 0.45) * (saturate(dot(-n, sun.xyz) * 0.7 + 0.3) * lit * power.x * 0.55) * sun_color(sun.y);
    if (kind.w > 0.5) color += own * (1.0 - metal * 0.7) * lamp_light(i.world, n, leaf || skin > 0.5 ? 0.4 : 0.1);
    else color += lamp_shine(i.world, n, fine, v, own, metal, rough, 0.1);
    // Far things take the colour of the air near the horizon.
    float3 air = -v;
    air.y = max(air.y, 0.03);
    color = lerp(color, evening(sky_light(air, to_linear(sky.rgb), power.x * saturate(sun.y), 0.0), air, sun.xyz), fog * fog);
    color += lamp_haze_here(from.xyz, -v, away, i.clip.xy) * c.a;
    return float4(from.w > 0.5 ? color : to_screen(saturate(color)), c.a);
}
