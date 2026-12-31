// Model files (.glb and .gltf): meshes, materials, pictures, bones and animations.
// Everything a game needs is copied out while loading, so the file itself does not stay in memory.

#include "old_glibc.h"
#include "render_int.h"
#define CGLTF_IMPLEMENTATION
#define _CRT_SECURE_NO_WARNINGS
#include "vendor/cgltf/cgltf.h"

#define MAX_MODELS 256
#define MAX_PICTURE 2048
// Characters are looked at from close by.
#define MAX_CHARACTER_PICTURE 4096

typedef struct { float move[3], turn[4], size[3]; float fixed[16]; bool is_fixed; int parent; } Joint;
typedef struct { uint32_t joint; float undo[16]; } Bone;
typedef enum { MOVE, TURN, SIZE } What;
typedef struct { uint32_t joint, count; What what; bool steps; float *times, *values; } Track;
typedef struct { char *name; float seconds; Track *tracks; uint32_t track_count; } Clip;

typedef struct {
    Part *parts;
    Material *materials;
    SDL_GPUTexture **pictures;
    // Every node of the file, with parents before children.
    Joint *joints;
    // What corners can hang on: the joints of skins, and the nodes that carry stiff parts.
    Bone *bones;
    Clip *clips;
    uint32_t part_count, material_count, picture_count, joint_count, bone_count, clip_count;
    // Fits the model to the height the game asked for.
    float fit[16];
    // Room for working out a pose.
    Joint *now, *before, *top;
    bool *in_top;
    char **names;
    float *worlds;
} Model;

static struct { Model all[MAX_MODELS]; uint32_t count; } M;

static const float SAME[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

static void times(const float *a, const float *b, float *out) {
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 4; k++)
            r[c * 4 + k] = a[k] * b[c * 4] + a[4 + k] * b[c * 4 + 1] + a[8 + k] * b[c * 4 + 2] + a[12 + k] * b[c * 4 + 3];
    SDL_memcpy(out, r, sizeof r);
}

static void apply(const float *m, const float *p, float *out) {
    float r[3];
    for (int k = 0; k < 3; k++) r[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
    SDL_memcpy(out, r, sizeof r);
}

static void joint_matrix(const Joint *j, float *m) {
    if (j->is_fixed) {
        SDL_memcpy(m, j->fixed, sizeof j->fixed);
        return;
    }
    float x = j->turn[0], y = j->turn[1], z = j->turn[2], w = j->turn[3];
    float r[9] = {
        1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
        2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
        2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y),
    };
    for (int c = 0; c < 3; c++) {
        for (int k = 0; k < 3; k++) m[c * 4 + k] = r[c * 3 + k] * j->size[c];
        m[c * 4 + 3] = 0;
        m[12 + c] = j->move[c];
    }
    m[15] = 1;
}

// `bent` is a joint to turn by `lean` radians about the model's own sideways axis, or -1.
static void find_worlds(const Model *m, const Joint *pose, int bent, float lean) {
    for (uint32_t i = 0; i < m->joint_count; i++) {
        float here[16];
        joint_matrix(&pose[i], here);
        times(pose[i].parent < 0 ? SAME : m->worlds + pose[i].parent * 16, here, m->worlds + i * 16);
        if ((int)i == bent) {
            // Around the joint itself, so that it stays where it is.
            float *w = m->worlds + i * 16, c = SDL_cosf(lean), s = SDL_sinf(lean);
            for (int k = 0; k < 3; k++) {
                float y = w[k * 4 + 1], z = w[k * 4 + 2];
                w[k * 4 + 1] = c * y - s * z;
                w[k * 4 + 2] = s * y + c * z;
            }
        }
    }
}

// Turns `a` towards `b` the short way round.
static void turn_between(const float *a, const float *b, float mix, float *out) {
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float sign = dot < 0 ? -1.0f : 1.0f, len = 0;
    float r[4];
    for (int k = 0; k < 4; k++) {
        r[k] = a[k] * (1 - mix) + b[k] * mix * sign;
        len += r[k] * r[k];
    }
    len = SDL_sqrtf(len);
    for (int k = 0; k < 4; k++) out[k] = len > 0 ? r[k] / len : a[k];
}

static void sample(const Model *m, int clip, float time, bool hold, Joint *pose) {
    SDL_memcpy(pose, m->joints, m->joint_count * sizeof(Joint));
    if (clip < 0 || (uint32_t)clip >= m->clip_count) return;
    const Clip *c = &m->clips[clip];
    if (c->seconds > 0 && !hold) {
        time = SDL_fmodf(time, c->seconds);
        if (time < 0) time += c->seconds;
    }
    for (uint32_t i = 0; i < c->track_count; i++) {
        const Track *t = &c->tracks[i];
        uint32_t width = t->what == TURN ? 4 : 3, low = 0, high = t->count - 1;
        // Halve the range until `low` and `high` are neighbours around `time`.
        while (high - low > 1) {
            uint32_t middle = (low + high) / 2;
            if (t->times[middle] <= time) low = middle; else high = middle;
        }
        float span = t->times[high] - t->times[low];
        float mix = span > 0 ? SDL_clamp((time - t->times[low]) / span, 0.0f, 1.0f) : 0.0f;
        if (t->steps) mix = mix < 1 ? 0.0f : 1.0f;
        const float *a = t->values + low * width, *b = t->values + high * width;
        Joint *j = &pose[t->joint];
        j->is_fixed = false;
        if (t->what == TURN) {
            turn_between(a, b, mix, j->turn);
        } else {
            float *to = t->what == MOVE ? j->move : j->size;
            for (int k = 0; k < 3; k++) to[k] = a[k] + (b[k] - a[k]) * mix;
        }
    }
}

uint32_t model_parts(uint32_t model, const Part **parts) {
    if (model == 0 || model > M.count) return 0;
    *parts = M.all[model - 1].parts;
    return M.all[model - 1].part_count;
}

uint32_t model_bones(uint32_t model) { return model == 0 || model > M.count ? 0 : M.all[model - 1].bone_count; }

// Seven numbers of a motion: a clip, its time and whether it holds at its end, the same for the one
// before, and how far the change between them has come. The result is in `pose`.
static void play(const Model *m, const float *n, Joint *pose, Joint *spare) {
    sample(m, (int)n[0], n[1], n[2] != 0, pose);
    if (n[6] >= 1.0f) return;
    sample(m, (int)n[3], n[4], n[5] != 0, spare);
    for (uint32_t i = 0; i < m->joint_count; i++) {
        Joint *a = &spare[i], *b = &pose[i];
        if (b->is_fixed) continue;
        turn_between(a->turn, b->turn, n[6], b->turn);
        for (int k = 0; k < 3; k++) {
            b->move[k] = a->move[k] + (b->move[k] - a->move[k]) * n[6];
            b->size[k] = a->size[k] + (b->size[k] - a->size[k]) * n[6];
        }
    }
}

void model_pose(uint32_t model, const float *motion, int upper, const float *upper_motion, float lean, float *out) {
    const Model *m = &M.all[model - 1];
    play(m, motion, m->now, m->before);
    if (upper >= 0 && (uint32_t)upper < m->joint_count) {
        // That joint and everything on it follow the second motion. Joints come after what they hang on.
        play(m, upper_motion, m->top, m->before);
        for (uint32_t i = 0; i < m->joint_count; i++) {
            m->in_top[i] = i == (uint32_t)upper || (m->joints[i].parent >= 0 && m->in_top[m->joints[i].parent]);
            if (m->in_top[i]) m->now[i] = m->top[i];
        }
    }
    find_worlds(m, m->now, lean != 0 ? upper : -1, lean);
    for (uint32_t i = 0; i < m->bone_count; i++) {
        float to[16];
        times(m->worlds + m->bones[i].joint * 16, m->bones[i].undo, to);
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) out[i * BONE_FLOATS + r * 4 + c] = to[c * 4 + r];
    }
}

// The number of the joint with this name, or -1.
int32_t render_joint(uint32_t model, const uint8_t *name, size_t len) {
    if (model == 0 || model > M.count) return -1;
    const Model *m = &M.all[model - 1];
    for (uint32_t i = 0; i < m->joint_count; i++) {
        if (m->names[i] && SDL_strlen(m->names[i]) == len && SDL_memcmp(m->names[i], name, len) == 0) return (int32_t)i;
    }
    SDL_SetError("a model has no part called \"%.*s\"", (int)SDL_min(len, 60), (const char *)name);
    return -1;
}

// The number of the clip with this name, or -1.
int32_t render_clip(uint32_t model, const uint8_t *name, size_t len) {
    if (model == 0 || model > M.count) return -1;
    const Model *m = &M.all[model - 1];
    for (uint32_t i = 0; i < m->clip_count; i++) {
        if (SDL_strlen(m->clips[i].name) == len && SDL_memcmp(m->clips[i].name, name, len) == 0) return (int32_t)i;
    }
    char all[384] = "";
    for (uint32_t i = 0; i < m->clip_count; i++) {
        if (i > 0) SDL_strlcat(all, ", ", sizeof all);
        SDL_strlcat(all, m->clips[i].name, sizeof all);
    }
    SDL_SetError("a model has no animation called \"%.*s\". It has: %s", (int)SDL_min(len, 60), (const char *)name, m->clip_count > 0 ? all : "none");
    return -1;
}

static void drop_model(Model *m) {
    for (uint32_t i = 0; i < m->picture_count; i++) if (m->pictures[i]) SDL_ReleaseGPUTexture(gpu_device(), m->pictures[i]);
    for (uint32_t i = 0; i < m->clip_count; i++) {
        for (uint32_t t = 0; t < m->clips[i].track_count; t++) {
            SDL_free(m->clips[i].tracks[t].times);
            SDL_free(m->clips[i].tracks[t].values);
        }
        SDL_free(m->clips[i].tracks);
        SDL_free(m->clips[i].name);
    }
    if (m->names) for (uint32_t i = 0; i < m->joint_count; i++) SDL_free(m->names[i]);
    void *all[] = { m->parts, m->materials, m->pictures, m->joints, m->bones, m->clips, m->now, m->before, m->worlds, m->top, m->in_top, m->names };
    for (size_t i = 0; i < SDL_arraysize(all); i++) SDL_free(all[i]);
    SDL_zerop(m);
}

void models_close(void) {
    for (uint32_t i = 0; i < M.count; i++) drop_model(&M.all[i]);
    M.count = 0;
}

// ---- Loading ----

// A picture as one material uses it. Colours are stored so that the GPU turns them into linear light.
typedef struct { const cgltf_image *image; bool is_color; uint8_t *pixels; int w, h; char why[160]; } Wanted;
typedef struct { Wanted *all; int count; SDL_AtomicInt next; const char *folder; int most; } Work;

static int SDLCALL decode_some(void *data) {
    Work *work = data;
    for (int i; (i = SDL_AddAtomicInt(&work->next, 1)) < work->count;) {
        Wanted *p = &work->all[i];
        const void *file = NULL;
        void *loaded = NULL;
        size_t size = 0;
        if (p->image->buffer_view) {
            file = cgltf_buffer_view_data(p->image->buffer_view);
            size = p->image->buffer_view->size;
        } else if (p->image->uri && SDL_strncmp(p->image->uri, "data:", 5) != 0) {
            char path[1024];
            SDL_snprintf(path, sizeof path, "%s%s", work->folder, p->image->uri);
            file = loaded = load_file(path, &size);
        }
        if (file) p->pixels = decode_picture(file, size, work->most, &p->w, &p->h);
        if (!p->pixels) SDL_strlcpy(p->why, file ? SDL_GetError() : "it is missing", sizeof p->why);
        SDL_free(loaded);
    }
    return 0;
}

static void decode_all(Work *work) {
    SDL_Thread *helpers[7] = { 0 };
    int more = SDL_min(SDL_min(work->count, SDL_GetNumLogicalCPUCores()) - 1, (int)SDL_arraysize(helpers));
    for (int i = 0; i < more; i++) helpers[i] = SDL_CreateThread(decode_some, "pictures", work);
    decode_some(work);
    for (int i = 0; i < more; i++) SDL_WaitThread(helpers[i], NULL);
}

static int want_picture(Work *work, const cgltf_texture_view *view, bool is_color) {
    if (!view->texture || !view->texture->image) return -1;
    for (int i = 0; i < work->count; i++) if (work->all[i].image == view->texture->image && work->all[i].is_color == is_color) return i;
    work->all[work->count] = (Wanted){ .image = view->texture->image, .is_color = is_color };
    return work->count++;
}

static uint32_t levels_of(const Wanted *p) {
    uint32_t levels = 1;
    for (int side = SDL_max(p->w, p->h); side > 1; side /= 2) levels++;
    return levels;
}

static SDL_GPUTexture *send_picture(const Wanted *p) {
    uint32_t levels = levels_of(p);
    SDL_GPUTexture *t = SDL_CreateGPUTexture(gpu_device(), &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = p->is_color ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        // Making the smaller levels draws into them.
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = (uint32_t)p->w, .height = (uint32_t)p->h, .layer_count_or_depth = 1, .num_levels = levels,
    });
    if (t && gpu_upload(p->pixels, (uint32_t)(p->w * p->h) * 4, NULL, t, (uint32_t)p->w, (uint32_t)p->h, levels > 1)) return t;
    if (t) SDL_ReleaseGPUTexture(gpu_device(), t);
    return NULL;
}

static bool load_materials(Model *m, const cgltf_data *d, const char *folder) {
    m->material_count = (uint32_t)d->materials_count + 1;
    m->materials = SDL_calloc(m->material_count, sizeof(Material));
    Work work = { .all = SDL_calloc(d->materials_count * 3 + 1, sizeof(Wanted)), .folder = folder, .most = d->skins_count ? MAX_CHARACTER_PICTURE : MAX_PICTURE };
    int (*uses)[3] = SDL_calloc(m->material_count, sizeof *uses);
    if (!m->materials || !work.all || !uses) {
        SDL_free(work.all);
        SDL_free(uses);
        return false;
    }
    // The last one is for parts without a material.
    m->materials[m->material_count - 1] = (Material){ .base = { 1, 1, 1, 1 }, .rough = 1, .bump = 1, .real = true };
    for (size_t i = 0; i < d->materials_count; i++) {
        const cgltf_material *from = &d->materials[i];
        Material *to = &m->materials[i];
        *to = (Material){ .base = { 1, 1, 1, 1 }, .rough = 1, .bump = 1, .real = true, .two_sided = from->double_sided };
        uses[i][0] = uses[i][1] = uses[i][2] = -1;
        if (from->has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness *pbr = &from->pbr_metallic_roughness;
            SDL_memcpy(to->base, pbr->base_color_factor, sizeof to->base);
            to->metal = pbr->metallic_factor;
            to->rough = pbr->roughness_factor;
            uses[i][0] = want_picture(&work, &pbr->base_color_texture, true);
            uses[i][2] = want_picture(&work, &pbr->metallic_roughness_texture, false);
        }
        // Such a file brings no surface description, so it gets a dull one and joins the scene's light.
        if (from->unlit) to->metal = 0, to->rough = 0.8f, uses[i][2] = -1;
        uses[i][1] = want_picture(&work, &from->normal_texture, false);
        if (from->normal_texture.texture) to->bump = from->normal_texture.scale;
        if (from->alpha_mode == cgltf_alpha_mode_mask) to->cutoff = from->alpha_cutoff;
        // Our own mark: the surface picture also says where there is skin and hair.
        to->living = from->extras.data && SDL_strstr(from->extras.data, "\"surfaces\"") && uses[i][2] >= 0;
        to->leaf = from->extras.data && SDL_strstr(from->extras.data, "\"leaves\"");
        to->scenery = from->extras.data && SDL_strstr(from->extras.data, "\"scenery\"");
        float shine = SDL_max(SDL_max(from->emissive_factor[0], from->emissive_factor[1]), from->emissive_factor[2]);
        // With a picture of what shines, only part of it does, and that is not supported yet.
        if (shine > 0 && !from->emissive_texture.texture) to->glow = shine * (from->has_emissive_strength ? from->emissive_strength.emissive_strength : 1.0f);
        to->blended = from->alpha_mode == cgltf_alpha_mode_blend;
    }
    decode_all(&work);
    m->pictures = SDL_calloc((size_t)work.count + 1, sizeof *m->pictures);
    m->picture_count = m->pictures ? (uint32_t)work.count : 0;
    bool ok = m->pictures != NULL;
    for (int i = 0; i < work.count && ok; i++) {
        if (!work.all[i].pixels) SDL_SetError("one of its pictures could not be read: %s", work.all[i].why);
        ok = work.all[i].pixels && (m->pictures[i] = send_picture(&work.all[i])) != NULL;
    }
    for (int i = 0; i < work.count; i++) SDL_free(work.all[i].pixels);
    for (size_t i = 0; i < d->materials_count && ok; i++) {
        Material *to = &m->materials[i];
        if (uses[i][0] >= 0) {
            const Wanted *p = &work.all[uses[i][0]];
            to->color = m->pictures[uses[i][0]];
            to->w = (uint32_t)p->w, to->h = (uint32_t)p->h, to->levels = levels_of(p);
        }
        if (uses[i][1] >= 0) to->bumps = m->pictures[uses[i][1]];
        if (uses[i][2] >= 0) to->finish = m->pictures[uses[i][2]];
    }
    SDL_free(work.all);
    SDL_free(uses);
    return ok;
}

static void visit(Model *m, const cgltf_data *d, const cgltf_node *n, int parent, uint32_t *order) {
    // The file was checked for loops already.
    uint32_t here = m->joint_count++;
    order[cgltf_node_index(d, n)] = here;
    Joint *j = &m->joints[here];
    *j = (Joint){ .turn = { 0, 0, 0, 1 }, .size = { 1, 1, 1 }, .parent = parent, .is_fixed = n->has_matrix };
    m->names[here] = n->name ? SDL_strdup(n->name) : NULL;
    if (n->has_matrix) SDL_memcpy(j->fixed, n->matrix, sizeof j->fixed);
    if (n->has_translation) SDL_memcpy(j->move, n->translation, sizeof j->move);
    if (n->has_rotation) SDL_memcpy(j->turn, n->rotation, sizeof j->turn);
    if (n->has_scale) SDL_memcpy(j->size, n->scale, sizeof j->size);
    for (size_t i = 0; i < n->children_count; i++) visit(m, d, n->children[i], (int)here, order);
}

static bool load_joints(Model *m, const cgltf_data *d, uint32_t *order) {
    size_t n = d->nodes_count + 1;
    m->joints = SDL_calloc(n, sizeof(Joint));
    m->now = SDL_calloc(n, sizeof(Joint));
    m->before = SDL_calloc(n, sizeof(Joint));
    m->worlds = SDL_calloc(n, 16 * sizeof(float));
    m->top = SDL_calloc(n, sizeof(Joint));
    m->in_top = SDL_calloc(n, sizeof(bool));
    m->names = SDL_calloc(n, sizeof(char *));
    if (!m->joints || !m->now || !m->before || !m->worlds || !m->top || !m->in_top || !m->names) return false;
    for (size_t i = 0; i < d->nodes_count; i++) if (!d->nodes[i].parent) visit(m, d, &d->nodes[i], -1, order);
    find_worlds(m, m->joints, -1, 0);
    return true;
}

static bool load_clips(Model *m, const cgltf_data *d, const uint32_t *order) {
    m->clips = SDL_calloc(d->animations_count + 1, sizeof(Clip));
    if (!m->clips) return false;
    for (size_t i = 0; i < d->animations_count; i++) {
        const cgltf_animation *a = &d->animations[i];
        Clip *c = &m->clips[m->clip_count++];
        // Exporters often write "Armature|Walk"; the part after the bar is the useful one.
        const char *name = a->name ? a->name : "", *bar = SDL_strrchr(name, '|');
        c->name = SDL_strdup(bar ? bar + 1 : name);
        c->tracks = SDL_calloc(a->channels_count + 1, sizeof(Track));
        if (!c->name || !c->tracks) return false;
        for (size_t k = 0; k < a->channels_count; k++) {
            const cgltf_animation_channel *ch = &a->channels[k];
            if (!ch->target_node || ch->target_path == cgltf_animation_path_type_weights || ch->sampler->input->count == 0) continue;
            uint32_t count = (uint32_t)ch->sampler->input->count, width = ch->target_path == cgltf_animation_path_type_rotation ? 4 : 3;
            // Smooth curves store three values a key. The middle one is the key itself.
            bool curved = ch->sampler->interpolation == cgltf_interpolation_type_cubic_spline;
            if (ch->sampler->output->count != count * (curved ? 3u : 1u)) return SDL_SetError("the animation \"%s\" is damaged", c->name);
            Track *t = &c->tracks[c->track_count++];
            *t = (Track){
                .joint = order[cgltf_node_index(d, ch->target_node)], .count = count,
                .what = width == 4 ? TURN : ch->target_path == cgltf_animation_path_type_translation ? MOVE : SIZE,
                .steps = ch->sampler->interpolation == cgltf_interpolation_type_step,
                .times = SDL_malloc(count * sizeof(float)), .values = SDL_malloc(count * width * sizeof(float)),
            };
            if (!t->times || !t->values) return false;
            for (uint32_t n = 0; n < count; n++) {
                cgltf_accessor_read_float(ch->sampler->input, n, &t->times[n], 1);
                cgltf_accessor_read_float(ch->sampler->output, curved ? n * 3 + 1 : n, t->values + n * width, width);
            }
            c->seconds = SDL_max(c->seconds, t->times[count - 1]);
        }
    }
    return true;
}

// Which pictures' placement to build into the mesh. Every picture of a material nearly always has the same.
static const cgltf_texture_view *placed_view(const cgltf_material *mat) {
    if (!mat) return NULL;
    const cgltf_texture_view *all[] = { &mat->pbr_metallic_roughness.base_color_texture, &mat->normal_texture, &mat->pbr_metallic_roughness.metallic_roughness_texture };
    for (size_t i = 0; i < SDL_arraysize(all); i++) if (all[i]->texture) return all[i];
    return NULL;
}

// Some files round off the light on plain boxes, which makes flat walls look like barrels. True when
// nearly every corner leans more than 50 degrees away from its own triangle.
static bool rounded_by_mistake(const cgltf_primitive *p, const cgltf_accessor *pos, const cgltf_accessor *normal, size_t count) {
    size_t wrong = 0;
    for (size_t i = 0; i + 2 < count; i += 3) {
        float at[3][3], n[3][3];
        for (int k = 0; k < 3; k++) {
            size_t c = p->indices ? cgltf_accessor_read_index(p->indices, i + (size_t)k) : i + (size_t)k;
            if (c >= pos->count) return false;
            cgltf_accessor_read_float(pos, c, at[k], 3);
            cgltf_accessor_read_float(normal, c, n[k], 3);
        }
        float e[3], f[3];
        for (int k = 0; k < 3; k++) e[k] = at[1][k] - at[0][k], f[k] = at[2][k] - at[0][k];
        float face[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };
        float len = SDL_sqrtf(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
        for (int k = 0; k < 3; k++) if (n[k][0] * face[0] + n[k][1] * face[1] + n[k][2] * face[2] < 0.64f * len) wrong++;
    }
    return wrong * 10 > count * 9;
}

// Copies one mesh part to the GPU. `first_bone` is where its bones start, or -1 for a part that never
// moves by itself. `weighted` says whether the corners name their own bones.
static bool load_part(Model *m, const cgltf_data *d, const cgltf_primitive *p, const float *world, int first_bone, bool weighted, float low[3], float high[3]) {
    const cgltf_accessor *pos = NULL, *normal = NULL, *uv = NULL, *tint = NULL, *joints = NULL, *weights = NULL;
    const cgltf_texture_view *view = placed_view(p->material);
    int set = view ? (view->has_transform && view->transform.has_texcoord ? view->transform.texcoord : view->texcoord) : 0;
    for (size_t i = 0; i < p->attributes_count; i++) {
        const cgltf_attribute *a = &p->attributes[i];
        if (a->type == cgltf_attribute_type_position) pos = a->data;
        if (a->type == cgltf_attribute_type_normal) normal = a->data;
        if (a->type == cgltf_attribute_type_texcoord && a->index == set) uv = a->data;
        if (a->type == cgltf_attribute_type_color && a->index == 0) tint = a->data;
        if (a->type == cgltf_attribute_type_joints && a->index == 0) joints = a->data;
        if (a->type == cgltf_attribute_type_weights && a->index == 0) weights = a->data;
    }
    if (p->type != cgltf_primitive_type_triangles || !pos || pos->count == 0) return true;  // lines and points are left out
    weighted = weighted && joints && weights;
    size_t count = p->indices ? p->indices->count : pos->count;
    count -= count % 3;
    if (count == 0) return true;
    // Leaves are left alone, because those lean on purpose.
    bool leaves = p->material && p->material->alpha_mode != cgltf_alpha_mode_opaque;
    if (normal && !leaves && rounded_by_mistake(p, pos, normal, count)) normal = NULL;
    // Without normals every triangle gets its own flat one, so no two may share corners.
    size_t corners = normal ? pos->count : count;
    float *v = SDL_calloc(corners, CORNER_FLOATS * sizeof(float)), *b = first_bone >= 0 ? SDL_calloc(corners, 8 * sizeof(float)) : NULL;
    uint32_t *index = SDL_malloc(count * sizeof(uint32_t));
    if (!v || !index || (first_bone >= 0 && !b)) goto failed;
    bool good = true;
    for (size_t i = 0; i < count; i++) {
        index[i] = p->indices ? (uint32_t)cgltf_accessor_read_index(p->indices, i) : (uint32_t)i;
        good = good && index[i] < pos->count;
    }
    if (!good) {
        SDL_SetError("a mesh names a corner that is not there");
        goto failed;
    }
    float ox = 0, oy = 0, sx = 1, sy = 1, c = 1, s = 0;
    if (view && view->has_transform) {
        ox = view->transform.offset[0], oy = view->transform.offset[1];
        sx = view->transform.scale[0], sy = view->transform.scale[1];
        c = SDL_cosf(view->transform.rotation), s = SDL_sinf(view->transform.rotation);
    }
    for (size_t i = 0; i < corners; i++) {
        size_t at = normal ? i : index[i];
        float *o = v + i * CORNER_FLOATS, t[2] = { 0, 0 }, rgba[4] = { 1, 1, 1, 1 };
        cgltf_accessor_read_float(pos, at, o, 3);
        if (normal) cgltf_accessor_read_float(normal, at, o + 3, 3);
        if (uv) cgltf_accessor_read_float(uv, at, t, 2);
        if (tint) cgltf_accessor_read_float(tint, at, rgba, tint->type == cgltf_type_vec4 ? 4 : 3);
        o[6] = c * sx * t[0] + s * sy * t[1] + ox;
        o[7] = -s * sx * t[0] + c * sy * t[1] + oy;
        SDL_memcpy(o + 8, rgba, 12);
        float at_rest[3] = { 0, 0, 0 };
        if (b) {
            float *w = b + i * 8;
            uint32_t j[4] = { 0 };
            w[4] = 1;
            if (weighted) {
                cgltf_accessor_read_uint(joints, at, j, 4);
                cgltf_accessor_read_float(weights, at, w + 4, 4);
            }
            float sum = w[4] + w[5] + w[6] + w[7];
            for (int k = 0; k < 4; k++) {
                if ((uint32_t)first_bone + j[k] >= m->bone_count) j[k] = 0;
                w[k] = (float)((uint32_t)first_bone + j[k]);
                w[4 + k] = sum > 0 ? w[4 + k] / sum : (k == 0 ? 1.0f : 0.0f);
                if (w[4 + k] == 0) continue;
                const Bone *bone = &m->bones[(uint32_t)w[k]];
                float to[16], q[3];
                times(m->worlds + bone->joint * 16, bone->undo, to);
                apply(to, o, q);
                for (int a = 0; a < 3; a++) at_rest[a] += q[a] * w[4 + k];
            }
        } else {
            apply(world, o, at_rest);
        }
        for (int k = 0; k < 3; k++) {
            low[k] = SDL_min(low[k], at_rest[k]);
            high[k] = SDL_max(high[k], at_rest[k]);
        }
    }
    if (!normal) {
        for (size_t i = 0; i < count; i++) index[i] = (uint32_t)i;
        for (size_t i = 0; i < count; i += 3) {
            float *a = v + i * CORNER_FLOATS, *q = a + CORNER_FLOATS, *r = q + CORNER_FLOATS, e[3], f[3];
            for (int k = 0; k < 3; k++) e[k] = q[k] - a[k], f[k] = r[k] - a[k];
            float n[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };
            float len = SDL_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (int k = 0; k < 3; k++) a[3 + k] = q[3 + k] = r[3 + k] = len > 0 ? n[k] / len : 0;
        }
    }
    uint32_t mesh = mesh_with_bones(v, corners * CORNER_FLOATS, index, count, b);
    if (mesh == 0) goto failed;
    Part *part = &m->parts[m->part_count++];
    *part = (Part){ .mesh = mesh, .bends = b != NULL, .material = &m->materials[p->material ? cgltf_material_index(d, p->material) : m->material_count - 1] };
    SDL_memcpy(part->place, b ? SAME : world, sizeof part->place);
    SDL_free(v);
    SDL_free(b);
    SDL_free(index);
    return true;
failed:
    SDL_free(v);
    SDL_free(b);
    SDL_free(index);
    return false;
}

static bool load_parts(Model *m, const cgltf_data *d, const uint32_t *order, float low[3], float high[3]) {
    bool moves = d->animations_count > 0 || d->skins_count > 0;
    size_t parts = 0, bones = d->nodes_count;
    for (size_t i = 0; i < d->nodes_count; i++) if (d->nodes[i].mesh) parts += d->nodes[i].mesh->primitives_count;
    for (size_t i = 0; i < d->skins_count; i++) bones += d->skins[i].joints_count;
    m->parts = SDL_calloc(parts + 1, sizeof(Part));
    m->bones = SDL_calloc(bones + 1, sizeof(Bone));
    int *skin_starts = SDL_calloc(d->skins_count + 1, sizeof(int));
    bool ok = m->parts && m->bones && skin_starts;
    for (size_t i = 0; i < d->skins_count && ok; i++) {
        const cgltf_skin *s = &d->skins[i];
        skin_starts[i] = (int)m->bone_count;
        for (size_t k = 0; k < s->joints_count; k++) {
            Bone *b = &m->bones[m->bone_count++];
            b->joint = order[cgltf_node_index(d, s->joints[k])];
            SDL_memcpy(b->undo, SAME, sizeof SAME);
            if (s->inverse_bind_matrices) cgltf_accessor_read_float(s->inverse_bind_matrices, k, b->undo, 16);
        }
    }
    for (size_t i = 0; i < d->nodes_count && ok; i++) {
        const cgltf_node *n = &d->nodes[i];
        if (!n->mesh) continue;
        int first = -1;
        if (n->skin) {
            first = skin_starts[n->skin - d->skins];
        } else if (moves) {
            // A stiff part of something that moves hangs on a single bone.
            first = (int)m->bone_count;
            Bone *b = &m->bones[m->bone_count++];
            b->joint = order[i];
            SDL_memcpy(b->undo, SAME, sizeof SAME);
        }
        for (size_t k = 0; k < n->mesh->primitives_count && ok; k++) {
            ok = load_part(m, d, &n->mesh->primitives[k], m->worlds + order[i] * 16, first, n->skin != NULL, low, high);
        }
    }
    SDL_free(skin_starts);
    if (ok && m->part_count == 0) return SDL_SetError("it has no triangles");
    return ok;
}

// What this loader understands or can safely ignore, of the things a file may insist on.
static bool knows(const char *extension) {
    static const char *const KNOWN[] = { "KHR_texture_transform", "KHR_mesh_quantization", "KHR_lights_punctual" };
    for (size_t i = 0; i < SDL_arraysize(KNOWN); i++) if (SDL_strcmp(KNOWN[i], extension) == 0) return true;
    return SDL_strncmp(extension, "KHR_materials_", 14) == 0;
}

static const char *gltf_problem(cgltf_result r) {
    switch (r) {
        case cgltf_result_data_too_short: return "it is cut short";
        case cgltf_result_unknown_format: return "it is not a .glb or .gltf file";
        case cgltf_result_file_not_found: return "a file that belongs to it is missing";
        case cgltf_result_out_of_memory: return "there is not enough memory";
        case cgltf_result_legacy_gltf: return "it uses version 1 of the format; export it again as glTF 2.0";
        default: return "it is damaged";
    }
}

// Lets cgltf read files the way everything else here does.
static cgltf_result read_whole(const cgltf_memory_options *memory, const cgltf_file_options *file, const char *path, cgltf_size *size, void **data) {
    (void)memory, (void)file;
    size_t n = 0;
    void *all = load_file(path, &n);
    if (!all) return cgltf_result_file_not_found;
    // For files beside the model, `size` says how much there should be.
    if (*size > n) {
        SDL_free(all);
        return cgltf_result_data_too_short;
    }
    if (*size == 0) *size = n;
    *data = all;
    return cgltf_result_success;
}

static void drop_file(const cgltf_memory_options *memory, const cgltf_file_options *file, void *data, cgltf_size size) {
    (void)memory, (void)file, (void)size;
    SDL_free(data);
}

// A model in a folder called "own" beside the usual one takes its place. Git leaves that folder out, so it is for
// models that you may use but not hand out.
static bool find_model(const uint8_t *path, size_t len, char *name, size_t name_cap, char *full, size_t full_cap) {
    size_t cut = len;
    while (cut > 0 && path[cut - 1] != '/' && path[cut - 1] != '\\') cut--;
    char own[512];
    int n = SDL_snprintf(own, sizeof own, "%.*sown/%.*s", (int)cut, (const char *)path, (int)(len - cut), (const char *)path + cut);
    if (n > 0 && n < (int)sizeof own && find_file((const uint8_t *)own, (size_t)n, name, name_cap, full, full_cap)) return true;
    return find_file(path, len, name, name_cap, full, full_cap);
}

// Loads a model. With `height` above 0 it is scaled to that height, stood on the ground and centred;
// otherwise it stays exactly as in the file. Returns a model number from 1, or 0.
uint32_t render_model_file(const uint8_t *path, size_t len, float height) {
    char name[512], full[1024], why[700];
    if (!gpu_device()) return SDL_SetError("the renderer is not open"), 0;
    if (M.count == MAX_MODELS) return SDL_SetError("too many models"), 0;
    if (!find_model(path, len, name, sizeof name, full, sizeof full)) return 0;
    cgltf_options options = { .file = { .read = read_whole, .release = drop_file } };
    cgltf_data *d = NULL;
    cgltf_result r = cgltf_parse_file(&options, full, &d);
    if (r == cgltf_result_success) r = cgltf_load_buffers(&options, d, full);
    if (r == cgltf_result_success) r = cgltf_validate(d);
    Model m = { 0 };
    uint32_t *order = NULL;
    bool ok = r == cgltf_result_success;
    // For a locked file, what went wrong is known better already.
    if (!ok && !(r == cgltf_result_file_not_found && file_is_packed(full))) SDL_SetError("%s", gltf_problem(r));
    for (size_t i = 0; ok && i < d->extensions_required_count; i++) {
        ok = knows(d->extensions_required[i]) || SDL_SetError("it needs \"%s\", which this engine cannot read; export it without compression", d->extensions_required[i]);
    }
    if (ok) {
        // The folder the file is in, for pictures kept beside it.
        char *slash = SDL_strrchr(full, '/'), *back = SDL_strrchr(full, '\\');
        if (back > slash) slash = back;
        if (slash) slash[1] = 0; else full[0] = 0;
        float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
        order = SDL_calloc(d->nodes_count + 1, sizeof *order);
        ok = order && load_joints(&m, d, order) && load_clips(&m, d, order) && load_materials(&m, d, full) && load_parts(&m, d, order, low, high);
        if (ok) {
            float k = height > 0 && high[1] > low[1] ? height / (high[1] - low[1]) : 1.0f;
            SDL_memcpy(m.fit, SAME, sizeof SAME);
            m.fit[0] = m.fit[5] = m.fit[10] = k;
            if (height > 0) {
                m.fit[12] = -(low[0] + high[0]) * 0.5f * k;
                m.fit[13] = -low[1] * k;
                m.fit[14] = -(low[2] + high[2]) * 0.5f * k;
            }
            for (uint32_t i = 0; i < m.part_count; i++) times(m.fit, m.parts[i].place, m.parts[i].place);
        }
    }
    SDL_free(order);
    if (d) cgltf_free(d);
    if (!ok) {
        SDL_strlcpy(why, SDL_GetError(), sizeof why);
        drop_model(&m);
        SDL_SetError("could not load the model \"%s\": %s", name, why);
        return 0;
    }
    M.all[M.count] = m;
    return ++M.count;
}

// ---- Checking ----

typedef struct { char *text; size_t len, cap; } Report;

// Adds a line. It begins with "!" for what is wrong, "?" for what is worth a look, and "-" for facts.
static void SDL_PRINTF_VARARG_FUNC(2) report(Report *r, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = SDL_vsnprintf(r->text + r->len, r->cap - r->len, fmt, args);
    va_end(args);
    if (n > 0 && r->len + (size_t)n + 2 < r->cap) {
        r->len += (size_t)n;
        r->text[r->len++] = '\n';
    }
    r->text[r->len] = 0;
}

static const char *called(const char *name, const char *otherwise) { return name && name[0] ? name : otherwise; }

// Looks at one picture without unpacking it. `memory` counts what it takes on the graphics card.
static void check_picture(Report *r, const cgltf_image *image, const char *folder, int most, size_t *memory) {
    const char *name = called(image->name, called(image->uri && SDL_strncmp(image->uri, "data:", 5) != 0 ? image->uri : NULL, "without a name"));
    const void *file = NULL;
    void *loaded = NULL;
    size_t size = 0;
    if (image->buffer_view) {
        file = cgltf_buffer_view_data(image->buffer_view);
        size = image->buffer_view->size;
    } else if (image->uri && SDL_strncmp(image->uri, "data:", 5) == 0) {
        report(r, "! The picture \"%s\" is written inside the text of the file. Export as .glb, or with the pictures beside it", name);
        return;
    } else if (image->uri) {
        char path[1024];
        SDL_snprintf(path, sizeof path, "%s%s", folder, image->uri);
        file = loaded = load_file(path, &size);
    }
    int w = 0, h = 0;
    if (!file) report(r, "! The picture \"%s\" is missing", name);
    else if (!picture_size(file, size, &w, &h)) report(r, "! The picture \"%s\" is not a PNG or JPG that the engine can read. Save it as one of those", name);
    else {
        if (SDL_max(w, h) > most) report(r, "? The picture \"%s\" is %d x %d. The engine makes it smaller, to at most %d, so a smaller one loads faster and looks the same", name, w, h, most);
        while (w > most || h > most) w = SDL_max(w / 2, 1), h = SDL_max(h / 2, 1);
        *memory += (size_t)w * (size_t)h * 4 * 4 / 3;
    }
    SDL_free(loaded);
}

static void check_materials(Report *r, const cgltf_data *d, const char *folder) {
    size_t memory = 0;
    int most = d->skins_count ? MAX_CHARACTER_PICTURE : MAX_PICTURE;
    for (size_t i = 0; i < d->images_count; i++) check_picture(r, &d->images[i], folder, most, &memory);
    for (size_t i = 0; i < d->textures_count; i++) if (!d->textures[i].image) {
        report(r, "! It has pictures in a packed kind (%s), which the engine cannot read. Export with PNG or JPG", d->textures[i].has_webp ? "WebP" : d->textures[i].has_basisu ? "KTX2" : "unknown");
        break;
    }
    for (size_t i = 0; i < d->materials_count; i++) {
        const cgltf_material *m = &d->materials[i];
        const char *name = called(m->name, "without a name");
        if (!m->has_pbr_metallic_roughness) {
            if (!m->unlit) report(r, "? The material \"%s\" does not say how metallic and rough it is, so it is dull", name);
            continue;
        }
        const cgltf_pbr_metallic_roughness *pbr = &m->pbr_metallic_roughness;
        // Leaving both numbers out means fully metallic, which is hardly ever meant.
        if (!m->unlit && pbr->metallic_factor >= 0.99f && !pbr->metallic_roughness_texture.texture && pbr->roughness_factor >= 0.99f)
            report(r, "? The material \"%s\" is fully metallic and fully rough, which looks nearly black. Set metallic to 0 unless it is bare metal", name);
        if (m->emissive_texture.texture) report(r, "? The material \"%s\" has a picture of what glows, which the engine leaves out. Give the glowing part a material of its own", name);
    }
    if (d->images_count) report(r, "- Pictures: %d, about %.0f MB on the graphics card", (int)d->images_count, (double)memory / 1e6);
}

static void check_parts(Report *r, const cgltf_data *d, bool is_character) {
    size_t triangles = 0, parts = 0;
    int bare = 0, no_normals = 0, no_places = 0, lines = 0;
    for (size_t i = 0; i < d->meshes_count; i++) {
        for (size_t k = 0; k < d->meshes[i].primitives_count; k++) {
            const cgltf_primitive *p = &d->meshes[i].primitives[k];
            const cgltf_accessor *pos = NULL;
            bool normal = false, uv = false;
            for (size_t a = 0; a < p->attributes_count; a++) {
                if (p->attributes[a].type == cgltf_attribute_type_position) pos = p->attributes[a].data;
                if (p->attributes[a].type == cgltf_attribute_type_normal) normal = true;
                if (p->attributes[a].type == cgltf_attribute_type_texcoord) uv = true;
            }
            if (p->type != cgltf_primitive_type_triangles || !pos) { lines++; continue; }
            parts++;
            triangles += (p->indices ? p->indices->count : pos->count) / 3;
            bare += !p->material;
            no_normals += !normal;
            no_places += !uv && placed_view(p->material) != NULL;
        }
    }
    if (parts == 0) report(r, "! There is nothing in it that can be drawn");
    if (bare) report(r, "? %d of its parts have no material and will be plain white", bare);
    if (no_normals) report(r, "? %d of its parts do not say which way their surface faces, so they get flat sides. Export with normals", no_normals);
    if (no_places) report(r, "! %d of its parts have a picture but no UV map, so the picture is one colour. Unwrap the model", no_places);
    if (lines) report(r, "? %d of its parts are lines or points, which are left out", lines);
    if (triangles > 150000) report(r, "? It has %d triangles, which is a lot for one model. 5000 to 50000 is usual", (int)triangles);
    if (parts > 40) report(r, "? It is made of %d parts, and each one costs time. Join those with the same material", (int)parts);
    report(r, "- Triangles: %d, in %d parts%s", (int)triangles, (int)parts, is_character ? ", with bones" : "");
}

static void check_clips(Report *r, const cgltf_data *d) {
    if (d->skins_count && d->animations_count == 0) report(r, "? It has bones but no animations");
    for (size_t i = 0; i < d->animations_count; i++) {
        const cgltf_animation *a = &d->animations[i];
        const char *whole = called(a->name, ""), *bar = SDL_strrchr(whole, '|'), *name = bar ? bar + 1 : whole;
        float seconds = 0;
        size_t moving = 0;
        bool backwards = false, odd = false, damaged = false;
        for (size_t k = 0; k < a->channels_count; k++) {
            const cgltf_animation_sampler *s = a->channels[k].sampler;
            if (!a->channels[k].target_node || !s || a->channels[k].target_path == cgltf_animation_path_type_weights) continue;
            size_t width = s->interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;
            damaged |= s->input->count == 0 || s->output->count != s->input->count * width;
            if (damaged) break;
            moving++;
            float last = -1;
            for (size_t n = 0; n < s->input->count; n++) {
                float t = 0, v[4] = { 0 };
                cgltf_accessor_read_float(s->input, n, &t, 1);
                cgltf_accessor_read_float(s->output, n * width, v, SDL_min(cgltf_num_components(s->output->type), 4));
                backwards |= t < last;
                odd |= !(t - t == 0) || !(v[0] - v[0] == 0) || !(v[1] - v[1] == 0) || !(v[2] - v[2] == 0) || !(v[3] - v[3] == 0);
                last = t;
                seconds = SDL_max(seconds, t);
            }
        }
        const char *shown = name[0] ? name : "without a name";
        if (!name[0]) report(r, "! Animation %d has no name, so a game cannot ask for it", (int)i + 1);
        for (size_t k = 0; k < i && name[0]; k++) {
            const char *other = called(d->animations[k].name, ""), *cut = SDL_strrchr(other, '|');
            if (SDL_strcmp(cut ? cut + 1 : other, name) == 0) { report(r, "! Two animations are called \"%s\". Only the first can be played", name); break; }
        }
        if (damaged) report(r, "! The animation \"%s\" is damaged", shown);
        else if (moving == 0) report(r, "! The animation \"%s\" moves nothing that the engine can move", shown);
        else if (backwards || odd) report(r, "! The animation \"%s\" has %s", shown, odd ? "numbers that make no sense" : "times that go backwards");
        else if (seconds < 0.02f) report(r, "? The animation \"%s\" is only one pose", shown);
        else report(r, "- Animation \"%s\", %.1f seconds", shown, (double)seconds);
    }
}

// How large it is as it stands in the file, and where its feet are.
static void check_size(Report *r, const cgltf_data *d, bool is_character) {
    float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
    for (size_t i = 0; i < d->nodes_count; i++) {
        const cgltf_node *n = &d->nodes[i];
        if (!n->mesh) continue;
        float world[16];
        cgltf_node_transform_world(n, world);
        for (size_t k = 0; k < n->mesh->primitives_count; k++) {
            const cgltf_primitive *p = &n->mesh->primitives[k];
            for (size_t a = 0; a < p->attributes_count; a++) {
                if (p->attributes[a].type != cgltf_attribute_type_position) continue;
                const cgltf_accessor *pos = p->attributes[a].data;
                for (size_t c = 0; c < pos->count; c++) {
                    float at[3] = { 0 };
                    cgltf_accessor_read_float(pos, c, at, 3);
                    // With bones, the places of corners do not follow the node but the bones.
                    if (!n->skin) apply(world, at, at);
                    else if (n->skin->joints_count && n->skin->inverse_bind_matrices && c == 0) {
                        float undo[16], joint[16];
                        cgltf_accessor_read_float(n->skin->inverse_bind_matrices, 0, undo, 16);
                        cgltf_node_transform_world(n->skin->joints[0], joint);
                        times(joint, undo, world);
                    }
                    if (n->skin) apply(world, at, at);
                    for (int x = 0; x < 3; x++) low[x] = SDL_min(low[x], at[x]), high[x] = SDL_max(high[x], at[x]);
                }
            }
        }
    }
    if (high[1] < low[1]) return;
    float w = high[0] - low[0], h = high[1] - low[1], z = high[2] - low[2], most = SDL_max(SDL_max(w, h), z);
    if (!(most - most == 0)) { report(r, "! Its size makes no sense: some corners are not numbers"); return; }
    report(r, "- Size: %.2f x %.2f x %.2f metres (wide, high, deep)", (double)w, (double)h, (double)z);
    // Land and halls are meant to be large, and to go below the ground.
    if (most > 30 && most < 700 && h < most * 0.3f) return;
    if (most > 60) report(r, "? It is %.0f metres large. If that is not meant, it was made in centimetres: scale it by 0.01, or give a height when you load it", (double)most);
    if (most < 0.04f) report(r, "? It is only %.1f centimetres large. If that is not meant, scale it up, or give a height when you load it", (double)most * 100);
    if (is_character && (h < z * 0.6f)) report(r, "? It lies down: it is %.2f metres deep and only %.2f high. Export with \"+Y up\"", (double)z, (double)h);
    if (SDL_fabsf(low[1]) > h * 0.05f + 0.01f) report(r, "? Its lowest point is at %.2f metres, not on the ground. Loading it with a height puts that right", (double)low[1]);
    float off = SDL_max(SDL_fabsf(low[0] + high[0]), SDL_fabsf(low[2] + high[2])) * 0.5f;
    if (off > most * 0.25f) report(r, "? Its middle is %.2f metres beside its origin, so it turns round a point outside itself. Loading it with a height puts that right", (double)off);
}

// Everything worth knowing about a model file, as lines of text. Needs no window. Returns how long the text is.
int32_t render_check_model(const uint8_t *path, size_t len, uint8_t *out, size_t cap) {
    if (cap < 200) return 0;
    Report r = { .text = (char *)out, .cap = cap };
    out[0] = 0;
    char name[512], full[1024];
    cgltf_options options = { .file = { .read = read_whole, .release = drop_file } };
    cgltf_data *d = NULL;
    if (!find_model(path, len, name, sizeof name, full, sizeof full)) { report(&r, "! The file is missing"); return (int32_t)r.len; }
    size_t end = SDL_strlen(full);
    if (end > 4 && (!SDL_strcasecmp(full + end - 4, ".png") || !SDL_strcasecmp(full + end - 4, ".jpg"))) {
        // A picture by itself is checked in the same way.
        size_t size = 0;
        void *file = load_file(full, &size);
        int w = 0, h = 0;
        if (!file || !picture_size(file, size, &w, &h)) report(&r, "! It is not a PNG or JPG that the engine can read");
        else report(&r, SDL_max(w, h) > MAX_CHARACTER_PICTURE ? "? It is %d x %d, which takes a lot of memory. 1024 or 2048 is enough for nearly everything" : "- %d x %d", w, h);
        SDL_free(file);
        return (int32_t)r.len;
    }
    cgltf_result done = cgltf_parse_file(&options, full, &d);
    if (done != cgltf_result_success) { report(&r, "! It cannot be read: %s", gltf_problem(done)); return (int32_t)r.len; }
    bool ok = true;
    for (size_t i = 0; i < d->extensions_required_count; i++) if (!knows(d->extensions_required[i])) {
        const char *e = d->extensions_required[i];
        bool packed = SDL_strstr(e, "draco") || SDL_strstr(e, "meshopt");
        report(&r, packed ? "! Its shape is compressed (\"%s\"), which the engine cannot read. Export it without compression" : "! It needs \"%s\", which the engine cannot read", e);
        ok = false;
    }
    if (ok) done = cgltf_load_buffers(&options, d, full);
    if (ok && done == cgltf_result_success) done = cgltf_validate(d);
    if (ok && done != cgltf_result_success) report(&r, "! It cannot be read: %s", gltf_problem(done));
    else if (ok) {
        char *slash = SDL_strrchr(full, '/'), *back = SDL_strrchr(full, '\\');
        if (back > slash) slash = back;
        if (slash) slash[1] = 0; else full[0] = 0;
        check_size(&r, d, d->skins_count > 0);
        check_parts(&r, d, d->skins_count > 0);
        check_materials(&r, d, full);
        check_clips(&r, d);
    }
    cgltf_free(d);
    return (int32_t)r.len;
}
