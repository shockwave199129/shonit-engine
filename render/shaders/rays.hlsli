// Ray tracing, written out in the shader, so that it runs on any graphics card. With HARD defined, the
// card's own hardware does the searching instead.
// Things are kept in a tree of boxes, and the triangles of each thing in a tree of their own.
// Everything is in one list, and every place in it is the number of a float4:
//   a box, 2: lowest corner and where its content starts; highest corner and how many triangles or
//      things it holds. With none, it holds two more boxes.
//   a triangle, 7: a corner and two edges; then normals, picture places and colour, as in write_detail
//   a thing, 5: three rows that bring the world into its own space; its tree, picture, metal and
//      whether its colour is as on screen; its colour and roughness.
ByteAddressBuffer list : register(LIST_AT, space2);

float4 item(uint n) { return asfloat(list.Load4(n * 16)); }
// The last quarter of one, which often holds a whole number.
uint tail(uint n) { return list.Load(n * 16 + 12); }

struct Hit { float t; uint thing, tri; float2 at; };

#ifdef HARD
// The card's own ray tracing hardware looks through the triangles. The list still tells what they look like.
// A thing's number is its place in the list, and there its triangles start.
RaytracingAccelerationStructure world : register(WORLD_AT, space2);

void begin_rays() {}

bool trace(float3 o, float3 d, float far, bool any_hit, out Hit h) {
    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 0.0;
    ray.TMax = far;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(world, any_hit ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE, 0xff, ray);
    q.Proceed();
    bool found = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    h.t = far;
    h.thing = h.tri = 0;
    h.at = 0.0;
    if (found) {
        h.t = q.CommittedRayT();
        h.thing = (uint)rays.z + q.CommittedInstanceID() * 5;
        h.tri = list.Load((h.thing + 3) * 16) + q.CommittedPrimitiveIndex() * 7;
        h.at = q.CommittedTriangleBarycentrics();
    }
    return found;
}
#else
// The box around everything. Read once at the start of the shader, both to save work and because some
// drivers lose track of `list` when it is first used inside a loop.
static float3 whole_lo, whole_hi;
void begin_rays() {
    whole_lo = item((uint)rays.z).xyz;
    whole_hi = item((uint)rays.z + 1).xyz;
}

float enter_box(float3 lo, float3 hi, float3 o, float3 inv, float far) {
    float3 a = (lo - o) * inv, b = (hi - o) * inv;
    float3 n = min(a, b), f = max(a, b);
    float t0 = max(max(n.x, n.y), max(n.z, 0.0)), t1 = min(min(f.x, f.y), min(f.z, far));
    return t0 <= t1 ? t0 : 1e30;
}

float3 inverse_of(float3 d) { return 1.0 / select(abs(d) < 1e-9, (float3)1e-9, d); }

// Goes through one thing's triangles. A hit makes h.t smaller. With `any_hit`, the first one will do.
void trace_mesh(uint thing, uint node, float3 o, float3 d, bool any_hit, inout Hit h) {
    uint stack[32];
    uint depth = 0;
    float3 inv = inverse_of(d);
    bool going = true;
    [loop] while (going) {
        uint start = tail(node), count = tail(node + 1);
        bool deeper = false;
        [loop] for (uint n = 0; n < count && going; n++) {
            uint i = start + n * 7;
            float3 v = item(i).xyz, e = item(i + 1).xyz, f = item(i + 2).xyz;
            float3 p = cross(d, f);
            float det = dot(e, p);
            float3 s = o - v;
            float a = dot(s, p) / det;
            float3 q = cross(s, e);
            float b = dot(d, q) / det, t = dot(f, q) / det;
            if (abs(det) > 1e-14 && a >= 0.0 && b >= 0.0 && a + b <= 1.0 && t > 0.0 && t < h.t) {
                h.t = t;
                h.thing = thing;
                h.tri = i;
                h.at = float2(a, b);
                if (any_hit) going = false;
            }
        }
        if (count == 0) {
            float l = enter_box(item(start).xyz, item(start + 1).xyz, o, inv, h.t), r = enter_box(item(start + 2).xyz, item(start + 3).xyz, o, inv, h.t);
            if (min(l, r) < 1e30) {
                if (max(l, r) < 1e30 && depth < 32) stack[depth++] = l <= r ? start + 2 : start;
                node = l <= r ? start : start + 2;
                deeper = true;
            }
        }
        if (!deeper) {
            if (depth == 0) going = false;
            else node = stack[--depth];
        }
    }
}

// Looks for the nearest thing, or with `any_hit` for anything at all, up to `far` away.
bool trace(float3 o, float3 d, float far, bool any_hit, out Hit h) {
    h.t = far;
    h.thing = h.tri = 0;
    h.at = 0.0;
    uint stack[24];
    uint depth = 0;
    uint node = (uint)rays.z;
    float3 inv = inverse_of(d);
    bool going = enter_box(whole_lo, whole_hi, o, inv, far) < 1e30;
    [loop] while (going) {
        float4 lo = item(node), hi = item(node + 1);
        uint start = tail(node), count = tail(node + 1);
        bool inside = enter_box(lo.xyz, hi.xyz, o, inv, h.t) < 1e30;
        if (inside && count == 0) {
            if (depth < 24) stack[depth++] = start + 2;
            node = start;
        } else {
            // Each box holds a single thing.
            if (inside) {
                float4 a = item(start), b = item(start + 1), c = item(start + 2), p = float4(o, 1.0);
                // Its own space, with the direction left unscaled so that distances stay the same.
                trace_mesh(start, list.Load((start + 3) * 16), float3(dot(a, p), dot(b, p), dot(c, p)), float3(dot(a.xyz, d), dot(b.xyz, d), dot(c.xyz, d)), any_hit, h);
            }
            if (depth == 0 || (any_hit && h.t < far)) going = false;
            else node = stack[--depth];
        }
    }
    return h.t < far;
}

#endif

// The same everywhere on screen would show as stripes, so each pixel starts somewhere else.
float noise_at(float2 pixel) { return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))); }

void sides_of(float3 n, out float3 a, out float3 b) {
    a = normalize(abs(n.y) < 0.9 ? cross(n, float3(0, 1, 0)) : cross(n, float3(1, 0, 0)));
    b = cross(n, a);
}

// Rays towards the sun need not go further than this.
#define SUN_FAR 90.0

// How much of the sun can be seen from a point: its disc gives shadows that soften with distance.
// With `smoothed`, the first few rays are enough, because others were smoothed already.
float sun_seen(float3 from, float2 pixel, bool smoothed) {
    float3 a, b;
    sides_of(sun.xyz, a, b);
    float turn = noise_at(pixel) * 6.2831853, open = 0.0;
#ifdef HARD
    // The hardware is quick enough for edges without grain.
    int n = max((int)rays.x * 2, 16), first = 6;
#else
    int n = (int)rays.x, first = 2;
#endif
    bool more = true;
    for (int i = 0; i < n && more; i++) {
        // The first few look at opposite sides of the sun. When all find the same, so would the rest.
        float r = (i < first ? 0.75 : sqrt((i - first + 0.5) / max(n - first, 1))) * rays.y, s, c;
        sincos(turn + (i < first ? i * 6.2831853 / first : i * 2.3999632), s, c);
        Hit h;
        if (!trace(from, normalize(sun.xyz + (a * c + b * s) * r), SUN_FAR, true, h)) open += 1.0;
        if (i == first - 1 && (open == 0.0 || open == (float)first || smoothed)) {
            open /= first;
            n = 1;
            more = false;
        }
    }
    return open / n;
}

// The light that arrives from a direction, after up to two mirrors.
float3 seen_along(float3 from, float3 dir, float3 air, float bounce) {
    float3 through = 1.0, seen = 0.0;
    bool going = true;
    for (int i = 0; i < 3 && going; i++) {
        Hit h;
        if (!trace(from, dir, 500.0, false, h)) {
            seen = through * sky_light(dir, air, bounce, 0.0) * bounced.w;
            going = false;
        } else {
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
            float3 picture_color = thumbs.SampleLevel(thumbs_how, float3(uv, max(info.y - 1.0, 0.0)), clamp(h.t * 0.12, 0.0, 6.0)).rgb;
            if (info.y > 0.5) color *= picture_color;
            // Some materials keep their colours as on screen.
            if (info.w > 0.5) color = to_linear(color);
            from = from + dir * h.t + n * (0.003 + h.t * 0.0005);
            if (info.z > 0.5 && paint.w < 0.35 && i < 2) {
                through *= color;
                dir = reflect(dir, n);
            } else {
                float lit = 0.0, nl = saturate(dot(n, sun.xyz));
                if (nl > 0.0) {
                    Hit s;
                    if (!trace(from, sun.xyz, SUN_FAR, true, s)) lit = 1.0;
                }
                float3 around = lerp(sky_light(float3(0, -1, 0), air, bounce, 0.0), sky_light(float3(0, 0.6, 0), air, bounce, 0.0), n.y * 0.5 + 0.5) * bounced.w;
                seen = through * color * (nl * lit * power.x * sun_color(sun.y) + around * 0.75 + lamp_light(from, n, 0.1));
                going = false;
            }
        }
    }
    return seen;
}
