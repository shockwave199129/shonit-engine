// Wet areas: surfaces in them are darker and smoother, low places fill with puddles, and rain makes rings in those.
// Needs `lamps`, which carries them.

float wet_hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

// Soft hills from 0 to 1, for where water gathers.
float wet_hills(float2 p) {
    float2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(wet_hash(i), wet_hash(i + float2(1, 0)), f.x), lerp(wet_hash(i + float2(0, 1)), wet_hash(i + float2(1, 1)), f.x), f.y);
}

// How wet a place is and how much it rains there, both from 0 to 1.
float2 wet_at(float3 p) {
    float2 most = 0.0;
    for (int i = 0; i < (int)lamps.wet[0].x; i++) {
        float4 mid = lamps.wet[1 + i * 2], half_size = lamps.wet[2 + i * 2];
        float3 d = half_size.xyz - abs(p - mid.xyz);
        if (d.y < -0.05) continue;
        // It dries out towards the edge of the area.
        float inside = smoothstep(0.0, 0.7, min(d.x, d.z));
        most = max(most, float2(mid.w, half_size.w) * inside);
    }
    return most;
}

// Rings where drops fall, as a slope to both sides. Each square metre has a few places, and each of those its own beat.
float2 rain_rings(float2 p, float time) {
    float2 slope = 0.0;
    for (int layer = 0; layer < 2; layer++) {
        float2 q = p * (layer ? 3.7 : 2.6) + layer * 17.3, cell = floor(q);
        for (int k = 0; k < 4; k++) {
            float2 c = cell + float2(k & 1, k >> 1) - step(q - cell, 0.5);
            float beat = time * (0.9 + 0.5 * wet_hash(c + 3.1)) + wet_hash(c), turn = floor(beat), t = beat - turn;
            float2 at = c + 0.5 + (float2(wet_hash(c + turn), wet_hash(c + turn + 7.7)) - 0.5) * 0.7, d = q - at;
            float far = max(length(d), 0.001), edge = far - t * 0.75;
            slope += d / far * sin(edge * 34.0) * exp(-abs(edge) * 13.0) * (1.0 - t) * (1.0 - t);
        }
    }
    return slope;
}

// Changes a surface to how it looks when wet. `n` has its bumps and `g` is the smooth shape below.
void make_wet(float3 world, float away, float3 g, bool moves, inout float3 n, inout float3 albedo, inout float metal, inout float rough) {
    if (lamps.wet[0].x < 0.5) return;
    float2 wet = wet_at(world);
    if (wet.x <= 0.001) return;
    float flat_up = smoothstep(0.55, 0.9, g.y), damp;
    float2 p = world.xz;
    // On walls water runs down in streaks. What moves about is only a little damp.
    float along = abs(g.x) > abs(g.z) ? world.z : world.x;
    float streak = smoothstep(0.35, 0.8, wet_hills(float2(along * 2.6, world.y * 0.22)) * 0.75 + wet_hills(float2(along * 9.0, world.y * 0.5)) * 0.25);
    damp = wet.x * lerp(streak * 0.75, 0.75 + 0.25 * wet_hills(p * 1.7), flat_up);
    if (g.y < -0.3) damp *= 0.2;
    if (moves) damp = wet.x * 0.35;
    float hills = wet_hills(p * 0.55) * 0.62 + wet_hills(p * 1.45 + 9.0) * 0.28 + wet_hills(p * 4.1) * 0.10;
    float level = lerp(0.12, 0.72, wet.x), pool = moves ? 0.0 : (1.0 - smoothstep(level - 0.035, level + 0.02, hills)) * smoothstep(0.985, 0.997, g.y) * step(0.05, wet.x);
    // Water fills the little holes in a rough surface, so less light finds its way out again.
    float holes = saturate(rough * 1.3) * (1.0 - metal);
    albedo *= lerp(1.0, 0.52, damp * holes);
    rough = lerp(rough, max(rough * 0.42, 0.14), damp);
    albedo *= lerp(1.0, 0.62, pool);
    metal *= 1.0 - pool * 0.8;
    rough = lerp(rough, 0.06, pool);
    // Standing water is flat, whatever is below it.
    float3 top = g;
    if (wet.y > 0.01 && pool > 0.01) {
        float calm = saturate(1.0 - away / 22.0);
        if (calm > 0.0) {
            float2 slope = rain_rings(p, lamps.wet[0].y) * (0.16 * wet.y * calm);
            top = normalize(top + float3(slope.x, 0.0, slope.y));
        }
    }
    n = normalize(lerp(lerp(n, g, damp * 0.4), top, pool));
}
