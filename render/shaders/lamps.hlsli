// The light of lamps and their shadows. Needs `lamps`, `shade` and `shade_how`.
// What a lamp sees is in the lowest third of the shadow picture, in squares, eight in a row: six for one that shines
// all round, and one for a spotlight. render_host.c draws them with the same axes as here.
#define SQUARE 512.0
#define LAMP_NEAR 0.12

bool is_panel(int i) { return any(lamps.at[i * 4 + 3] != 0.0); }

// The part of a lamp that is nearest to a place: its middle, unless it is a panel.
float3 lamp_near(int i, float3 at) {
    float3 mid = lamps.at[i * 4].xyz;
    if (!is_panel(i)) return mid;
    float4 half_size = lamps.at[i * 4 + 3];
    float wide = max(length(half_size.xyz), 1e-4);
    float3 a = half_size.xyz / wide, b = cross(lamps.at[i * 4 + 2].xyz, a), d = at - mid;
    return mid + a * clamp(dot(d, a), -wide, wide) + b * clamp(dot(d, b), -half_size.w, half_size.w);
}

// How much of a lamp's light arrives at a surface, from 0 to 1.
float lamp_open(int i, float3 at, float3 n) {
    float4 paint = lamps.at[i * 4 + 1], way = lamps.at[i * 4 + 2];
    float3 d = at - lamps.at[i * 4].xyz;
    float open = 1.0, wide = 1.04, square = paint.w - 1.0, first = LAMP_NEAR;
    float3 f;
    if (way.w > -1.5) {
        f = way.xyz;
        open = smoothstep(way.w, lerp(way.w, 1.0, 0.35), dot(normalize(at - lamp_near(i, at)), f));
        if (open <= 0.0) return 0.0;
        wide = sqrt(max(1.0 - way.w * way.w, 0.0)) / max(way.w, 0.05) * 1.04;
        // The picture of a panel's shadows is taken from behind it, where its beam would come from a single place.
        float behind = max(length(lamps.at[i * 4 + 3].xyz), lamps.at[i * 4 + 3].w) / wide;
        d += f * behind;
        first += behind;
    } else {
        float3 a = abs(d);
        float axis = a.x >= a.y && a.x >= a.z ? 0.0 : a.y >= a.z ? 1.0 : 2.0;
        float side = axis < 0.5 ? d.x : axis < 1.5 ? d.y : d.z;
        f = float3(axis < 0.5, axis > 0.5 && axis < 1.5, axis > 1.5) * (side < 0.0 ? -1.0 : 1.0);
        square += axis * 2.0 + (side < 0.0 ? 1.0 : 0.0);
    }
    if (paint.w < 0.5) return open;
    float3 r = normalize(cross(abs(f.y) > 0.99 ? float3(1, 0, 0) : float3(0, 1, 0), f)), u = cross(f, r);
    // From just above the surface, so that it does not shade itself: further where a pixel of the picture is larger.
    float pixel = 2.0 * wide * max(dot(d, f), first) / SQUARE;
    d += n * pixel * (1.5 + 1.5 * (1.0 - abs(dot(n, normalize(d)))));
    float far = dot(d, f), reach = abs(lamps.at[i * 4].w) + first - LAMP_NEAR;
    if (far <= first) return open;
    float2 p = float2(dot(d, r), dot(d, u)) / (far * wide);
    float2 spot = clamp(float2(0.5 + p.x * 0.5, 0.5 - p.y * 0.5) * SQUARE, 2.0, SQUARE - 2.0) + float2(fmod(square, 8.0), floor(square / 8.0)) * SQUARE;
    far -= 0.006 + pixel * 0.5;
    float z = reach / (reach - first) * (1.0 - first / far), sum = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            sum += shade.SampleCmpLevelZero(shade_how, (spot + float2(x, y) + float2(0.0, 4096.0)) / float2(4096.0, 6144.0), z);
    return open * sum / 9.0;
}

// How much light every lamp adds to a dull surface, in linear light.
float3 lamp_light(float3 at, float3 n, float wrap) {
    float3 sum = 0.0;
    for (int i = 0; i < (int)lamps.count.x; i++) {
        float4 p = lamps.at[i * 4];
        float3 to = lamp_near(i, at) - at;
        float far2 = dot(to, to), k = saturate(1.0 - far2 * far2 / (p.w * p.w * p.w * p.w));
        k = k * k / (far2 + 0.15) * saturate((dot(n, to) * rsqrt(far2 + 1e-5) + wrap) / (1.0 + wrap));
        if (k > 0.0) sum += lamps.at[i * 4 + 1].rgb * (k * lamp_open(i, at, n));
    }
    return sum;
}

// The same, with the shine on metal, wet stone and so on. `g` is the smooth shape and `n` has the fine bumps.
float3 lamp_shine(float3 at, float3 g, float3 n, float3 v, float3 own, float metal, float rough, float wrap) {
    float3 sum = 0.0, f0 = lerp((float3)0.04, own, metal);
    float r = max(rough, 0.12), a2 = r * r * r * r, m = (r + 1.0) * (r + 1.0) / 8.0, nv = max(dot(n, v), 0.001);
    for (int i = 0; i < (int)lamps.count.x; i++) {
        float4 p = lamps.at[i * 4];
        float3 to = lamp_near(i, at) - at;
        float far2 = dot(to, to), k = saturate(1.0 - far2 * far2 / (p.w * p.w * p.w * p.w));
        float3 l = to * rsqrt(far2 + 1e-5);
        float matte = saturate((dot(g, l) + wrap) / (1.0 + wrap));
        // What shines back is the part of a panel that a mirror would show.
        if (is_panel(i)) {
            float3 back = reflect(-v, n), f = lamps.at[i * 4 + 2].xyz;
            float along = dot(p.xyz - at, f) / min(dot(back, f), -1e-3);
            if (along > 0.0) l = normalize(lamp_near(i, at + back * min(along, 100.0)) - at);
        }
        float3 h = normalize(l + v);
        float nl = saturate(dot(n, l));
        k = k * k / (far2 + 0.15);
        if (k * matte <= 0.0) continue;
        float nh = saturate(dot(n, h)), d = nh * nh * (a2 - 1.0) + 1.0;
        float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - saturate(dot(v, h)), 5.0);
        float3 glint = min(fresnel * (a2 / (d * d * (nl * (1.0 - m) + m) * (nv * (1.0 - m) + m) * 4.0)), 12.0) * nl;
        // A light whose place nobody should see does not show in what is shiny either.
        if (p.w < 0.0) glint = 0.0;
        sum += lamps.at[i * 4 + 1].rgb * (k * lamp_open(i, at, g)) * (own * (1.0 - metal * 0.7) * matte + glint);
    }
    return sum;
}

// The haze that lamps light up between the eye and a surface `far` metres along `dir`, only where their light gets to.
float3 lamp_haze_here(float3 eye, float3 dir, float far, float2 pixel) {
    float3 sum = 0.0;
    float grain = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
    for (int i = 0; i < (int)lamps.count.x; i++) {
        float3 q = eye - lamps.at[i * 4].xyz;
        float b = dot(dir, q), c = sqrt(max(dot(q, q) - b * b, 0.0) + 0.004), wide = lamps.at[i * 4].w * 0.35;
        if (wide <= 0.0) continue;
        if (is_panel(i)) {
            float large = max(length(lamps.at[i * 4 + 3].xyz), lamps.at[i * 4 + 3].w);
            c = max(c, large * 0.5);
            float from = max(-b - wide - large, 0.0), to = min(-b + wide + large, far), lit = 0.0;
            if (to <= from || c > wide + large) continue;
            float first = atan((from + b) / c), last = atan((to + b) / c);
            // A small one is nearly even along the way, so fewer places tell enough.
            int places = large < 0.4 ? 6 : 12;
            for (int s = 0; s < places; s++) {
                float t = tan(lerp(first, last, (s + grain) / places));
                float3 at = eye + dir * (c * t - b), away = at - lamp_near(i, at);
                float far2 = dot(away, away), fade = saturate(1.0 - sqrt(far2) / wide);
                if (fade > 0.0) lit += (1.0 + t * t) * fade * fade / (far2 + 0.02) * lamp_open(i, at, -dir * 0.001);
            }
            sum += lamps.at[i * 4 + 1].rgb * (lit * c * (last - first) / places);
            continue;
        }
        float k = saturate(1.0 - c / wide);
        if (k <= 0.0) continue;
        float3 glow = lamps.at[i * 4 + 1].rgb * (k * k * (atan((far + b) / c) - atan(b / c)) / c);
        // A few places along the way tell how much of it is in the light.
        if (lamps.at[i * 4 + 1].w > 0.5 || lamps.at[i * 4 + 2].w > -1.5) {
            float from = max(-b - wide, 0.0), to = min(-b + wide, far), open = 0.0;
            if (to <= from) continue;
            // By angle as seen from the lamp, because most of the light is where the way comes closest to it.
            float first = atan((from + b) / c), last = atan((to + b) / c);
            for (int s = 0; s < 6; s++) open += lamp_open(i, eye + dir * (c * tan(lerp(first, last, (s + grain) / 6.0)) - b), -dir * 0.001);
            glow *= open / 6.0;
        }
        sum += glow;
    }
    return sum * 0.010;
}
