// What ray tracing needs: every mesh as a tree of boxes that the shader can search quickly, and each
// frame a tree of the things in it. Characters bend, so theirs are worked out anew each frame.

#include "render_int.h"
#include <SDL3/SDL_gpu_rays.h>

// A triangle is where it is, then what it looks like.
#define PLACE_FLOATS 12
#define TRI_FLOATS 28
#define THING_FLOATS 20
#define THUMB 256
#define THUMBS 64

// The same as two float4 in rays.hlsli.
typedef struct { float lo[3]; uint32_t start; float hi[3]; uint32_t count; } Box;
_Static_assert(sizeof(Box) == 32, "a box is two float4");

// A tree over one mesh. Its numbers count from 0; they become places in the list when copied there.
typedef struct {
    Box *boxes;
    float *tris;
    // `start` is where its first box is in the list, counted in float4.
    uint32_t box_count, tri_count, start, tris_at;
    // Only for meshes that bend: every corner at rest, its bones, and which corners each triangle uses.
    float *corners, *bones, *bent;
    uint32_t *index;
    uint32_t corner_count;
    // The same for the card's hardware. Several copies of a character bend each in their own way.
    SDL_GPURayMesh **hard;
    uint32_t hard_count, hard_used;
} Tree;

static struct {
    Tree *trees;
    uint32_t tree_count, tree_room, placed;
    // What the GPU reads. The first `still` bytes stay the same; the rest is new every frame.
    uint8_t *data;
    size_t data_room;
    uint32_t used, still;
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *staging;
    uint32_t buffer_room, staging_room;
    bool stale;
    // The things of this frame, and where each is in the world.
    float *things;
    Box *places;
    uint32_t thing_room, thing_count, root;
    SDL_GPUTexture *thumbs;
    uint32_t thumb_count;
    bool thumbs_stale;
} T;

// The card's own ray tracing, which our copy of SDL can reach and others cannot.
#define TRY_FRAMES 120
static struct {
    bool looked, able, on;
    // Frames that went well. Until there are enough, a file says that this is being tried.
    int good;
    SDL_SharedObject *sdl;
    bool (SDLCALL *supported)(SDL_GPUDevice *);
    SDL_GPURayMesh *(SDLCALL *create_mesh)(SDL_GPUDevice *, Uint32, bool);
    bool (SDLCALL *build_mesh)(SDL_GPUCommandBuffer *, SDL_GPURayMesh *, const float *);
    void (SDLCALL *release_mesh)(SDL_GPUDevice *, SDL_GPURayMesh *);
    SDL_GPURayScene *(SDLCALL *create_scene)(SDL_GPUDevice *, Uint32);
    bool (SDLCALL *build_scene)(SDL_GPUCommandBuffer *, SDL_GPURayScene *, const SDL_GPURayThing *, Uint32);
    SDL_GPUBuffer *(SDLCALL *buffer)(SDL_GPURayScene *);
    void (SDLCALL *release_scene)(SDL_GPUDevice *, SDL_GPURayScene *);
    SDL_GPURayScene *scene;
    // One for each thing, and the triangles of those that are built this frame, nine numbers each.
    SDL_GPURayThing *things;
    struct { SDL_GPURayMesh *mesh; size_t from; } *builds;
    float *corners;
    uint32_t scene_room, thing_room, build_count, build_room;
    size_t corner_count, corner_room;
} H;

// ---- Building trees ----

typedef struct { const Box *items; uint32_t *order; Box *boxes; uint32_t count, leaf; } Build;

static void widen(Box *b, const Box *by) {
    for (int k = 0; k < 3; k++) {
        b->lo[k] = SDL_min(b->lo[k], by->lo[k]);
        b->hi[k] = SDL_max(b->hi[k], by->hi[k]);
    }
}

static Box nothing(void) { return (Box){ .lo = { 1e30f, 1e30f, 1e30f }, .hi = { -1e30f, -1e30f, -1e30f } }; }

static float area(const Box *b) {
    float x = b->hi[0] - b->lo[0], y = b->hi[1] - b->lo[1], z = b->hi[2] - b->lo[2];
    return x < 0 ? 0 : x * y + y * z + z * x;
}

static float middle(const Box *b, int k) { return (b->lo[k] + b->hi[k]) * 0.5f; }

// Splits items `first` to `first + count` where rays have the least to do.
static void split(Build *b, uint32_t node, uint32_t first, uint32_t count, int depth) {
    enum { BINS = 12 };
    Box all = nothing(), centres = nothing();
    for (uint32_t i = first; i < first + count; i++) {
        const Box *it = &b->items[b->order[i]];
        widen(&all, it);
        for (int k = 0; k < 3; k++) {
            centres.lo[k] = SDL_min(centres.lo[k], middle(it, k));
            centres.hi[k] = SDL_max(centres.hi[k], middle(it, k));
        }
    }
    all.start = first;
    all.count = count;
    b->boxes[node] = all;
    if (count <= b->leaf) return;
    int axis = -1, cut = 0;
    float best = 1e38f;
    for (int k = 0; k < 3; k++) {
        float span = centres.hi[k] - centres.lo[k];
        if (span <= 0) continue;
        Box bins[BINS];
        uint32_t in[BINS] = { 0 };
        for (int n = 0; n < BINS; n++) bins[n] = nothing();
        for (uint32_t i = first; i < first + count; i++) {
            const Box *it = &b->items[b->order[i]];
            int n = SDL_min((int)((middle(it, k) - centres.lo[k]) / span * BINS), BINS - 1);
            widen(&bins[n], it);
            in[n]++;
        }
        for (int n = 1; n < BINS; n++) {
            Box l = nothing(), r = nothing();
            uint32_t left = 0, right = 0;
            for (int m = 0; m < BINS; m++) {
                if (in[m] == 0) continue;
                widen(m < n ? &l : &r, &bins[m]);
                if (m < n) left += in[m]; else right += in[m];
            }
            float cost = area(&l) * (float)left + area(&r) * (float)right;
            if (left > 0 && right > 0 && cost < best) best = cost, axis = k, cut = n;
        }
    }
    uint32_t half = first + count / 2;
    // The shader remembers up to 32 boxes, so very lopsided trees are split down the middle.
    if (axis >= 0 && depth < 18) {
        float span = centres.hi[axis] - centres.lo[axis];
        uint32_t to = first;
        for (uint32_t i = first; i < first + count; i++) {
            const Box *it = &b->items[b->order[i]];
            if (SDL_min((int)((middle(it, axis) - centres.lo[axis]) / span * BINS), BINS - 1) < cut) {
                uint32_t swap = b->order[to];
                b->order[to++] = b->order[i];
                b->order[i] = swap;
            }
        }
        half = to;
    }
    uint32_t child = b->count;
    b->count += 2;
    b->boxes[node].start = child;
    b->boxes[node].count = 0;
    split(b, child, first, half - first, depth + 1);
    split(b, child + 1, half, first + count - half, depth + 1);
}

// Makes a tree over `count` boxes. `out` needs room for twice as many.
static uint32_t build(const Box *items, uint32_t *order, uint32_t count, uint32_t leaf, Box *out) {
    for (uint32_t i = 0; i < count; i++) order[i] = i;
    Build b = { items, order, out, 1, leaf };
    split(&b, 0, 0, count, 0);
    return b.count;
}

static void write_tri(float *t, const float *a, const float *b, const float *c) {
    for (int k = 0; k < 3; k++) {
        t[k] = a[k];
        t[4 + k] = b[k] - a[k];
        t[8 + k] = c[k] - a[k];
    }
}

static void write_detail(float *d, const float *a, const float *b, const float *c) {
    const float *all[3] = { a, b, c };
    float uv[6], paint[3] = { 0 };
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) {
            d[i * 4 + k] = all[i][3 + k];
            paint[k] += all[i][8 + k] / 3.0f;
        }
        uv[i * 2] = all[i][6];
        uv[i * 2 + 1] = all[i][7];
    }
    d[3] = uv[0], d[7] = uv[1], d[11] = uv[2], d[12] = uv[3], d[13] = uv[4], d[14] = uv[5];
    uint32_t bits = 0;
    for (int k = 0; k < 3; k++) bits |= (uint32_t)(SDL_clamp(paint[k], 0.0f, 1.0f) * 255.0f + 0.5f) << (k * 8);
    SDL_memcpy(&d[15], &bits, 4);
}

static void drop_tree(Tree *t) {
    for (uint32_t i = 0; i < t->hard_count; i++) H.release_mesh(gpu_device(), t->hard[i]);
    SDL_free(t->hard);
    void *all[] = { t->boxes, t->tris, t->corners, t->bones, t->bent, t->index };
    for (size_t i = 0; i < SDL_arraysize(all); i++) SDL_free(all[i]);
    SDL_zerop(t);
}

// Characters are bent by the processor in every frame, so rays see a lighter copy of them.
#define BENT_TRIS 5000

// Joins corners that lie close together and hang on the same bone, until few enough triangles are left.
// Returns how many, or 0 without memory. The arrays keep their size.
static size_t lighten(float *v, float *bones, size_t *corners, uint32_t *index, size_t tris) {
    size_t n = *corners, slots = 1;
    while (slots < n * 2) slots *= 2;
    uint32_t *table = SDL_malloc(slots * sizeof(uint32_t)), *to = SDL_malloc(n * sizeof(uint32_t));
    int32_t (*key)[4] = SDL_malloc(n * sizeof *key);
    size_t left = 0;
    if (table && to && key) {
        Box all = nothing();
        for (size_t i = 0; i < n; i++) {
            const float *p = v + i * CORNER_FLOATS;
            Box point = { .lo = { p[0], p[1], p[2] }, .hi = { p[0], p[1], p[2] } };
            widen(&all, &point);
        }
        float x = all.hi[0] - all.lo[0], y = all.hi[1] - all.lo[1], z = all.hi[2] - all.lo[2];
        float cell = SDL_sqrtf(x * x + y * y + z * z) / 200.0f;
        for (int round = 0; round < 40; round++, cell *= 1.15f) {
            SDL_memset(table, 0xff, slots * sizeof(uint32_t));
            for (size_t i = 0; i < n; i++) {
                const float *p = v + i * CORNER_FLOATS, *w = bones + i * 8;
                int most = 0;
                for (int k = 1; k < 4; k++) if (w[4 + k] > w[4 + most]) most = k;
                for (int k = 0; k < 3; k++) key[i][k] = (int32_t)SDL_floorf((p[k] - all.lo[k]) / cell);
                key[i][3] = (int32_t)w[most];
                uint32_t h = 2166136261u;
                for (int k = 0; k < 4; k++) h = (h ^ (uint32_t)key[i][k]) * 16777619u;
                size_t at = (h ^ h >> 15) & (slots - 1);
                while (table[at] != UINT32_MAX && SDL_memcmp(key[table[at]], key[i], sizeof *key) != 0) at = (at + 1) & (slots - 1);
                if (table[at] == UINT32_MAX) table[at] = (uint32_t)i;
                to[i] = table[at];
            }
            left = 0;
            for (size_t i = 0; i < tris; i++) {
                uint32_t a = to[index[i * 3]], b = to[index[i * 3 + 1]], c = to[index[i * 3 + 2]];
                if (a != b && b != c && c != a) left++;
            }
            if (left <= BENT_TRIS) break;
        }
        // Closes the gaps, in the corners as well.
        uint32_t *place = table;
        SDL_memset(place, 0xff, n * sizeof(uint32_t));
        size_t kept = 0, out = 0;
        for (size_t i = 0; i < tris; i++) {
            uint32_t c[3] = { to[index[i * 3]], to[index[i * 3 + 1]], to[index[i * 3 + 2]] };
            if (c[0] == c[1] || c[1] == c[2] || c[2] == c[0]) continue;
            for (int k = 0; k < 3; k++) {
                place[c[k]] = 0;
                index[out++] = c[k];
            }
        }
        for (size_t i = 0; i < n; i++) {
            if (place[i] == UINT32_MAX) continue;
            SDL_memmove(v + kept * CORNER_FLOATS, v + i * CORNER_FLOATS, CORNER_FLOATS * 4);
            SDL_memmove(bones + kept * 8, bones + i * 8, 32);
            place[i] = (uint32_t)kept++;
        }
        for (size_t i = 0; i < out; i++) index[i] = place[index[i]];
        *corners = kept;
        left = out / 3;
    }
    SDL_free(table);
    SDL_free(to);
    SDL_free(key);
    return left;
}

static uint32_t add_mesh(const float *v, size_t corners, const uint32_t *index, size_t count, const float *bones);

uint32_t rays_add_mesh(const float *v, size_t corners, const uint32_t *index, size_t count, const float *bones) {
    if (!bones || count / 3 <= BENT_TRIS) return add_mesh(v, corners, index, count, bones);
    float *v2 = SDL_malloc(corners * CORNER_FLOATS * 4), *bones2 = SDL_malloc(corners * 32);
    uint32_t *index2 = SDL_malloc(count * 4), tree = 0;
    if (v2 && bones2 && index2) {
        SDL_memcpy(v2, v, corners * CORNER_FLOATS * 4);
        SDL_memcpy(bones2, bones, corners * 32);
        SDL_memcpy(index2, index, count * 4);
        size_t left = lighten(v2, bones2, &corners, index2, count / 3);
        if (left > 0) tree = add_mesh(v2, corners, index2, left * 3, bones2);
    }
    SDL_free(v2);
    SDL_free(bones2);
    SDL_free(index2);
    return tree;
}

static uint32_t add_mesh(const float *v, size_t corners, const uint32_t *index, size_t count, const float *bones) {
    uint32_t tris = (uint32_t)(count / 3);
    if (T.tree_count == T.tree_room) {
        uint32_t room = SDL_max(T.tree_room * 2, 64u);
        Tree *bigger = SDL_realloc(T.trees, room * sizeof(Tree));
        if (!bigger) return 0;
        T.trees = bigger;
        T.tree_room = room;
    }
    Tree t = { .tri_count = tris, .corner_count = (uint32_t)corners };
    Box *items = SDL_malloc(tris * sizeof(Box));
    uint32_t *order = SDL_malloc(tris * sizeof(uint32_t));
    t.boxes = SDL_malloc(((size_t)tris * 2 + 1) * sizeof(Box));
    t.tris = SDL_calloc(tris, TRI_FLOATS * 4);
    t.index = SDL_malloc((size_t)tris * 12);
    if (bones) {
        t.corners = SDL_malloc(corners * CORNER_FLOATS * 4);
        t.bones = SDL_malloc(corners * 32);
        t.bent = SDL_malloc(corners * CORNER_FLOATS * 4);
    }
    if (!items || !order || !t.boxes || !t.tris || !t.index || (bones && (!t.corners || !t.bones || !t.bent))) {
        SDL_free(items);
        SDL_free(order);
        drop_tree(&t);
        return 0;
    }
    for (uint32_t i = 0; i < tris; i++) {
        items[i] = nothing();
        for (int c = 0; c < 3; c++) {
            const float *p = v + index[i * 3 + c] * CORNER_FLOATS;
            Box point = { .lo = { p[0], p[1], p[2] }, .hi = { p[0], p[1], p[2] } };
            widen(&items[i], &point);
        }
    }
    t.box_count = build(items, order, tris, 4, t.boxes);
    for (uint32_t i = 0; i < tris; i++) {
        const uint32_t *from = index + order[i] * 3;
        const float *a = v + from[0] * CORNER_FLOATS, *b = v + from[1] * CORNER_FLOATS, *c = v + from[2] * CORNER_FLOATS;
        SDL_memcpy(t.index + i * 3, from, 12);
        write_tri(t.tris + i * TRI_FLOATS, a, b, c);
        write_detail(t.tris + i * TRI_FLOATS + PLACE_FLOATS, a, b, c);
    }
    SDL_free(items);
    SDL_free(order);
    if (bones) {
        SDL_memcpy(t.corners, v, corners * CORNER_FLOATS * 4);
        SDL_memcpy(t.bent, v, corners * CORNER_FLOATS * 4);
        SDL_memcpy(t.bones, bones, corners * 32);
    } else {
        SDL_free(t.index);
        t.index = NULL;
    }
    T.trees[T.tree_count] = t;
    return ++T.tree_count;
}

// ---- Pictures for mirrors ----

static uint32_t keep_picture(SDL_GPUTexture *from, uint32_t w, uint32_t h, uint32_t levels) {
    SDL_GPUDevice *gpu = gpu_device();
    if (!T.thumbs) {
        T.thumbs = SDL_CreateGPUTexture(gpu, &(SDL_GPUTextureCreateInfo){
            .type = SDL_GPU_TEXTURETYPE_2D_ARRAY, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
            .width = THUMB, .height = THUMB, .layer_count_or_depth = THUMBS, .num_levels = 9,
        });
    }
    // With too many pictures, the rest look plain in mirrors.
    if (!from || !T.thumbs || T.thumb_count == THUMBS) return 0;
    uint32_t level = 0;
    while (level + 1 < levels && SDL_min(w, h) >> (level + 1) >= THUMB) level++;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (!cmd) return 0;
    SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
        .source = { .texture = from, .mip_level = level, .w = SDL_max(w >> level, 1u), .h = SDL_max(h >> level, 1u) },
        .destination = { .texture = T.thumbs, .layer_or_depth_plane = T.thumb_count, .w = THUMB, .h = THUMB },
        .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR,
    });
    SDL_SubmitGPUCommandBuffer(cmd);
    T.thumbs_stale = true;
    return ++T.thumb_count;
}

// ---- Picking things with the mouse ----

static bool enters(const Box *b, const float *o, const float *d, float best) {
    float from = 0, to = best;
    for (int k = 0; k < 3; k++) {
        if (SDL_fabsf(d[k]) < 1e-12f) {
            if (o[k] < b->lo[k] || o[k] > b->hi[k]) return false;
            continue;
        }
        float a = (b->lo[k] - o[k]) / d[k], c = (b->hi[k] - o[k]) / d[k];
        from = SDL_max(from, SDL_min(a, c));
        to = SDL_min(to, SDL_max(a, c));
    }
    return from <= to;
}

float rays_hit(uint32_t tree, const float *o, const float *d, float best) {
    if (tree == 0 || tree > T.tree_count) return best;
    const Tree *t = &T.trees[tree - 1];
    uint32_t stack[64], depth = 1;
    stack[0] = 0;
    while (depth > 0) {
        const Box *b = &t->boxes[stack[--depth]];
        if (!enters(b, o, d, best)) continue;
        if (b->count == 0) {
            if (depth + 2 <= SDL_arraysize(stack)) stack[depth++] = b->start, stack[depth++] = b->start + 1;
            continue;
        }
        for (uint32_t i = b->start; i < b->start + b->count; i++) {
            const float *v = t->tris + i * TRI_FLOATS, *e = v + 4, *f = v + 8;
            float p[3] = { d[1] * f[2] - d[2] * f[1], d[2] * f[0] - d[0] * f[2], d[0] * f[1] - d[1] * f[0] };
            float det = e[0] * p[0] + e[1] * p[1] + e[2] * p[2];
            if (SDL_fabsf(det) < 1e-14f) continue;
            float s[3] = { o[0] - v[0], o[1] - v[1], o[2] - v[2] };
            float a = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            float q[3] = { s[1] * e[2] - s[2] * e[1], s[2] * e[0] - s[0] * e[2], s[0] * e[1] - s[1] * e[0] };
            float c = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det, far = (f[0] * q[0] + f[1] * q[1] + f[2] * q[2]) / det;
            if (a >= 0 && c >= 0 && a + c <= 1 && far > 0 && far < best) best = far;
        }
    }
    return best;
}

bool rays_box(uint32_t tree, float *lo, float *hi) {
    if (tree == 0 || tree > T.tree_count) return false;
    SDL_memcpy(lo, T.trees[tree - 1].boxes[0].lo, 12);
    SDL_memcpy(hi, T.trees[tree - 1].boxes[0].hi, 12);
    return true;
}

// ---- Each frame ----

// Room at the end of the list for this many bytes more, or NULL.
static void *add(size_t bytes) {
    if (T.used + bytes > UINT32_MAX / 4) return SDL_SetError("too much for ray tracing in one frame"), NULL;
    if (T.used + bytes > T.data_room) {
        size_t room = SDL_max((T.used + bytes) * 3 / 2, 65536);
        uint8_t *bigger = SDL_realloc(T.data, room);
        if (!bigger) return NULL;
        T.data = bigger;
        T.data_room = room;
    }
    void *at = T.data + T.used;
    T.used += (uint32_t)bytes;
    return at;
}

// Copies boxes to the end of the list. `items` is where what they hold starts, and `each` its size.
static bool place_boxes(const Box *boxes, uint32_t count, uint32_t items, uint32_t each) {
    uint32_t start = T.used / 16;
    Box *b = add(count * sizeof(Box));
    if (!b) return false;
    SDL_memcpy(b, boxes, count * sizeof(Box));
    for (uint32_t i = 0; i < count; i++) b[i].start = b[i].count > 0 ? items + b[i].start * each : start + b[i].start * 2;
    return true;
}

static bool place_tree(Tree *t) {
    size_t size = (size_t)t->tri_count * TRI_FLOATS * 4;
    uint32_t items = T.used / 16;
    void *tris = add(size);
    if (!tris) return false;
    SDL_memcpy(tris, t->tris, size);
    t->tris_at = items;
    t->start = T.used / 16;
    // The hardware has boxes of its own.
    if (H.on && t->bones) return true;
    return place_boxes(t->boxes, t->box_count, items, TRI_FLOATS / 4);
}

// Asks for a file that stays behind when the game crashes while it tries the hardware.
static void trying(char *name, size_t cap) {
    char *folder = SDL_GetPrefPath("Blood Games", "Engine");
    SDL_snprintf(name, cap, "%strying-hardware-rays", folder ? folder : "");
    SDL_free(folder);
}

void rays_give_up(const char *why) {
    char name[1024];
    SDL_Log("Hardware ray tracing is off: %s", why);
    H.able = H.on = false;
    trying(name, sizeof name);
    SDL_RemovePath(name);
}

bool rays_can_be_hard(void) {
    if (H.looked || !gpu_device()) return H.able;
    H.looked = true;
#ifdef SDL_PLATFORM_WINDOWS
    H.sdl = SDL_LoadObject("SDL3.dll");
#elif defined(SDL_PLATFORM_APPLE)
    return false; // Only Shonit's own SDL can, and only for DirectX and Vulkan.
#else
    H.sdl = SDL_LoadObject("libSDL3.so.0");
#endif
    struct { void **to; const char *name; } all[] = {
        { (void **)&H.supported, "SDL_GPUSupportsRayScenes" }, { (void **)&H.create_mesh, "SDL_CreateGPURayMesh" },
        { (void **)&H.build_mesh, "SDL_BuildGPURayMesh" }, { (void **)&H.release_mesh, "SDL_ReleaseGPURayMesh" },
        { (void **)&H.create_scene, "SDL_CreateGPURayScene" }, { (void **)&H.build_scene, "SDL_BuildGPURayScene" },
        { (void **)&H.buffer, "SDL_GetGPURaySceneBuffer" }, { (void **)&H.release_scene, "SDL_ReleaseGPURayScene" },
    };
    for (size_t i = 0; i < SDL_arraysize(all); i++) {
        SDL_FunctionPointer f = H.sdl ? SDL_LoadFunction(H.sdl, all[i].name) : NULL;
        if (!f) return false;
        SDL_memcpy(all[i].to, &f, sizeof f);
    }
    H.able = H.supported(gpu_device());
    char name[1024];
    trying(name, sizeof name);
    if (H.able && SDL_GetPathInfo(name, NULL)) rays_give_up("the game stopped the last time it was tried. It will be tried again at the next start");
    return H.able;
}

// Counts how often it went well, and leaves a file behind until it is sure.
static void tried(void) {
    char name[1024];
    if (H.good > TRY_FRAMES) return;
    if (H.good == 0 || H.good == TRY_FRAMES) trying(name, sizeof name);
    if (H.good == 0) SDL_SaveFile(name, "1", 1);
    if (H.good == TRY_FRAMES) SDL_RemovePath(name);
    H.good++;
}

bool rays_begin(bool hard) {
    H.on = hard && H.able;
    H.build_count = 0;
    H.corner_count = 0;
    for (uint32_t i = 0; i < T.tree_count; i++) T.trees[i].hard_used = 0;
    if (T.placed != T.tree_count) {
        T.used = 0;
        for (uint32_t i = 0; i < T.tree_count; i++) if (!T.trees[i].bones && !place_tree(&T.trees[i])) return false;
        T.still = T.used;
        T.stale = true;
        T.placed = T.tree_count;
    }
    T.used = T.still;
    T.thing_count = 0;
    return true;
}

// Bends a character's mesh, then lets every box grow or shrink to fit. The tree keeps its shape.
static void bend(Tree *t, const float *pose) {
    for (uint32_t i = 0; i < t->corner_count; i++) {
        const float *v = t->corners + i * CORNER_FLOATS, *w = t->bones + i * 8;
        float *o = t->bent + i * CORNER_FLOATS, m[12] = { 0 };
        for (int k = 0; k < 4; k++) {
            if (w[4 + k] == 0) continue;
            const float *bone = pose + (uint32_t)w[k] * BONE_FLOATS;
            for (int n = 0; n < 12; n++) m[n] += bone[n] * w[4 + k];
        }
        for (int r = 0; r < 3; r++) {
            o[r] = m[r * 4] * v[0] + m[r * 4 + 1] * v[1] + m[r * 4 + 2] * v[2] + m[r * 4 + 3];
            o[3 + r] = m[r * 4] * v[3] + m[r * 4 + 1] * v[4] + m[r * 4 + 2] * v[5];
        }
    }
    for (uint32_t i = 0; i < t->tri_count; i++) {
        const float *c[3];
        for (int k = 0; k < 3; k++) c[k] = t->bent + t->index[i * 3 + k] * CORNER_FLOATS;
        write_tri(t->tris + i * TRI_FLOATS, c[0], c[1], c[2]);
        for (int k = 0; k < 3; k++) SDL_memcpy(t->tris + i * TRI_FLOATS + PLACE_FLOATS + k * 4, c[k] + 3, 12);
    }
    if (H.on) return;
    // Boxes inside others come later in the list, so going backwards finds them ready.
    for (uint32_t i = t->box_count; i-- > 0;) {
        Box *b = &t->boxes[i], sum = nothing();
        if (b->count == 0) {
            widen(&sum, &t->boxes[b->start]);
            widen(&sum, &t->boxes[b->start + 1]);
        }
        for (uint32_t n = b->start; n < b->start + b->count; n++) {
            for (int c = 0; c < 3; c++) {
                const float *p = t->bent + t->index[n * 3 + (uint32_t)c] * CORNER_FLOATS;
                Box point = { .lo = { p[0], p[1], p[2] }, .hi = { p[0], p[1], p[2] } };
                widen(&sum, &point);
            }
        }
        SDL_memcpy(b->lo, sum.lo, 12);
        SDL_memcpy(b->hi, sum.hi, 12);
    }
}

// Finds or makes the hardware's copy of a mesh. New ones, and all that bend, are built in rays_send.
static SDL_GPURayMesh *hard_mesh(Tree *t) {
    uint32_t at = t->bones ? t->hard_used++ : 0;
    bool fresh = at == t->hard_count;
    if (fresh) {
        SDL_GPURayMesh **more = SDL_realloc(t->hard, (at + 1) * sizeof *more);
        if (!more) return NULL;
        t->hard = more;
        t->hard[at] = H.create_mesh(gpu_device(), t->tri_count, t->bones != NULL);
        if (!t->hard[at]) return NULL;
        t->hard_count++;
    }
    if (!fresh && !t->bones) return t->hard[at];
    if (H.build_count == H.build_room) {
        uint32_t room = SDL_max(H.build_room * 2, 64u);
        void *more = SDL_realloc(H.builds, room * sizeof *H.builds);
        if (!more) return NULL;
        H.builds = more;
        H.build_room = room;
    }
    size_t need = H.corner_count + (size_t)t->tri_count * 9;
    if (need > H.corner_room) {
        float *more = SDL_realloc(H.corners, need * 3 / 2 * sizeof(float));
        if (!more) return NULL;
        H.corners = more;
        H.corner_room = need * 3 / 2;
    }
    float *to = H.corners + H.corner_count;
    for (uint32_t i = 0; i < t->tri_count; i++, to += 9) {
        const float *v = t->tris + i * TRI_FLOATS;
        for (int k = 0; k < 3; k++) {
            to[k] = v[k];
            to[3 + k] = v[k] + v[4 + k];
            to[6 + k] = v[k] + v[8 + k];
        }
    }
    H.builds[H.build_count].mesh = t->hard[at];
    H.builds[H.build_count++].from = H.corner_count;
    H.corner_count = need;
    return t->hard[at];
}

static bool add_hard_thing(Tree *t, const float *copy, uint32_t number) {
    if (number >= H.thing_room) {
        uint32_t room = SDL_max(H.thing_room * 2, 256u);
        SDL_GPURayThing *more = SDL_realloc(H.things, room * sizeof *more);
        if (!more) return false;
        H.things = more;
        H.thing_room = room;
    }
    SDL_GPURayThing *it = &H.things[number];
    // The matrix comes column by column and leaves row by row.
    for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) it->rows[r * 4 + c] = copy[c * 4 + r];
    it->number = number;
    it->mesh = hard_mesh(t);
    return it->mesh != NULL;
}

bool rays_add_thing(uint32_t tree, const float *copy, const float *pose, Material *m) {
    if (tree == 0) return true;
    Tree *t = &T.trees[tree - 1];
    // Only the 3x3 part turns and stretches. Something squashed flat has no way back and is left out.
    const float *x = copy, *y = copy + 4, *z = copy + 8, *o = copy + 12;
    float r[3][3] = {
        { y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0] },
        { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] },
        { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] },
    };
    float det = x[0] * r[0][0] + x[1] * r[0][1] + x[2] * r[0][2];
    if (SDL_fabsf(det) < 1e-20f) return true;
    if (t->bones) {
        if (!pose) return true;
        bend(t, pose);
        if (!place_tree(t)) return false;
    }
    if (T.thing_count == T.thing_room) {
        uint32_t room = SDL_max(T.thing_room * 2, 256u);
        Box *places = SDL_realloc(T.places, room * sizeof(Box));
        if (places) T.places = places;
        float *things = SDL_realloc(T.things, room * THING_FLOATS * 4);
        if (things) T.things = things;
        if (!places || !things) return false;
        T.thing_room = room;
    }
    if (!m->thumb_tried && m->color) {
        m->thumb = keep_picture(m->color, m->w, m->h, m->levels);
        m->thumb_tried = true;
    }
    float *to = T.things + T.thing_count * THING_FLOATS;
    for (int k = 0; k < 3; k++) {
        for (int c = 0; c < 3; c++) to[k * 4 + c] = r[k][c] / det;
        to[k * 4 + 3] = -(to[k * 4] * o[0] + to[k * 4 + 1] * o[1] + to[k * 4 + 2] * o[2]);
    }
    SDL_memcpy(&to[12], H.on ? &t->tris_at : &t->start, 4);
    to[13] = (float)m->thumb;
    to[14] = m->real ? m->metal : -1.0f;
    to[15] = m->as_shown ? 1.0f : 0.0f;
    for (int k = 0; k < 3; k++) to[16 + k] = m->base[k] * copy[16 + k];
    to[19] = m->rough;
    if (H.on) return add_hard_thing(t, copy, T.thing_count++);
    // The box around the turned box.
    Box *place = &T.places[T.thing_count++];
    *place = nothing();
    for (int corner = 0; corner < 8; corner++) {
        float p[3], w[3];
        for (int k = 0; k < 3; k++) p[k] = corner >> k & 1 ? t->boxes[0].hi[k] : t->boxes[0].lo[k];
        for (int k = 0; k < 3; k++) w[k] = x[k] * p[0] + y[k] * p[1] + z[k] * p[2] + o[k];
        Box point = { .lo = { w[0], w[1], w[2] }, .hi = { w[0], w[1], w[2] } };
        widen(place, &point);
    }
    return true;
}

static bool send(SDL_GPUCopyPass *pass) {
    SDL_GPUDevice *gpu = gpu_device();
    if (T.used > T.buffer_room) {
        uint32_t room = T.used + T.used / 2;
        SDL_GPUBuffer *bigger = SDL_CreateGPUBuffer(gpu, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = room });
        if (!bigger) return false;
        SDL_ReleaseGPUBuffer(gpu, T.buffer);
        T.buffer = bigger;
        T.buffer_room = room;
        T.stale = true;
    }
    uint32_t from = T.stale ? 0 : T.still, size = T.used - from;
    // The first time everything goes at once. After that a small one will do.
    if (size > T.staging_room || T.staging_room > size * 4 + 1048576) {
        SDL_GPUTransferBuffer *bigger = SDL_CreateGPUTransferBuffer(gpu, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size + size / 2 });
        if (!bigger) return false;
        SDL_ReleaseGPUTransferBuffer(gpu, T.staging);
        T.staging = bigger;
        T.staging_room = size + size / 2;
    }
    void *to = SDL_MapGPUTransferBuffer(gpu, T.staging, true);
    if (!to) return false;
    SDL_memcpy(to, T.data + from, size);
    SDL_UnmapGPUTransferBuffer(gpu, T.staging);
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = T.staging }, &(SDL_GPUBufferRegion){ .buffer = T.buffer, .offset = from, .size = size }, false);
    T.stale = false;
    return true;
}

// Lets the card build its own trees.
static bool build_hard(SDL_GPUCommandBuffer *cmd) {
    SDL_GPUDevice *gpu = gpu_device();
    tried();
    if (!H.scene || T.thing_count > H.scene_room) {
        uint32_t room = SDL_max(T.thing_count * 3 / 2, 256u);
        SDL_GPURayScene *bigger = H.create_scene(gpu, room);
        if (!bigger) return false;
        if (H.scene) H.release_scene(gpu, H.scene);
        H.scene = bigger;
        H.scene_room = room;
    }
    for (uint32_t i = 0; i < H.build_count; i++) if (!H.build_mesh(cmd, H.builds[i].mesh, H.corners + H.builds[i].from)) return false;
    return H.build_scene(cmd, H.scene, H.things, T.thing_count);
}

// Builds the tree of things and sends everything new to the GPU.
bool rays_send(SDL_GPUCommandBuffer *cmd) {
    if (H.on && !build_hard(cmd)) return false;
    uint32_t n = T.thing_count, items = T.used / 16, count = 1;
    uint32_t *order = SDL_malloc((n + 1) * sizeof(uint32_t));
    Box *tree = SDL_malloc(((size_t)n * 2 + 1) * sizeof(Box));
    float *things = n > 0 ? add((size_t)n * THING_FLOATS * 4) : NULL;
    bool ok = order && tree && (things || n == 0);
    if (ok && H.on) {
        // Each thing's number is its place, and there are no boxes to send.
        if (n > 0) SDL_memcpy(things, T.things, (size_t)n * THING_FLOATS * 4);
        count = 0;
    } else if (ok && n == 0) {
        // One box that nothing can hit.
        tree[0] = nothing();
        tree[0].count = 1;
    } else if (ok) {
        count = build(T.places, order, n, 1, tree);
        for (uint32_t i = 0; i < n; i++) SDL_memcpy(things + i * THING_FLOATS, T.things + order[i] * THING_FLOATS, THING_FLOATS * 4);
    }
    T.root = H.on ? items : T.used / 16;
    ok = ok && place_boxes(tree, count, items, THING_FLOATS / 4);
    SDL_free(order);
    SDL_free(tree);
    if (!ok) return false;
    if (!T.thumbs) keep_picture(NULL, 1, 1, 1);
    if (T.thumbs && T.thumbs_stale) SDL_GenerateMipmapsForGPUTexture(cmd, T.thumbs);
    T.thumbs_stale = false;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    ok = T.thumbs && send(pass);
    SDL_EndGPUCopyPass(pass);
    return ok;
}

uint32_t rays_root(void) { return T.root; }

SDL_GPUTexture *rays_thumbs(void) { return T.thumbs; }

void rays_bind(SDL_GPURenderPass *pass) {
    SDL_GPUBuffer *both[2] = { T.buffer, H.on ? H.buffer(H.scene) : NULL };
    SDL_BindGPUFragmentStorageBuffers(pass, 0, both, H.on ? 2 : 1);
}

void rays_close(bool well) {
    SDL_GPUDevice *gpu = gpu_device();
    SDL_ReleaseGPUBuffer(gpu, T.buffer);
    SDL_ReleaseGPUTransferBuffer(gpu, T.staging);
    SDL_ReleaseGPUTexture(gpu, T.thumbs);
    for (uint32_t i = 0; i < T.tree_count; i++) drop_tree(&T.trees[i]);
    if (H.scene) H.release_scene(gpu, H.scene);
    if (well && H.good > 0 && H.good <= TRY_FRAMES) {
        char name[1024];
        trying(name, sizeof name);
        SDL_RemovePath(name);
    }
    if (H.sdl) SDL_UnloadObject(H.sdl);
    void *all[] = { T.trees, T.data, T.things, T.places, H.things, H.builds, H.corners };
    for (size_t i = 0; i < SDL_arraysize(all); i++) SDL_free(all[i]);
    SDL_zero(T);
    SDL_zero(H);
}
