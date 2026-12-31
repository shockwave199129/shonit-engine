// What the 3D shaders share.

float3 to_linear(float3 c) { return select(c <= 0.04045, c / 12.92, pow(abs(c + 0.055) / 1.055, 2.4)); }
float3 to_screen(float3 c) { return select(c <= 0.0031308, c * 12.92, 1.055 * pow(abs(c), 1.0 / 2.4) - 0.055); }

// The light that comes from a direction, in linear light: the sky above, and below it the ground, lit by
// `sun`, its strength times its height. `blur` softens the line between them.
float3 sky_light(float3 dir, float3 sky, float sun, float blur) {
    float3 above = lerp(sky * 1.15 + 0.12, sky * 0.55, sqrt(saturate(dir.y)));
    float3 below = dot(sky, float3(0.3, 0.6, 0.1)) * float3(0.34, 0.32, 0.30) + sun * float3(0.13, 0.12, 0.11);
    return lerp(below, above, smoothstep(-0.1 - blur, 0.05 + blur, dir.y));
}

// A low sun is orange, because its light has come a long way through the air.
float low_sun(float height) { return 1.0 - smoothstep(0.27, 0.48, height); }
float3 sun_color(float height) { return lerp(float3(1.0, 0.95, 0.87), float3(1.0, 0.60, 0.30), low_sun(height)); }

// The colour of the air low over the land in the evening: gold towards the sun, violet away from it.
float3 evening(float3 c, float3 dir, float3 sun) {
    float side = dot(normalize(dir.xz + 1e-5), normalize(sun.xz + 1e-5)) * 0.5 + 0.5;
    return lerp(c, lerp(float3(0.52, 0.33, 0.40), float3(1.15, 0.52, 0.20), side * side), low_sun(sun.y));
}

// Lamps, up to 16: two for each, which are its place and how far it reaches, then its colour times its strength.
#define LAMPS 16
struct Lamps { float4 count; float4 at[LAMPS * 2]; };

// How much light every lamp adds to a dull surface, in linear light.
float3 lamp_light(Lamps lamps, float3 at, float3 n, float wrap) {
    float3 sum = 0.0;
    for (int i = 0; i < (int)lamps.count.x; i++) {
        float4 p = lamps.at[i * 2];
        float3 to = p.xyz - at;
        float far2 = dot(to, to), k = saturate(1.0 - far2 * far2 / (p.w * p.w * p.w * p.w));
        if (k > 0.0) sum += lamps.at[i * 2 + 1].rgb * (k * k / (far2 + 0.15) * saturate((dot(n, to) * rsqrt(far2 + 1e-5) + wrap) / (1.0 + wrap)));
    }
    return sum;
}

// The haze that lamps light up between the eye and `far` metres along `dir`.
float3 lamp_haze(Lamps lamps, float3 eye, float3 dir, float far) {
    float3 sum = 0.0;
    for (int i = 0; i < (int)lamps.count.x; i++) {
        float3 q = eye - lamps.at[i * 2].xyz;
        float b = dot(dir, q), c = sqrt(max(dot(q, q) - b * b, 0.0) + 0.004);
        // Only near the lamp, so that a far one does not fog the whole view.
        float k = saturate(1.0 - c / (lamps.at[i * 2].w * 0.35));
        if (k > 0.0) sum += lamps.at[i * 2 + 1].rgb * (k * k * (atan((far + b) / c) - atan(b / c)) / c);
    }
    return sum * 0.010;
}
