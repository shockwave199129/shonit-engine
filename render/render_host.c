// The C half of the `render` package: a thin layer over SDL3's window, input and GPU calls.
// It holds one window. Blood owns everything about the game; this file only moves data to the GPU.
//
// Functions that can fail return 0 (or a negative number for frames) and leave a message that
// render_error reads.

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu_rays.h>
#include <stdint.h>
#include <stddef.h>
#include "render_int.h"
#ifdef SDL_PLATFORM_APPLE
#include "shaders_metal.h"
#else
#include "shaders.h"
#endif
#include "font_atlas.h"

#define MAX_MESHES 1024
#define MAX_TEXTURES 1024
#define DEPTH_FORMAT SDL_GPU_TEXTUREFORMAT_D32_FLOAT
#define COLOR_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
// Holds light brighter than a screen can show, until film.hlsl.
#define LIGHT_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
#define SHADOW_SIZE 4096
// Below the sun's part of the shadow picture, what lamps see: squares, eight in a row. As in lamps.hlsli.
#define SQUARE 512
#define SQUARES 32
#define SHADOW_HEIGHT (SHADOW_SIZE + SQUARES / 8 * SQUARE)
#define LAMP_NEAR 0.12f
// Directions and distances have to be exact.
#define GUIDE_FORMAT SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT
// How many there are, then 16 numbers for each of 16 lamps.
#define LAMPS 16
// Then how many wet areas there are and the time, and 8 numbers for each of 8.
#define WET 8
#define LAMP_FLOATS (4 + LAMPS * 16 + 4 + WET * 8)
// How often the light that bounces is smoothed.
#define BLURS 3
#define SETTING_FLOATS (48 + LAMP_FLOATS)

typedef struct { SDL_GPUBuffer *vertices, *indices, *bones; uint32_t count, tree, floats; bool soft; } Mesh;
typedef struct { SDL_GPUTexture *image; bool pixelated; Material material; } Texture;
// GPU memory that is replaced every frame.
typedef struct { SDL_GPUBuffer *buffer; SDL_GPUTransferBuffer *staging; uint32_t size; } Stream;
// A Mac takes the text of a shader. The others take it translated, for DirectX or for Vulkan.
#ifdef SDL_PLATFORM_APPLE
typedef struct { const char *metal; size_t metal_size; const char *entry; } Shader;
#define SHADER(file, name) (Shader){ file##_##name##_metal, sizeof file##_##name##_metal - 1, #name }
#define SHADER_FORMATS SDL_GPU_SHADERFORMAT_MSL
#else
typedef struct { const unsigned char *dxil, *spv; size_t dxil_size, spv_size; const char *entry; } Shader;
#define SHADER(file, name) (Shader){ file##_##name##_dxil, file##_##name##_spv, sizeof file##_##name##_dxil, sizeof file##_##name##_spv, #name }
#define SHADER_FORMATS (SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV)
#endif

static struct {
    SDL_Window *window;
    SDL_GPUDevice *gpu;
    bool claimed;
    // 3D, by whether it bends, shows both sides, and is see-through.
    SDL_GPUGraphicsPipeline *lit[2][2][2], *traced[2][2][2], *hard[2][2][2];
    // Light that bounces: the guide, by whether it bends and shows both sides, then the rays, then smoothing.
    SDL_GPUGraphicsPipeline *guide[2][2], *trace, *blur;
    // This frame's and the last one's, and two to smooth in.
    SDL_GPUTexture *guides[2], *bounces[2], *blurred[2], *suns[2], *sun_blurred[2], *guide_depth;
    float old_camera[20];
    uint32_t turn, frame;
    bool remembers;
    // Fills in only the depth, before rays are traced, so that no hidden pixel costs any.
    SDL_GPUGraphicsPipeline *first[2][2];
    // Steam, sparks and so on, and water: plain, with rays, and with the card's own rays.
    SDL_GPUGraphicsPipeline *air, *water[3];
    SDL_GPUGraphicsPipeline *shadow[2], *lamp_shadow[2], *sky, *film, *flat;
    // For 3D, for text and photos in 2D, for pixel art, and for shadows.
    SDL_GPUSampler *repeating, *smoothly, *blocky, *compare;
    SDL_GPUTexture *font, *white, *level;
    // 3D goes into `light` with several samples a pixel, averaged into `light_flat`. The film step and
    // 2D go into `smooth`, averaged into `color`, which is copied to the window and can be read back.
    // `light` and `smooth` are NULL without multisampling.
    Uint64 waited;
    SDL_GPUTexture *light, *light_flat, *depth, *smooth, *color, *shade;
    SDL_GPUSampleCount samples;
    uint32_t w, h;
    // The size 3D is drawn at, which may be smaller than the window.
    uint32_t in_w, in_h;
    Mesh meshes[MAX_MESHES];
    uint32_t mesh_count;
    Texture textures[MAX_TEXTURES];
    uint32_t texture_count;
    // Where each copy of a mesh goes, and the corners of the 2D shapes.
    Stream copies, shapes, bones;
    bool vsync;
    // The texture of the land far away, and how it lies round the world.
    uint32_t backdrop;
    float backdrop_look[4];
    // Every connected gamepad plays the same player.
    SDL_Gamepad *pads[8];
} R;

#define FLAT_FLOATS 9

SDL_GPUDevice *gpu_device(void) { return R.gpu; }

// One group of copies to draw. `bones` is where its bones start, or -1.
typedef struct { const Mesh *mesh; Material *material; uint32_t first, count; int bones; bool clear; } Draw;

// Memory for building a frame, kept between frames.
static struct {
    float *copies, *bones;
    Draw *draws;
    // A ball around each copy, for what lamps can reach.
    float *balls;
    size_t ball_room;
    size_t copy_room, copy_count, bone_room, bone_count, draw_room, draw_count;
} F;

static SDL_GPUShader *load_shader_with(Shader code, bool vertex, uint32_t uniforms, uint32_t samplers, uint32_t buffers, SDL_PropertiesID props) {
#ifndef SDL_PLATFORM_APPLE
    bool dxil = (SDL_GetGPUShaderFormats(R.gpu) & SDL_GPU_SHADERFORMAT_DXIL) != 0;
#endif
    return SDL_CreateGPUShader(R.gpu, &(SDL_GPUShaderCreateInfo){
#ifdef SDL_PLATFORM_APPLE
        .code = (const Uint8 *)code.metal,
        .code_size = code.metal_size,
        .format = SDL_GPU_SHADERFORMAT_MSL,
#else
        .code = dxil ? code.dxil : code.spv,
        .code_size = dxil ? code.dxil_size : code.spv_size,
        .format = dxil ? SDL_GPU_SHADERFORMAT_DXIL : SDL_GPU_SHADERFORMAT_SPIRV,
#endif
        .entrypoint = code.entry,
        .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
        .num_uniform_buffers = uniforms,
        .num_samplers = samplers,
        .num_storage_buffers = buffers,
        .props = props,
    });
}

static SDL_GPUShader *load_shader(Shader code, bool vertex, uint32_t uniforms, uint32_t samplers, uint32_t buffers) {
    return load_shader_with(code, vertex, uniforms, samplers, buffers, 0);
}

// The parts of a pipeline that differ. `bends` picks the vertex shader for characters.
typedef struct {
    SDL_GPUShader *vs, *fs;
    SDL_GPUVertexInputState corners;
    SDL_GPUTextureFormat color;  // INVALID when only depth is drawn
    SDL_GPUSampleCount samples;
    bool ready;  // blended, with colours already multiplied by how solid they are
    bool depth, blended, two_sided, bias, deep, again, two;  // `again`: its depth may be there already; `two`: into two pictures; `deep`: also what is nearer than the camera can see
} Want;

static SDL_GPUGraphicsPipeline *make_pipeline(Want want) {
    if (!want.vs || !want.fs) return NULL;
    SDL_GPUColorTargetDescription target[2] = { { .format = want.color }, { .format = want.color } };
    if (want.blended) {
        target[0].blend_state = (SDL_GPUColorTargetBlendState){
            .enable_blend = true,
            .src_color_blendfactor = want.ready ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
        };
    }
    return SDL_CreateGPUGraphicsPipeline(R.gpu, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = want.vs,
        .fragment_shader = want.fs,
        .vertex_input_state = want.corners,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {
            .cull_mode = want.two_sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK,
            .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
            .enable_depth_clip = !want.deep,
            // Pushes shadows a little away from the sun, so that lit surfaces do not speckle.
            .enable_depth_bias = want.bias, .depth_bias_constant_factor = 1.0f, .depth_bias_slope_factor = 2.0f,
        },
        .multisample_state = { .sample_count = want.samples },
        .depth_stencil_state = {
            .enable_depth_test = want.depth, .enable_depth_write = want.depth && !want.blended,
            .compare_op = want.again ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_LESS,
        },
        .target_info = {
            .color_target_descriptions = target,
            .num_color_targets = want.color == SDL_GPU_TEXTUREFORMAT_INVALID ? 0 : want.two ? 2 : 1,
            .has_depth_stencil_target = want.depth, .depth_stencil_format = want.depth ? DEPTH_FORMAT : SDL_GPU_TEXTUREFORMAT_INVALID,
        },
    });
}

#define F1 SDL_GPU_VERTEXELEMENTFORMAT_FLOAT
#define F2 SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2
#define F3 SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3
#define F4 SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4
static const SDL_GPUVertexBufferDescription buffers[] = {
    { .slot = 0, .pitch = CORNER_FLOATS * 4, .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX },
    { .slot = 1, .pitch = COPY_FLOATS * 4, .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE },
    { .slot = 2, .pitch = 32, .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX },
};
// Number, buffer, format, offset. The last two are only for things that bend.
static const SDL_GPUVertexAttribute all[] = {
    { 0, 0, F3, 0 }, { 1, 0, F3, 12 }, { 2, 0, F2, 24 }, { 3, 0, F3, 32 },
    { 4, 1, F4, 0 }, { 5, 1, F4, 16 }, { 6, 1, F4, 32 }, { 7, 1, F4, 48 }, { 8, 1, F4, 64 },
    { 9, 2, F4, 0 }, { 10, 2, F4, 16 },
};

// One for things that bend or not, that show both sides or not, and that are see-through or not.
static bool make_lit(SDL_GPUGraphicsPipeline *out[2][2][2], SDL_GPUShader **vs, SDL_GPUShader *fs, bool again) {
    bool ok = true;
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t bends = i >> 2;
        out[bends][i >> 1 & 1][i & 1] = make_pipeline((Want){
            .vs = vs[bends], .fs = fs, .corners = { buffers, 2 + bends, all, 9 + bends * 2 }, .color = LIGHT_FORMAT, .samples = R.samples,
            .depth = true, .blended = i & 1, .two_sided = i >> 1 & 1, .again = again,
        });
        ok = ok && out[bends][i >> 1 & 1][i & 1];
    }
    return ok;
}

static SDL_GPUGraphicsPipeline *make_water(SDL_GPUShader *vs, SDL_GPUShader *fs) {
    return make_pipeline((Want){ .vs = vs, .fs = fs, .color = LIGHT_FORMAT, .samples = R.samples, .depth = true, .blended = true, .ready = true, .two_sided = true });
}

// For the card's own ray tracing, made when it is first wanted.
static bool make_hard(void) {
#ifdef SDL_PLATFORM_APPLE
    return SDL_SetError("SDL cannot ask a Mac's ray tracing hardware yet");
#else
    if (R.hard[0][0][0]) return true;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_GPU_SHADER_CREATE_RAY_SCENE_NUMBER, 1);
    SDL_GPUShader *vs[2] = { load_shader(SHADER(lit, vs_main), true, 1, 0, 0), load_shader(SHADER(lit, vs_bent), true, 2, 0, 1) };
    SDL_GPUShader *fs = load_shader_with(SHADER(hard, fs_main), false, 3, 8, 2, props);
    SDL_GPUShader *guide = load_shader(SHADER(lit, fs_guide), false, 3, 4, 0), *cover = load_shader(SHADER(film, vs_main), true, 0, 0, 0);
    SDL_GPUShader *water_vs = load_shader(SHADER(water, vs_main), true, 2, 0, 0), *water_fs = load_shader_with(SHADER(water_hard, fs_main), false, 3, 2, 2, props);
    R.water[2] = make_water(water_vs, water_fs);
    SDL_GPUShader *trace = load_shader_with(SHADER(bounce, fs_trace), false, 3, 6, 2, props), *blur = load_shader(SHADER(bounce, fs_blur), false, 2, 3, 0);
    bool ok = make_lit(R.hard, vs, fs, true);
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t bends = i >> 1;
        R.guide[bends][i & 1] = make_pipeline((Want){ .vs = vs[bends], .fs = guide, .corners = { buffers, 2 + bends, all, 9 + bends * 2 }, .color = GUIDE_FORMAT, .depth = true, .two_sided = i & 1 });
        ok = ok && R.guide[bends][i & 1];
    }
    R.trace = make_pipeline((Want){ .vs = cover, .fs = trace, .color = LIGHT_FORMAT, .two_sided = true, .two = true });
    R.blur = make_pipeline((Want){ .vs = cover, .fs = blur, .color = LIGHT_FORMAT, .two_sided = true, .two = true });
    ok = ok && R.trace && R.blur && R.water[2];
    char why[512];
    SDL_strlcpy(why, SDL_GetError(), sizeof why);
    SDL_GPUShader *made[] = { vs[0], vs[1], fs, guide, cover, trace, blur, water_vs, water_fs };
    for (size_t i = 0; i < SDL_arraysize(made); i++) if (made[i]) SDL_ReleaseGPUShader(R.gpu, made[i]);
    SDL_DestroyProperties(props);
    if (!ok) SDL_SetError("%s", why);
    return ok;
#endif
}

static bool make_pipelines(void) {
    SDL_GPUVertexAttribute few[] = {
        { 0, 0, F3, 0 }, { 4, 1, F4, 0 }, { 5, 1, F4, 16 }, { 6, 1, F4, 32 }, { 7, 1, F4, 48 }, { 9, 2, F4, 0 }, { 10, 2, F4, 16 },
    };
    SDL_GPUVertexBufferDescription flat_buffer = { .slot = 0, .pitch = FLAT_FLOATS * 4, .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    SDL_GPUVertexAttribute flat_all[] = { { 0, 0, F2, 0 }, { 1, 0, F2, 8 }, { 2, 0, F4, 16 }, { 3, 0, F1, 32 } };

    SDL_GPUShader *lit_vs[2] = { load_shader(SHADER(lit, vs_main), true, 1, 0, 0), load_shader(SHADER(lit, vs_bent), true, 2, 0, 1) };
    SDL_GPUShader *shadow_vs[2] = { load_shader(SHADER(shadow, vs_main), true, 1, 0, 0), load_shader(SHADER(shadow, vs_bent), true, 2, 0, 1) };
    SDL_GPUShader *lit_fs = load_shader(SHADER(lit, fs_main), false, 3, 4, 0);
    SDL_GPUShader *rays_fs = load_shader(SHADER(rays, fs_main), false, 3, 5, 1);
    SDL_GPUShader *shadow_fs = load_shader(SHADER(shadow, fs_main), false, 0, 0, 0);
    SDL_GPUShader *cover_vs = load_shader(SHADER(film, vs_main), true, 0, 0, 0);
    SDL_GPUShader *film_fs = load_shader(SHADER(film, fs_main), false, 1, 1, 0);
    SDL_GPUShader *sky_fs = load_shader(SHADER(sky, fs_main), false, 2, 1, 0);
    SDL_GPUShader *flat_vs = load_shader(SHADER(flat, vs_main), true, 1, 0, 0);
    SDL_GPUShader *flat_fs = load_shader(SHADER(flat, fs_main), false, 0, 1, 0);

    bool ok = make_lit(R.lit, lit_vs, lit_fs, false) && make_lit(R.traced, lit_vs, rays_fs, true);
    for (uint32_t bends = 0; bends < 2; bends++) {
        SDL_GPUVertexInputState corners = { buffers, 2 + bends, few, 5 + bends * 2 };
        R.shadow[bends] = make_pipeline((Want){ .vs = shadow_vs[bends], .fs = shadow_fs, .corners = corners, .depth = true, .two_sided = true, .bias = true, .deep = true });
        R.lamp_shadow[bends] = make_pipeline((Want){ .vs = shadow_vs[bends], .fs = shadow_fs, .corners = corners, .depth = true, .two_sided = true, .bias = true });
        ok = ok && R.shadow[bends] && R.lamp_shadow[bends];
        for (int sides = 0; sides < 2; sides++) {
            R.first[bends][sides] = make_pipeline((Want){ .vs = shadow_vs[bends], .fs = shadow_fs, .corners = corners, .samples = R.samples, .depth = true, .two_sided = sides });
            ok = ok && R.first[bends][sides];
        }
    }
    R.sky = make_pipeline((Want){ .vs = cover_vs, .fs = sky_fs, .color = LIGHT_FORMAT, .samples = R.samples, .two_sided = true });
    R.film = make_pipeline((Want){ .vs = cover_vs, .fs = film_fs, .color = COLOR_FORMAT, .samples = R.samples, .two_sided = true });
    R.flat = make_pipeline((Want){
        .vs = flat_vs, .fs = flat_fs, .corners = { &flat_buffer, 1, flat_all, SDL_arraysize(flat_all) },
        .color = COLOR_FORMAT, .samples = R.samples, .blended = true, .two_sided = true,
    });
    SDL_GPUShader *air_vs = load_shader(SHADER(air, vs_main), true, 3, 1, 0), *air_fs = load_shader(SHADER(air, fs_main), false, 0, 0, 0);
    SDL_GPUShader *water_vs = load_shader(SHADER(water, vs_main), true, 2, 0, 0), *water_fs[2] = { load_shader(SHADER(water, fs_main), false, 3, 1, 0), load_shader(SHADER(water_rays, fs_main), false, 3, 2, 1) };
    R.air = make_pipeline((Want){ .vs = air_vs, .fs = air_fs, .color = LIGHT_FORMAT, .samples = R.samples, .depth = true, .blended = true, .ready = true, .two_sided = true });
    for (int i = 0; i < 2; i++) R.water[i] = make_water(water_vs, water_fs[i]);
    ok = ok && R.air && R.water[0] && R.water[1];
    char why[512];
    SDL_strlcpy(why, SDL_GetError(), sizeof why);
    SDL_GPUShader *made[] = { air_vs, air_fs, water_vs, water_fs[0], water_fs[1], lit_vs[0], lit_vs[1], shadow_vs[0], shadow_vs[1], lit_fs, rays_fs, shadow_fs, cover_vs, film_fs, sky_fs, flat_vs, flat_fs };
    for (size_t i = 0; i < SDL_arraysize(made); i++) if (made[i]) SDL_ReleaseGPUShader(R.gpu, made[i]);
    if (ok && R.sky && R.film && R.flat) return true;
    SDL_SetError("%s", why);
    return false;
}

static void drop_targets(void) {
    SDL_GPUTexture **all[] = { &R.light, &R.light_flat, &R.depth, &R.smooth, &R.color, &R.guides[0], &R.guides[1], &R.bounces[0], &R.bounces[1], &R.blurred[0], &R.blurred[1], &R.suns[0], &R.suns[1], &R.sun_blurred[0], &R.sun_blurred[1], &R.guide_depth };
    R.remembers = false;
    for (size_t i = 0; i < SDL_arraysize(all); i++) {
        if (*all[i]) SDL_ReleaseGPUTexture(R.gpu, *all[i]);
        *all[i] = NULL;
    }
}

static SDL_GPUTexture *make_target(SDL_GPUTextureFormat format, uint32_t w, uint32_t h, bool many, SDL_GPUTextureUsageFlags usage) {
    return SDL_CreateGPUTexture(R.gpu, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = format, .usage = usage, .width = w, .height = h,
        .layer_count_or_depth = 1, .num_levels = 1, .sample_count = many ? R.samples : SDL_GPU_SAMPLECOUNT_1,
    });
}

static bool make_targets(uint32_t w, uint32_t h, float scale) {
    uint32_t in_w = SDL_max((uint32_t)((float)w * scale + 0.5f), 1u), in_h = SDL_max((uint32_t)((float)h * scale + 0.5f), 1u);
    if (R.color && R.w == w && R.h == h && R.in_w == in_w && R.in_h == in_h) return true;
    const SDL_GPUTextureUsageFlags DRAW = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, READ = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    bool many = R.samples != SDL_GPU_SAMPLECOUNT_1;
    drop_targets();
    R.color = make_target(COLOR_FORMAT, w, h, false, DRAW | READ);
    R.light_flat = make_target(LIGHT_FORMAT, in_w, in_h, false, DRAW | READ);
    R.depth = make_target(DEPTH_FORMAT, in_w, in_h, true, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    if (many) {
        R.smooth = make_target(COLOR_FORMAT, w, h, true, DRAW);
        R.light = make_target(LIGHT_FORMAT, in_w, in_h, true, DRAW);
    }
    if (!R.color || !R.light_flat || !R.depth || (many && (!R.smooth || !R.light))) {
        drop_targets();
        return false;
    }
    R.w = w;
    R.h = h;
    R.in_w = in_w;
    R.in_h = in_h;
    return true;
}

// What bounced light needs, at half the size.
static bool make_bounces(void) {
    if (R.guide_depth) return true;
    const SDL_GPUTextureUsageFlags BOTH = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    uint32_t w = (R.in_w + 1) / 2, h = (R.in_h + 1) / 2;
    bool ok = true;
    for (int i = 0; i < 2; i++) {
        R.guides[i] = make_target(GUIDE_FORMAT, w, h, false, BOTH);
        R.bounces[i] = make_target(LIGHT_FORMAT, w, h, false, BOTH);
        R.blurred[i] = make_target(LIGHT_FORMAT, w, h, false, BOTH);
        R.suns[i] = make_target(LIGHT_FORMAT, w, h, false, BOTH);
        R.sun_blurred[i] = make_target(LIGHT_FORMAT, w, h, false, BOTH);
        ok = ok && R.guides[i] && R.bounces[i] && R.blurred[i] && R.suns[i] && R.sun_blurred[i];
    }
    R.guide_depth = make_target(DEPTH_FORMAT, w, h, false, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    return ok && R.guide_depth;
}

void render_audio_close(void);

void render_close(void) {
    render_audio_close();
    for (size_t i = 0; i < SDL_arraysize(R.pads); i++) if (R.pads[i]) SDL_CloseGamepad(R.pads[i]);
    if (R.gpu) {
        bool well = SDL_WaitForGPUIdle(R.gpu);
        models_close();
        rays_close(well);
        for (uint32_t i = 0; i < R.mesh_count; i++) {
            SDL_ReleaseGPUBuffer(R.gpu, R.meshes[i].vertices);
            SDL_ReleaseGPUBuffer(R.gpu, R.meshes[i].indices);
            SDL_ReleaseGPUBuffer(R.gpu, R.meshes[i].bones);
        }
        for (uint32_t i = 0; i < R.texture_count; i++) SDL_ReleaseGPUTexture(R.gpu, R.textures[i].image);
        drop_targets();
        // SDL ignores NULL in all of these.
        SDL_GPUTexture *pictures[] = { R.font, R.white, R.level, R.shade };
        for (size_t i = 0; i < SDL_arraysize(pictures); i++) SDL_ReleaseGPUTexture(R.gpu, pictures[i]);
        SDL_ReleaseGPUBuffer(R.gpu, R.bones.buffer);
        SDL_ReleaseGPUTransferBuffer(R.gpu, R.bones.staging);
        SDL_ReleaseGPUSampler(R.gpu, R.compare);
        SDL_ReleaseGPUBuffer(R.gpu, R.copies.buffer);
        SDL_ReleaseGPUTransferBuffer(R.gpu, R.copies.staging);
        SDL_ReleaseGPUBuffer(R.gpu, R.shapes.buffer);
        SDL_ReleaseGPUTransferBuffer(R.gpu, R.shapes.staging);
        SDL_ReleaseGPUSampler(R.gpu, R.repeating);
        SDL_ReleaseGPUSampler(R.gpu, R.smoothly);
        SDL_ReleaseGPUSampler(R.gpu, R.blocky);
        for (int i = 0; i < 8; i++) {
            SDL_ReleaseGPUGraphicsPipeline(R.gpu, R.lit[i >> 2][i >> 1 & 1][i & 1]);
            SDL_ReleaseGPUGraphicsPipeline(R.gpu, R.traced[i >> 2][i >> 1 & 1][i & 1]);
            SDL_ReleaseGPUGraphicsPipeline(R.gpu, R.hard[i >> 2][i >> 1 & 1][i & 1]);
        }
        for (int i = 0; i < 4; i++) SDL_ReleaseGPUGraphicsPipeline(R.gpu, R.first[i >> 1][i & 1]);
        for (int i = 0; i < 4; i++) SDL_ReleaseGPUGraphicsPipeline(R.gpu, R.guide[i >> 1][i & 1]);
        SDL_GPUGraphicsPipeline *others[] = { R.trace, R.blur, R.shadow[0], R.shadow[1], R.lamp_shadow[0], R.lamp_shadow[1], R.sky, R.film, R.flat, R.air, R.water[0], R.water[1], R.water[2] };
        for (size_t i = 0; i < SDL_arraysize(others); i++) SDL_ReleaseGPUGraphicsPipeline(R.gpu, others[i]);
        if (R.claimed) SDL_ReleaseWindowFromGPUDevice(R.gpu, R.window);
        SDL_DestroyGPUDevice(R.gpu);
    }
    if (R.window) SDL_DestroyWindow(R.window);
    SDL_Quit();
    SDL_free(F.copies);
    SDL_free(F.balls);
    SDL_free(F.bones);
    SDL_free(F.draws);
    SDL_zero(F);
    SDL_zero(R);
}

static bool make_samplers(void) {
    SDL_GPUSamplerCreateInfo info = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .enable_anisotropy = true, .max_anisotropy = 8, .max_lod = 1000,
    };
    R.repeating = SDL_CreateGPUSampler(R.gpu, &info);
    info.enable_anisotropy = false;
    info.address_mode_u = info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    R.smoothly = SDL_CreateGPUSampler(R.gpu, &info);
    info.min_filter = info.mag_filter = SDL_GPU_FILTER_NEAREST;
    info.max_lod = 0;
    R.blocky = SDL_CreateGPUSampler(R.gpu, &info);
    // Tells whether something is nearer the sun, softened between pixels.
    info.min_filter = info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.enable_compare = true;
    info.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    R.compare = SDL_CreateGPUSampler(R.gpu, &info);
    return R.repeating && R.smoothly && R.blocky && R.compare;
}

static SDL_GPUTexture *one_pixel(uint8_t r, uint8_t g, uint8_t b) {
    SDL_GPUTexture *t = make_target(COLOR_FORMAT, 1, 1, false, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const uint8_t pixel[4] = { r, g, b, 255 };
    if (t && !gpu_upload(pixel, 4, NULL, t, 1, 1, false)) {
        SDL_ReleaseGPUTexture(R.gpu, t);
        t = NULL;
    }
    return t;
}

// The letters, plain stand-ins for missing pictures, and the sun's view.
static bool make_pictures(void) {
    R.font = make_target(SDL_GPU_TEXTUREFORMAT_R8_UNORM, FONT_W, FONT_H, false, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    R.white = one_pixel(255, 255, 255);
    R.level = one_pixel(128, 128, 255);
    R.shade = make_target(DEPTH_FORMAT, SHADOW_SIZE, SHADOW_HEIGHT, false, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    return R.font && R.white && R.level && R.shade && gpu_upload(font_atlas, sizeof font_atlas, NULL, R.font, FONT_W, FONT_H, false);
}

// Opens the window. `hidden` makes one that is never shown, for tests.
int32_t render_open(const uint8_t *title, size_t title_len, int32_t w, int32_t h, int32_t hidden) {
    if (R.gpu) {
        SDL_SetError("the renderer is already open");
        return 0;
    }
    char name[256];
    size_t n = SDL_min(title_len, sizeof name - 1);
    if (n > 0) SDL_memcpy(name, title, n);
    name[n] = 0;
    if (!SDL_Init(SDL_INIT_VIDEO)) return 0;
    // A game without gamepads still works, so failing here is fine.
    if (!hidden) SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    R.window = SDL_CreateWindow(name, w, h, SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : 0));
#ifndef SDL_PLATFORM_WINDOWS
    // On Windows the icon is in the program itself.
    if (R.window && render_finished()) {
        char path[1024];
        SDL_snprintf(path, sizeof path, "%sicon.png", SDL_GetBasePath());
        SDL_Surface *icon = SDL_LoadPNG(path);
        if (icon) SDL_SetWindowIcon(R.window, icon);
        SDL_DestroySurface(icon);
    }
#endif
    if (R.window) R.gpu = SDL_CreateGPUDevice(SHADER_FORMATS, false, NULL);
    if (R.gpu && !hidden) R.claimed = SDL_ClaimWindowForGPUDevice(R.gpu, R.window);
    R.vsync = true;
    if (R.gpu) {
        bool four = SDL_GPUTextureSupportsSampleCount(R.gpu, COLOR_FORMAT, SDL_GPU_SAMPLECOUNT_4)
            && SDL_GPUTextureSupportsSampleCount(R.gpu, LIGHT_FORMAT, SDL_GPU_SAMPLECOUNT_4)
            && SDL_GPUTextureSupportsSampleCount(R.gpu, DEPTH_FORMAT, SDL_GPU_SAMPLECOUNT_4);
        R.samples = four ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
    }
    if (R.gpu && (hidden || R.claimed) && make_samplers() && make_pipelines() && make_pictures()) return 1;
    char why[512];
    SDL_strlcpy(why, SDL_GetError(), sizeof why);
    render_close();
    SDL_SetError("%s", why);
    return 0;
}

int32_t render_title(const uint8_t *title, size_t len) {
    char name[256];
    size_t n = SDL_min(len, sizeof name - 1);
    if (n > 0) SDL_memcpy(name, title, n);
    name[n] = 0;
    return R.window && SDL_SetWindowTitle(R.window, name) ? 1 : 0;
}

// The same for news that is no mistake.
int32_t render_say(const uint8_t *text, size_t len) {
    char line[1024];
    size_t n = SDL_min(len, sizeof line - 1);
    if (n > 0) SDL_memcpy(line, text, n);
    line[n] = 0;
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Shonit Engine", line, R.window) ? 1 : 0;
}

// Says something that cannot be drawn, because there is no window to draw it in.
int32_t render_tell(const uint8_t *text, size_t len) {
    char line[1024];
    size_t n = SDL_min(len, sizeof line - 1);
    if (n > 0) SDL_memcpy(line, text, n);
    line[n] = 0;
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", line);
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The program could not run", line, NULL) ? 1 : 0;
}

static int32_t copy_text(const char *s, uint8_t *out, size_t cap) {
    size_t n = SDL_min(SDL_strlen(s), cap);
    if (n > 0) SDL_memcpy(out, s, n);
    return (int32_t)n;
}

int32_t render_error(uint8_t *out, size_t cap) { return copy_text(SDL_GetError(), out, cap); }

// The graphics system in use, such as "direct3d12" or "vulkan", and the card's name.
int32_t render_device(uint8_t *out, size_t cap) {
    if (!R.gpu) return 0;
    char text[256];
    const char *card = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(R.gpu), SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown card");
    SDL_snprintf(text, sizeof text, "%s on %s", SDL_GetGPUDeviceDriver(R.gpu), card);
    return copy_text(text, out, cap);
}

bool gpu_upload(const void *data, uint32_t size, SDL_GPUBuffer *buffer, SDL_GPUTexture *texture, uint32_t w, uint32_t h, bool smaller) {
    SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size };
    SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(R.gpu, &info);
    if (!staging) return false;
    bool ok = false;
    void *to = SDL_MapGPUTransferBuffer(R.gpu, staging, false);
    if (to) {
        SDL_memcpy(to, data, size);
        SDL_UnmapGPUTransferBuffer(R.gpu, staging);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(R.gpu);
        if (cmd) {
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            if (texture) {
                SDL_GPUTextureTransferInfo from = { .transfer_buffer = staging, .pixels_per_row = w, .rows_per_layer = h };
                SDL_GPUTextureRegion into = { .texture = texture, .w = w, .h = h, .d = 1 };
                SDL_UploadToGPUTexture(copy, &from, &into, false);
            } else {
                SDL_GPUTransferBufferLocation from = { .transfer_buffer = staging };
                SDL_GPUBufferRegion into = { .buffer = buffer, .size = size };
                SDL_UploadToGPUBuffer(copy, &from, &into, false);
            }
            SDL_EndGPUCopyPass(copy);
            if (smaller) SDL_GenerateMipmapsForGPUTexture(cmd, texture);
            ok = SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    SDL_ReleaseGPUTransferBuffer(R.gpu, staging);
    return ok;
}

// `vertices` holds 11 numbers a corner: position, normal, texture position, colour. Returns a mesh number
// from 1, or 0.
uint32_t render_mesh(const float *vertices, size_t floats, const uint32_t *indices, size_t count) { return mesh_with_bones(vertices, floats, indices, count, NULL); }

uint32_t mesh_with_bones(const float *vertices, size_t floats, const uint32_t *indices, size_t count, const float *bones) {
    if (!R.gpu || floats == 0 || floats % CORNER_FLOATS != 0 || count == 0 || count % 3 != 0
        || floats > UINT32_MAX / 4 || count > UINT32_MAX / 4) {
        SDL_SetError("a mesh needs an open renderer, 11 numbers a corner and 3 corners a triangle");
        return 0;
    }
    if (R.mesh_count == MAX_MESHES) {
        SDL_SetError("too many meshes");
        return 0;
    }
    // The GPU must never read past the end of the corners.
    for (size_t i = 0; i < count; i++) {
        if (indices[i] >= floats / CORNER_FLOATS) {
            SDL_SetError("a triangle names a corner that is not there");
            return 0;
        }
    }
    SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = (uint32_t)floats * 4 };
    SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = (uint32_t)count * 4 };
    Mesh m = { .vertices = SDL_CreateGPUBuffer(R.gpu, &vb), .indices = SDL_CreateGPUBuffer(R.gpu, &ib), .count = (uint32_t)count };
    if (!m.vertices || !m.indices || !gpu_upload(vertices, vb.size, m.vertices, NULL, 0, 0, false) || !gpu_upload(indices, ib.size, m.indices, NULL, 0, 0, false)) {
        if (m.vertices) SDL_ReleaseGPUBuffer(R.gpu, m.vertices);
        if (m.indices) SDL_ReleaseGPUBuffer(R.gpu, m.indices);
        return 0;
    }
    if (bones) {
        uint32_t size = (uint32_t)(floats / CORNER_FLOATS) * 32;
        m.bones = SDL_CreateGPUBuffer(R.gpu, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = size });
        if (!m.bones || !gpu_upload(bones, size, m.bones, NULL, 0, 0, false)) {
            SDL_ReleaseGPUBuffer(R.gpu, m.vertices);
            SDL_ReleaseGPUBuffer(R.gpu, m.indices);
            SDL_ReleaseGPUBuffer(R.gpu, m.bones);
            return 0;
        }
    }
    m.tree = rays_add_mesh(vertices, floats / CORNER_FLOATS, indices, count, bones);
    R.meshes[R.mesh_count++] = m;
    return R.mesh_count;
}

// Lets a mesh change its shape from frame to frame, as cloth does. Rays do not see it.
int32_t render_soft(uint32_t mesh, int32_t corners) {
    if (mesh == 0 || mesh > R.mesh_count || corners <= 0) return SDL_SetError("only a mesh that is loaded can be soft"), 0;
    R.meshes[mesh - 1].soft = true;
    R.meshes[mesh - 1].tree = 0;
    R.meshes[mesh - 1].floats = (uint32_t)corners * CORNER_FLOATS;
    return 1;
}

// Gives a soft mesh new corners, as many as it had.
int32_t render_reshape(uint32_t mesh, const float *vertices, size_t floats) {
    if (!R.gpu || mesh == 0 || mesh > R.mesh_count || !R.meshes[mesh - 1].soft || floats != R.meshes[mesh - 1].floats) return SDL_SetError("a new shape needs a soft mesh and as many corners as it has"), 0;
    return gpu_upload(vertices, (uint32_t)floats * 4, R.meshes[mesh - 1].vertices, NULL, 0, 0, false) ? 1 : 0;
}

// How a texture is drawn: 1 with its see-through parts blended, as marks on walls, and 2 from both sides.
int32_t render_drawn_as(uint32_t texture, int32_t how) {
    if (texture == 0 || texture > R.texture_count) return SDL_SetError("a texture that is not loaded was to be drawn in another way"), 0;
    R.textures[texture - 1].material.blended = how & 1;
    R.textures[texture - 1].material.two_sided = how & 2;
    return 1;
}

// `pixels` holds 4 bytes a pixel: red, green, blue, opacity. `pixelated` keeps square pixels when a
// 2D picture is enlarged. Returns a texture number from 1, or 0.
uint32_t render_texture(const uint8_t *pixels, size_t size, int32_t w, int32_t h, int32_t pixelated) {
    if (!R.gpu || w <= 0 || h <= 0 || w > 16384 || h > 16384 || size != (size_t)w * (size_t)h * 4) {
        SDL_SetError("a texture needs an open renderer and exactly 4 bytes a pixel");
        return 0;
    }
    if (R.texture_count == MAX_TEXTURES) {
        SDL_SetError("too many textures");
        return 0;
    }
    uint32_t levels = 1;
    for (int32_t s = SDL_max(w, h); s > 1; s /= 2) levels++;
    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = COLOR_FORMAT,
        // Making the smaller levels draws into them.
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = (uint32_t)w, .height = (uint32_t)h, .layer_count_or_depth = 1, .num_levels = levels,
    };
    SDL_GPUTexture *t = SDL_CreateGPUTexture(R.gpu, &info);
    if (!t) return 0;
    if (!gpu_upload(pixels, (uint32_t)size, NULL, t, info.width, info.height, levels > 1)) {
        SDL_ReleaseGPUTexture(R.gpu, t);
        return 0;
    }
    R.textures[R.texture_count++] = (Texture){
        .image = t, .pixelated = pixelated != 0,
        .material = { .color = t, .base = { 1, 1, 1, 1 }, .rough = 1, .bump = 1, .as_shown = true, .w = info.width, .h = info.height, .levels = levels },
    };
    return R.texture_count;
}

// Makes a texture shine by itself, whatever the light. `strength` 1 is as bright as shown.
int32_t render_glow(uint32_t texture, float strength) {
    if (texture == 0 || texture > R.texture_count) return SDL_SetError("a glow was given to a texture that is not loaded"), 0;
    R.textures[texture - 1].material.glow = strength;
    return 1;
}

// Makes a texture behave like a real surface: how metallic and how rough it is, from 0 to 1.
int32_t render_finish(uint32_t texture, float metal, float rough) {
    if (texture == 0 || texture > R.texture_count) return SDL_SetError("a finish was given to a texture that is not loaded"), 0;
    Material *m = &R.textures[texture - 1].material;
    m->real = true;
    m->metal = metal;
    m->rough = rough;
    return 1;
}

// Lays a texture over the world by itself, one copy every `metres`, whatever the size of the thing that wears it. `bumps` and
// `finish` are textures too, or 0.
int32_t render_cover(uint32_t texture, uint32_t bumps, uint32_t finish, float metres) {
    if (texture == 0 || texture > R.texture_count || bumps > R.texture_count || finish > R.texture_count) return SDL_SetError("a texture that is not loaded was to cover something"), 0;
    if (!(metres > 0.0f && metres < 10000.0f)) return SDL_SetError("a texture can only cover more than 0 metres"), 0;
    Material *m = &R.textures[texture - 1].material;
    m->real = true;
    m->metal = m->rough = 1;
    m->bumps = bumps ? R.textures[bumps - 1].image : NULL;
    m->finish = finish ? R.textures[finish - 1].image : NULL;
    if (!finish) m->metal = 0, m->rough = 0.8f;
    m->metres = metres;
    return 1;
}

// Puts this frame's bytes where the next copy pass can send them.
static bool fill_stream(Stream *s, const void *data, uint32_t size, SDL_GPUBufferUsageFlags usage) {
    if (size == 0) return true;
    if (!s->buffer || s->size < size) {
        uint32_t room = SDL_max(size, 64u * 1024u);
        if (room < UINT32_MAX / 2) room += room / 2;
        SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(R.gpu, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = room });
        SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(R.gpu, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = room });
        if (!buffer || !staging) {
            SDL_ReleaseGPUBuffer(R.gpu, buffer);
            SDL_ReleaseGPUTransferBuffer(R.gpu, staging);
            return false;
        }
        SDL_ReleaseGPUBuffer(R.gpu, s->buffer);
        SDL_ReleaseGPUTransferBuffer(R.gpu, s->staging);
        *s = (Stream){ buffer, staging, room };
    }
    // `true` hands back fresh memory when the GPU is still reading the last frame's.
    void *to = SDL_MapGPUTransferBuffer(R.gpu, s->staging, true);
    if (!to) return false;
    SDL_memcpy(to, data, size);
    SDL_UnmapGPUTransferBuffer(R.gpu, s->staging);
    return true;
}

static void send_stream(SDL_GPUCopyPass *pass, const Stream *s, uint32_t size) {
    if (size == 0) return;
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = s->staging },
        &(SDL_GPUBufferRegion){ .buffer = s->buffer, .size = size }, true);
}

// Hides the pointer and keeps it in the window, so that the mouse can turn a view without end.
int32_t render_hold_mouse(int32_t on) {
    if (!R.window || !R.claimed) return 0;
    if (SDL_GetWindowRelativeMouseMode(R.window) == (on != 0)) return 1;
    return SDL_SetWindowRelativeMouseMode(R.window, on != 0) ? 1 : 0;
}

// Fills the whole screen, or goes back to a window.
int32_t render_fullscreen(int32_t on) {
    if (!R.window || !R.claimed) return 0;
    bool now = (SDL_GetWindowFlags(R.window) & SDL_WINDOW_FULLSCREEN) != 0;
    return now == (on != 0) || SDL_SetWindowFullscreen(R.window, on != 0) ? 1 : 0;
}

// Shows a frame at the screen's refresh rate, or as fast as possible when `on` is 0.
int32_t render_vsync(int32_t on) {
    if (!R.claimed) return 0;
    if (R.vsync == (on != 0)) return 1;
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (!on) {
        if (SDL_WindowSupportsGPUPresentMode(R.gpu, R.window, SDL_GPU_PRESENTMODE_IMMEDIATE)) mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
        else if (SDL_WindowSupportsGPUPresentMode(R.gpu, R.window, SDL_GPU_PRESENTMODE_MAILBOX)) mode = SDL_GPU_PRESENTMODE_MAILBOX;
        else {
            SDL_SetError("this screen always waits for its refresh");
            return 0;
        }
    }
    if (!SDL_SetGPUSwapchainParameters(R.gpu, R.window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) return 0;
    R.vsync = on != 0;
    return 1;
}

// Makes room for `more` things of `size` bytes and returns where they go.
static void *grow(void *list, size_t *room, size_t count, size_t more, size_t size) {
    if (count + more > *room) {
        size_t want = SDL_max((count + more) * 3 / 2, 256);
        void *bigger = SDL_realloc(list, want * size);
        if (!bigger) return NULL;
        *room = want;
        return bigger;
    }
    return list;
}

static float *add_copies(size_t n) {
    float *bigger = grow(F.copies, &F.copy_room, F.copy_count, n, COPY_FLOATS * sizeof(float));
    if (!bigger) return NULL;
    F.copies = bigger;
    F.copy_count += n;
    return F.copies + (F.copy_count - n) * COPY_FLOATS;
}

static bool add_draw(Draw d) {
    Draw *bigger = grow(F.draws, &F.draw_room, F.draw_count, 1, sizeof(Draw));
    if (!bigger) return false;
    F.draws = bigger;
    F.draws[F.draw_count++] = d;
    return true;
}

// Multiplies two 4x4 matrices stored column by column.
static void multiply(const float *a, const float *b, float *out) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            float sum = 0;
            for (int k = 0; k < 4; k++) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
    }
}

// How many numbers describe one model in a frame: 0 which one; 1 its motion, which is an animation, its
// time and whether it holds at its end, the same for the one before, and how far it has changed; 8 the
// matrix that places it; 24 the joint from which on a second motion counts, or -1; 25 that motion; 32 how
// far to bend forwards there; 33 a tint; 36 how much of a ghost it is; three spare.
#define MODEL_FLOATS 40

// Turns the models of a frame into copies, draws and bones.
static bool add_models(const float *models, size_t count) {
    for (size_t i = 0; i < count;) {
        const float *m = models + i * MODEL_FLOATS;
        const Part *parts = NULL;
        uint32_t id = (uint32_t)m[0], part_count = model_parts(id, &parts), bones = model_bones(id);
        if (part_count == 0) return SDL_SetError("a model was drawn that is not loaded");
        int start = -1;
        size_t same = 1;
        if (bones > 0) {
            float *bigger = grow(F.bones, &F.bone_room, F.bone_count, bones, BONE_FLOATS * sizeof(float));
            if (!bigger) return false;
            F.bones = bigger;
            start = (int)F.bone_count;
            model_pose(id, m + 1, (int)m[24], m + 25, m[32], F.bones + F.bone_count * BONE_FLOATS);
            F.bone_count += bones;
        } else {
            // Copies of a stiff model that follow each other are drawn together.
            while (i + same < count && models[(i + same) * MODEL_FLOATS] == m[0] && models[(i + same) * MODEL_FLOATS + 36] == m[36]) same++;
        }
        for (uint32_t p = 0; p < part_count; p++) {
            size_t first = F.copy_count;
            float *to = add_copies(same);
            if (!to) return false;
            for (size_t n = 0; n < same; n++) {
                multiply(m + n * MODEL_FLOATS + 8, parts[p].place, to + n * COPY_FLOATS);
                for (int k = 0; k < 3; k++) to[n * COPY_FLOATS + 16 + k] = m[n * MODEL_FLOATS + 33 + (size_t)k];
                to[n * COPY_FLOATS + 19] = m[36] > 0 ? 2.0f + m[36] : 1.0f;  // Above 2 the shader draws a ghost.
            }
            if (!add_draw((Draw){ &R.meshes[parts[p].mesh - 1], parts[p].material, (uint32_t)first, (uint32_t)same, parts[p].bends ? start : -1, parts[p].material->blended || m[36] > 0 })) return false;
        }
        i += same;
    }
    return true;
}

// What a pass over everything is for: the shadow picture, only the depth, the guide for bounced light, or colours in one of two ways.
typedef enum { SHADOW, FIRST, LIT, TRACED, HARD, GUIDE } Pass;

static void draw_all(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, Pass what, bool scenery) {
    SDL_GPUGraphicsPipeline *now = NULL;
    const Material *worn = NULL;
    bool colored = what == LIT || what == TRACED || what == HARD || what == GUIDE;
    // See-through things come after everything solid.
    for (int clear = 0; clear < (colored && what != GUIDE ? 2 : 1); clear++) {
        for (size_t i = 0; i < F.draw_count; i++) {
            const Draw *d = &F.draws[i];
            const Material *m = d->material;
            // Holes in a picture are only known once its colour is read, so those wait.
            if (d->count == 0 || (m->scenery && !scenery) || d->clear != (clear == 1) || (what == FIRST && m->cutoff > 0)) continue;
            bool bends = d->bones >= 0;
            SDL_GPUGraphicsPipeline *want = what == SHADOW ? R.shadow[bends] : what == FIRST ? R.first[bends][m->two_sided]
                : what == LIT ? R.lit[bends][m->two_sided][clear] : what == HARD ? R.hard[bends][m->two_sided][clear] : what == GUIDE ? R.guide[bends][m->two_sided] : R.traced[bends][m->two_sided][clear];
            if (want != now) {
                SDL_BindGPUGraphicsPipeline(pass, want);
                if (bends) SDL_BindGPUVertexStorageBuffers(pass, 0, &R.bones.buffer, 1);
            }
            now = want;
            if (bends) SDL_PushGPUVertexUniformData(cmd, 1, (float[4]){ (float)d->bones }, 16);
            SDL_GPUBufferBinding buffers[] = { { .buffer = d->mesh->vertices }, { .buffer = R.copies.buffer }, { .buffer = d->mesh->bones } };
            SDL_BindGPUVertexBuffers(pass, 0, buffers, bends ? 3 : 2);
            SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = d->mesh->indices }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            if (colored && m != worn) {
                worn = m;
                SDL_GPUTextureSamplerBinding t[] = {
                    { .texture = m->color ? m->color : R.white, .sampler = R.repeating }, { .texture = m->bumps ? m->bumps : R.level, .sampler = R.repeating },
                    { .texture = m->finish ? m->finish : R.white, .sampler = R.repeating }, { .texture = R.shade, .sampler = R.compare },
                    { .texture = rays_thumbs(), .sampler = R.repeating },
                    { .texture = R.remembers ? R.blurred[0] : R.white, .sampler = R.blocky }, { .texture = R.remembers ? R.guides[R.turn] : R.white, .sampler = R.blocky },
                    { .texture = R.remembers ? R.sun_blurred[0] : R.white, .sampler = R.blocky },
                };
                SDL_BindGPUFragmentSamplers(pass, 0, t, what == HARD ? 8 : what == TRACED ? 5 : 4);
                float numbers[16] = { m->base[0], m->base[1], m->base[2], m->base[3], m->metal, m->rough, m->bump, m->cutoff, m->real ? (bends ? 2.0f : 1.0f) : 0.0f, m->as_shown ? 1.0f : 0.0f, m->glow, m->living ? 1.0f : m->leaf ? (m->scenery ? 4.0f : 2.0f) : m->scenery ? 3.0f : 0.0f, m->metres };
                SDL_PushGPUFragmentUniformData(cmd, 1, numbers, sizeof numbers);
            }
            SDL_DrawGPUIndexedPrimitives(pass, d->mesh->count, d->count, 0, 0, d->first);
        }
    }
}

// What a lamp sees through one square: its middle, how far it reaches, three directions, how wide it sees and from how near.
typedef struct { float at[3], reach, f[3], r[3], u[3], wide, first; } Sight;

static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Measures a ball around each solid copy.
static bool make_balls(void) {
    float *bigger = grow(F.balls, &F.ball_room, 0, F.copy_count, 4 * sizeof(float));
    if (!bigger) return F.copy_count == 0;
    F.balls = bigger;
    for (size_t i = 0; i < F.draw_count; i++) {
        const Draw *d = &F.draws[i];
        float lo[3], hi[3];
        bool known = rays_box(d->mesh->tree, lo, hi);
        for (uint32_t n = d->first; n < d->first + d->count; n++) {
            const float *m = F.copies + (size_t)n * COPY_FLOATS;
            float *ball = F.balls + (size_t)n * 4, half = 0, large = 0;
            for (int k = 0; k < 3; k++) {
                ball[k] = m[12 + k];
                for (int c = 0; c < 3; c++) ball[k] += m[c * 4 + k] * (lo[c] + hi[c]) * 0.5f;
                half += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
                large = SDL_max(large, dot3(m + k * 4, m + k * 4));
            }
            // Arms and legs of characters move out of the shape that they were made in.
            ball[3] = known ? SDL_sqrtf(half * large) * (d->bones >= 0 ? 1.8f : 1.0f) : 1e9f;
        }
    }
    return true;
}

static bool in_sight(const Sight *s, const float *ball) {
    float d[3] = { ball[0] - s->at[0], ball[1] - s->at[1], ball[2] - s->at[2] }, r = ball[3];
    float away = s->reach + r, ahead = dot3(d, s->f);
    if (ahead < -r || dot3(d, d) > away * away) return false;
    float edge = ahead * s->wide + r * SDL_sqrtf(1.0f + s->wide * s->wide);
    return SDL_fabsf(dot3(d, s->r)) <= edge && SDL_fabsf(dot3(d, s->u)) <= edge;
}

// Draws the depth of everything solid that a lamp sees.
static void draw_sight(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const Sight *s, uint32_t square) {
    SDL_Rect area = { (int)(square % 8 * SQUARE), (int)(SHADOW_SIZE + square / 8 * SQUARE), SQUARE, SQUARE };
    SDL_SetGPUViewport(pass, &(SDL_GPUViewport){ (float)area.x, (float)area.y, SQUARE, SQUARE, 0.0f, 1.0f });
    SDL_SetGPUScissor(pass, &area);
    float view[16], z = s->reach / (s->reach - s->first);
    for (int k = 0; k < 3; k++) {
        view[k * 4] = s->r[k] / s->wide;
        view[k * 4 + 1] = s->u[k] / s->wide;
        view[k * 4 + 2] = s->f[k] * z;
        view[k * 4 + 3] = s->f[k];
    }
    view[12] = -dot3(s->at, s->r) / s->wide;
    view[13] = -dot3(s->at, s->u) / s->wide;
    view[14] = -(dot3(s->at, s->f) + s->first) * z;
    view[15] = -dot3(s->at, s->f);
    SDL_PushGPUVertexUniformData(cmd, 0, view, sizeof view);
    int now = -1;
    for (size_t i = 0; i < F.draw_count; i++) {
        const Draw *d = &F.draws[i];
        // What shines by itself, such as the lamp's own glass, throws no shadow.
        if (d->clear || d->material->scenery || d->material->glow > 0) continue;
        bool bends = d->bones >= 0, bound = false;
        for (uint32_t n = 0; n < d->count;) {
            uint32_t from = n;
            while (n < d->count && in_sight(s, F.balls + (size_t)(d->first + n) * 4)) n++;
            if (n == from) {
                n++;
                continue;
            }
            if (!bound) {
                bound = true;
                if (now != bends) {
                    SDL_BindGPUGraphicsPipeline(pass, R.lamp_shadow[bends]);
                    if (bends) SDL_BindGPUVertexStorageBuffers(pass, 0, &R.bones.buffer, 1);
                }
                now = bends;
                if (bends) SDL_PushGPUVertexUniformData(cmd, 1, (float[4]){ (float)d->bones }, 16);
                SDL_GPUBufferBinding buffers[] = { { .buffer = d->mesh->vertices }, { .buffer = R.copies.buffer }, { .buffer = d->mesh->bones } };
                SDL_BindGPUVertexBuffers(pass, 0, buffers, bends ? 3 : 2);
                SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = d->mesh->indices }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            }
            SDL_DrawGPUIndexedPrimitives(pass, d->mesh->count, n - from, 0, 0, d->first + from);
        }
    }
}

// What every lamp with shadows sees. The directions are the same as in lamps.hlsli.
static void draw_lamps(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const float *lamps) {
    int count = SDL_clamp((int)lamps[0], 0, LAMPS);
    bool ready = false;
    for (int i = 0; i < count; i++) {
        const float *l = lamps + 4 + i * 16;
        bool spot = l[11] > -1.5f;
        int first = (int)l[7] - 1, faces = spot ? 1 : 6;
        if (first < 0 || first + faces > SQUARES || SDL_fabsf(l[3]) <= LAMP_NEAR * 2) continue;
        if (!ready && !make_balls()) return;
        ready = true;
        for (int face = 0; face < faces; face++) {
            Sight s = { .at = { l[0], l[1], l[2] }, .reach = SDL_fabsf(l[3]), .wide = 1.04f, .first = LAMP_NEAR };
            if (spot) {
                SDL_memcpy(s.f, l + 8, sizeof s.f);
                s.wide = SDL_sqrtf(SDL_max(1.0f - l[11] * l[11], 0.0f)) / SDL_max(l[11], 0.05f) * 1.04f;
                // A panel's beam is as wide as the panel where it begins, as if it came from a place behind it.
                float behind = SDL_max(SDL_sqrtf(dot3(l + 12, l + 12)), l[15]) / s.wide;
                for (int k = 0; k < 3; k++) s.at[k] -= s.f[k] * behind;
                s.reach += behind;
                s.first += behind;
            } else s.f[face / 2] = face % 2 ? -1.0f : 1.0f;
            float up[3] = { 0, 1, 0 };
            if (SDL_fabsf(s.f[1]) > 0.99f) up[0] = 1, up[1] = 0;
            for (int k = 0; k < 3; k++) s.r[k] = up[(k + 1) % 3] * s.f[(k + 2) % 3] - up[(k + 2) % 3] * s.f[(k + 1) % 3];
            float len = SDL_sqrtf(dot3(s.r, s.r));
            for (int k = 0; k < 3; k++) s.r[k] /= len;
            for (int k = 0; k < 3; k++) s.u[k] = s.f[(k + 1) % 3] * s.r[(k + 2) % 3] - s.f[(k + 2) % 3] * s.r[(k + 1) % 3];
            draw_sight(cmd, pass, &s, (uint32_t)(first + face));
        }
    }
}

// Lists everything solid for the rays.
static bool add_to_rays(bool hard) {
    if (!rays_begin(hard)) return false;
    for (size_t i = 0; i < F.draw_count; i++) {
        const Draw *d = &F.draws[i];
        if (d->clear || d->material->scenery) continue;
        const float *pose = d->bones >= 0 ? F.bones + (size_t)d->bones * BONE_FLOATS : NULL;
        for (uint32_t n = 0; n < d->count; n++) if (!rays_add_thing(d->mesh->tree, F.copies + (size_t)(d->first + n) * COPY_FLOATS, pose, d->material)) return false;
    }
    return true;
}

// The sun's view of what is within `reach` ahead of the camera, as a matrix. Returns the size of one of
// its pixels in the world.
static float aim_sun(const float *eye, const float *ahead, const float *sun, float reach, float *out) {
    float half = reach * 0.5f;
    float up[3] = { 0, 1, 0 };
    if (SDL_fabsf(sun[1]) > 0.99f) up[0] = 1, up[1] = 0;
    float r[3] = { up[1] * sun[2] - up[2] * sun[1], up[2] * sun[0] - up[0] * sun[2], up[0] * sun[1] - up[1] * sun[0] };
    float len = SDL_sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (int k = 0; k < 3; k++) r[k] /= len;
    float u[3] = { sun[1] * r[2] - sun[2] * r[1], sun[2] * r[0] - sun[0] * r[2], sun[0] * r[1] - sun[1] * r[0] };
    float pixel = 2.0f * half / SHADOW_SIZE, x = 0, y = 0, z = 0;
    for (int k = 0; k < 3; k++) {
        float middle = eye[k] + ahead[k] * half * 0.8f;
        x += middle * r[k];
        y += middle * u[k];
        z += middle * sun[k];
    }
    // Moving in whole pixels keeps the edges of shadows from crawling as the camera moves.
    x = SDL_floorf(x / pixel) * pixel;
    y = SDL_floorf(y / pixel) * pixel;
    float deep = half + 60.0f;
    for (int k = 0; k < 3; k++) {
        out[k * 4] = r[k] / half;
        out[k * 4 + 1] = u[k] / half;
        out[k * 4 + 2] = -sun[k] / (2.0f * deep);
        out[k * 4 + 3] = 0;
    }
    out[12] = -x / half;
    out[13] = -y / half;
    out[14] = 0.5f + z / (2.0f * deep);
    out[15] = 1;
    return pixel;
}

// Works out the light that bounces between surfaces, into R.blurred[0].
static void bounce_light(SDL_GPUCommandBuffer *cmd, const float *settings, const float *light) {
    bool fresh = !R.remembers;
    R.remembers = false;
    R.turn ^= 1;
    R.frame = (R.frame + 1) % 4096;
    SDL_GPUColorTargetInfo to = { .texture = R.guides[R.turn], .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE };
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = R.guide_depth, .clear_depth = 1.0f, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &to, 1, &depth);
    SDL_PushGPUVertexUniformData(cmd, 0, settings, 20 * sizeof(float));
    SDL_PushGPUFragmentUniformData(cmd, 0, light, 40 * sizeof(float));
    draw_all(cmd, pass, GUIDE, false);
    SDL_EndGPURenderPass(pass);

    float look[32] = { 0 };
    SDL_memcpy(look, settings + 32, 12 * sizeof(float));
    SDL_memcpy(look + 12, R.old_camera, sizeof R.old_camera);
    look[3] = (float)R.frame;
    look[7] = settings[50];
    look[11] = fresh ? 1.0f : 0.0f;
    SDL_GPUColorTargetInfo both[2] = {
        { .texture = R.bounces[R.turn], .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE },
        { .texture = R.suns[R.turn], .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE },
    };
    pass = SDL_BeginGPURenderPass(cmd, both, 2, NULL);
    SDL_BindGPUGraphicsPipeline(pass, R.trace);
    SDL_GPUTextureSamplerBinding seen[] = {
        { R.guides[R.turn], R.blocky }, { R.guides[R.turn ^ 1], R.blocky }, { R.bounces[R.turn ^ 1], R.blocky }, { rays_thumbs(), R.repeating },
        { R.suns[R.turn ^ 1], R.blocky }, { R.shade, R.compare },
    };
    SDL_BindGPUFragmentSamplers(pass, 0, seen, 6);
    rays_bind(pass);
    SDL_PushGPUFragmentUniformData(cmd, 1, look, sizeof look);
    SDL_PushGPUFragmentUniformData(cmd, 2, settings + 48, LAMP_FLOATS * sizeof(float));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);

    // Wide first, then finer. It ends in blurred[0].
    SDL_GPUTexture *last = R.bounces[R.turn], *last_sun = R.suns[R.turn];
    for (int i = BLURS - 1; i >= 0; i--) {
        both[0].texture = R.blurred[i & 1];
        both[1].texture = R.sun_blurred[i & 1];
        pass = SDL_BeginGPURenderPass(cmd, both, 2, NULL);
        SDL_BindGPUGraphicsPipeline(pass, R.blur);
        SDL_BindGPUFragmentSamplers(pass, 0, (SDL_GPUTextureSamplerBinding[]){ { last, R.blocky }, { R.guides[R.turn], R.blocky }, { last_sun, R.blocky } }, 3);
        look[3] = (float)(1 << i);
        SDL_PushGPUFragmentUniformData(cmd, 1, look, 12 * sizeof(float));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        last = both[0].texture;
        last_sun = both[1].texture;
    }
    SDL_memcpy(R.old_camera, settings, sizeof R.old_camera);
    R.remembers = true;
}

// `effects` are drawn after everything solid. EFFECT_FLOATS numbers each: 1 for steam and the like or 2 for water, how many
// specks there are, two spare, then what air.hlsl or water.hlsl wants to know.
#define EFFECT_FLOATS 64
static void draw_effects(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, const float *settings, const float *effects, size_t count, int way) {
    if (count == 0) return;
    SDL_PushGPUVertexUniformData(cmd, 0, settings, 20 * sizeof(float));
    int now = 0;
    for (size_t i = 0; i < count; i++) {
        const float *e = effects + i * EFFECT_FLOATS;
        SDL_GPUTextureSamplerBinding t[] = { { .texture = R.shade, .sampler = R.compare }, { .texture = rays_thumbs(), .sampler = R.repeating } };
        if (e[0] == 1.0f) {
            if (now != 1) {
                SDL_BindGPUGraphicsPipeline(pass, R.air);
                SDL_PushGPUVertexUniformData(cmd, 2, settings + 48, LAMP_FLOATS * sizeof(float));
                SDL_BindGPUVertexSamplers(pass, 0, t, 1);
            }
            SDL_PushGPUVertexUniformData(cmd, 1, e + 4, 44 * sizeof(float));
            SDL_DrawGPUPrimitives(pass, (uint32_t)SDL_clamp(e[1], 0.0f, 200000.0f) * 6, 1, 0, 0);
        } else {
            if (now != 2) {
                SDL_BindGPUGraphicsPipeline(pass, R.water[way]);
                SDL_BindGPUFragmentSamplers(pass, 0, t, way ? 2 : 1);
                if (way) rays_bind(pass);
            }
            SDL_PushGPUVertexUniformData(cmd, 1, e + 4, 8 * sizeof(float));
            SDL_PushGPUFragmentUniformData(cmd, 1, e + 4, 48 * sizeof(float));
            SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
        }
        now = (int)e[0];
    }
}

// The picture behind the next frame: a texture or 0 for none, its lowest and highest angle, how bright it is and how far it is turned.
void render_backdrop(uint32_t texture, float low, float high, float bright, float turn) {
    // Comparisons with something that is not a number are false.
    bool sane = low > -91 && high < 91 && high > low + 0.01f && bright >= 0 && bright < 1000 && turn > -1e6f && turn < 1e6f;
    R.backdrop = sane ? texture : 0;
    R.backdrop_look[0] = low;
    R.backdrop_look[1] = high;
    R.backdrop_look[2] = bright;
    R.backdrop_look[3] = turn;
}

// Draws and shows one frame.
//
// `settings`, SETTING_FLOATS numbers: 0 the camera matrix, column by column; 16 where the camera is; 20 the sun
// direction and ambient light; 24 the sky colour and the fog distance; 28 whether to use linear light,
// the sun's strength, the exposure and how far shadows reach; 32 the way ahead; 36 and 40 right and up,
// scaled to the edge of the window; 44 rays to the sun for each pixel, or 0 for no ray tracing, how
// large the sun looks, rays for each pixel of a mirror, and the size 3D is drawn at, from 0.25 to 1;
// 48 how many lamps there are, 1 to let the card's ray tracing hardware do that work, with it
// rays for each pixel for light that bounces or 0 for none, how strong the light of the sky is, then 16 for each, and
// after those the wet areas, as in common.hlsli.
// `copies`: 20 numbers for each copy, which are the matrix that places it and its tint.
// `batches`: 5 numbers each, which are a mesh, a texture, the first copy, how many copies, and 1 when
// they are see-through.
// `models`: MODEL_FLOATS numbers each.
// `shapes`: 9 numbers for each corner of the 2D triangles, as in flat.hlsl.
// `layers`: 3 numbers each, which are a texture (or 0 for text and plain shapes), the first corner and
// how many corners.
int32_t render_frame(const float *settings, size_t settings_len, const float *copies, size_t floats, const uint32_t *batches, size_t batch_len,
                     const float *models, size_t model_len, const float *shapes, size_t shape_len, const uint32_t *layers, size_t layer_len, const float *effects, size_t effect_len) {
    if (!R.gpu || settings_len != SETTING_FLOATS || floats % COPY_FLOATS != 0 || floats > UINT32_MAX / 8 || batch_len % 5 != 0 || model_len % MODEL_FLOATS != 0
        || shape_len % FLAT_FLOATS != 0 || shape_len > UINT32_MAX / 8 || layer_len % 3 != 0 || effect_len % EFFECT_FLOATS != 0) {
        SDL_SetError("render_frame needs an open renderer and whole copies, batches, models, shapes and layers");
        return 0;
    }
    size_t count = floats / COPY_FLOATS, corners = shape_len / FLAT_FLOATS;
    F.copy_count = F.bone_count = F.draw_count = 0;
    float *kept = add_copies(count);
    if (count > 0 && !kept) return 0;
    if (count > 0) SDL_memcpy(kept, copies, floats * 4);
    bool ok = true;
    for (size_t i = 0; i < batch_len && ok; i += 5) {
        const uint32_t *b = batches + i;
        ok = b[0] != 0 && b[0] <= R.mesh_count && b[1] != 0 && b[1] <= R.texture_count && b[2] <= count && b[3] <= count - b[2];
        if (ok) ok = add_draw((Draw){ &R.meshes[b[0] - 1], &R.textures[b[1] - 1].material, b[2], b[3], -1, b[4] != 0 || R.textures[b[1] - 1].material.blended });
    }
    for (size_t i = 0; i < layer_len && ok; i += 3) {
        const uint32_t *l = layers + i;
        ok = l[0] <= R.texture_count && l[1] <= corners && l[2] <= corners - l[1];
    }
    if (!ok) {
        SDL_SetError("something was drawn with a mesh or texture that is not loaded");
        return 0;
    }
    if (!add_models(models, model_len / MODEL_FLOATS)) return 0;
    bool traced = settings[44] > 0.0f;
    // Without the hardware, or when it fails, ordinary shaders trace the rays.
    bool hard = traced && settings[49] > 0.5f && rays_can_be_hard();
    if (hard && !make_hard()) {
        rays_give_up(SDL_GetError());
        hard = false;
    }
    if (hard && !add_to_rays(true)) {
        rays_give_up(SDL_GetError());
        hard = false;
    }
    if (traced && !hard && !add_to_rays(false)) return 0;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(R.window, &w, &h);
    if (!make_targets((uint32_t)SDL_max(w, 1), (uint32_t)SDL_max(h, 1), SDL_clamp(settings[47], 0.25f, 1.0f))) return 0;
    uint32_t copies_size = (uint32_t)(F.copy_count * COPY_FLOATS * 4), shapes_size = (uint32_t)shape_len * 4;
    uint32_t bones_size = (uint32_t)(F.bone_count * BONE_FLOATS * 4);
    if (!fill_stream(&R.copies, F.copies, copies_size, SDL_GPU_BUFFERUSAGE_VERTEX)
        || !fill_stream(&R.bones, F.bones, bones_size, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ)
        || !fill_stream(&R.shapes, shapes, shapes_size, SDL_GPU_BUFFERUSAGE_VERTEX)) return 0;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(R.gpu);
    if (!cmd) return 0;
    if (copies_size + shapes_size + bones_size > 0) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        send_stream(copy, &R.copies, copies_size);
        send_stream(copy, &R.bones, bones_size);
        send_stream(copy, &R.shapes, shapes_size);
        SDL_EndGPUCopyPass(copy);
    }
    if (traced && !rays_send(cmd)) {
        char why[256];
        SDL_strlcpy(why, SDL_GetError(), sizeof why);
        SDL_SubmitGPUCommandBuffer(cmd);
        SDL_SetError("%s", why);
        if (!hard) return 0;
        rays_give_up(why);
        return render_frame(settings, settings_len, copies, floats, batches, batch_len, models, model_len, shapes, shape_len, layers, layer_len, effects, effect_len);
    }
    const float *eye = settings + 16, *sun = settings + 20, *sky = settings + 24, *film = settings + 28, *ahead = settings + 32;

    // What the sun sees. Without shadows the picture is only wiped, because it still has to be there.
    float light[40] = { 0 };
    SDL_GPUDepthStencilTargetInfo shade = {
        .texture = R.shade, .clear_depth = 1.0f, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &shade);
    // With rays, it tells quickly where the sun surely shines and where it surely does not.
    bool shadows = film[3] > 0.0f || traced;
    if (shadows) {
        light[31] = aim_sun(eye, ahead, sun, film[3] > 0.0f ? film[3] : 45.0f, light);
        SDL_PushGPUVertexUniformData(cmd, 0, light, 16 * sizeof(float));
        SDL_SetGPUViewport(pass, &(SDL_GPUViewport){ 0, 0, SHADOW_SIZE, SHADOW_SIZE, 0.0f, 1.0f });
        SDL_SetGPUScissor(pass, &(SDL_Rect){ 0, 0, SHADOW_SIZE, SHADOW_SIZE });
        draw_all(cmd, pass, SHADOW, !traced);
    }
    draw_lamps(cmd, pass, settings + 48);
    SDL_EndGPURenderPass(pass);

    // The 3D scene.
    SDL_memcpy(light + 16, sun, 4 * sizeof(float));
    SDL_memcpy(light + 20, sky, 4 * sizeof(float));
    SDL_memcpy(light + 24, eye, 3 * sizeof(float));
    light[27] = film[0];
    light[28] = film[1];
    light[29] = shadows ? 1.0f : 0.0f;
    light[30] = 1.0f / SHADOW_SIZE;
    light[32] = settings[44];
    light[33] = settings[45];
    light[34] = (float)rays_root();
    light[35] = settings[46];
    light[37] = 1.0f / (float)R.in_w;
    light[38] = 1.0f / (float)R.in_h;
    light[39] = settings[51];
    // Only for light as in a photograph.
    if (hard && settings[50] > 0.5f && film[0] > 0.5f && make_bounces()) {
        bounce_light(cmd, settings, light);
        light[36] = 1.0f;
    } else {
        R.remembers = false;
    }
    SDL_GPUColorTargetInfo color = {
        .texture = R.light ? R.light : R.light_flat, .clear_color = { sky[0], sky[1], sky[2], 1.0f },
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = R.light ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
        .resolve_texture = R.light ? R.light_flat : NULL, .cycle = true, .cycle_resolve_texture = R.light != NULL,
    };
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = R.depth, .clear_depth = 1.0f,
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE, .cycle = true,
    };
    if (film[0] > 0.5f) {
        // The sky has a pass of its own, because it does not use depth.
        SDL_GPUColorTargetInfo first = color;
        first.store_op = SDL_GPU_STOREOP_STORE;
        first.resolve_texture = NULL;
        first.cycle_resolve_texture = false;
        pass = SDL_BeginGPURenderPass(cmd, &first, 1, NULL);
        float look[28] = { 0 };
        SDL_memcpy(look, ahead, 12 * sizeof(float));
        SDL_memcpy(look + 12, sun, 3 * sizeof(float));
        look[15] = film[1];
        SDL_memcpy(look + 16, sky, 4 * sizeof(float));
        SDL_memcpy(look + 20, eye, 3 * sizeof(float));
        SDL_GPUTexture *far_away = R.backdrop && R.backdrop <= R.texture_count ? R.textures[R.backdrop - 1].image : NULL;
        if (far_away) SDL_memcpy(look + 24, R.backdrop_look, 4 * sizeof(float));
        SDL_BindGPUGraphicsPipeline(pass, R.sky);
        SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ .texture = far_away ? far_away : R.white, .sampler = R.repeating }, 1);
        SDL_PushGPUFragmentUniformData(cmd, 0, look, sizeof look);
        SDL_PushGPUFragmentUniformData(cmd, 1, settings + 48, LAMP_FLOATS * sizeof(float));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        color.load_op = SDL_GPU_LOADOP_LOAD;
        color.cycle = false;
    }
    SDL_PushGPUVertexUniformData(cmd, 0, settings, 20 * sizeof(float));
    if (traced) {
        depth.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &depth);
        draw_all(cmd, pass, FIRST, true);
        SDL_EndGPURenderPass(pass);
        depth.load_op = SDL_GPU_LOADOP_LOAD;
        depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth.cycle = false;
    }
    pass = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
    if (traced) rays_bind(pass);
    SDL_PushGPUFragmentUniformData(cmd, 0, light, sizeof light);
    SDL_PushGPUFragmentUniformData(cmd, 2, settings + 48, LAMP_FLOATS * sizeof(float));
    draw_all(cmd, pass, hard ? HARD : traced ? TRACED : LIT, true);
    // They are only right in light as in a photograph.
    if (film[0] > 0.5f) draw_effects(cmd, pass, settings, effects, effect_len / EFFECT_FLOATS, hard ? 2 : traced ? 1 : 0);
    SDL_EndGPURenderPass(pass);

    // Onto film, with 2D on top.
    color = (SDL_GPUColorTargetInfo){
        .texture = R.smooth ? R.smooth : R.color, .load_op = SDL_GPU_LOADOP_DONT_CARE,
        .store_op = R.smooth ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
        .resolve_texture = R.smooth ? R.color : NULL,
    };
    pass = SDL_BeginGPURenderPass(cmd, &color, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, R.film);
    SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ R.light_flat, R.in_w == R.w && R.in_h == R.h ? R.blocky : R.smoothly }, 1);
    SDL_PushGPUFragmentUniformData(cmd, 0, (float[4]){ film[0], film[2], 1.0f / (float)R.w, 1.0f / (float)R.h }, 16);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    if (shapes_size > 0) {
        SDL_BindGPUGraphicsPipeline(pass, R.flat);
        SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = R.shapes.buffer }, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, (float[4]){ (float)R.w, (float)R.h }, 4 * sizeof(float));
    }
    for (size_t i = 0; i < layer_len; i += 3) {
        const uint32_t *l = layers + i;
        if (l[2] == 0) continue;
        SDL_GPUTextureSamplerBinding t = { .texture = R.font, .sampler = R.smoothly };
        if (l[0] > 0) {
            t.texture = R.textures[l[0] - 1].image;
            if (R.textures[l[0] - 1].pixelated) t.sampler = R.blocky;
        }
        SDL_BindGPUFragmentSamplers(pass, 0, &t, 1);
        SDL_DrawGPUPrimitives(pass, l[2], 1, l[1], 0);
    }
    SDL_EndGPURenderPass(pass);
    // From here on the processor mostly waits.
    Uint64 since = SDL_GetTicksNS();
    if (R.claimed) {
        SDL_GPUTexture *screen = NULL;
        Uint32 sw = 0, sh = 0;
        ok = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, R.window, &screen, &sw, &sh);
        // There is no screen texture while the window is minimised.
        if (screen) {
            SDL_GPUBlitInfo blit = {
                .source = { .texture = R.color, .w = R.w, .h = R.h },
                .destination = { .texture = screen, .w = sw, .h = sh },
                .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR,
            };
            SDL_BlitGPUTexture(cmd, &blit);
        } else {
            SDL_Delay(10);
        }
    }
    // Once a screen texture is taken the commands must be sent, even after an error.
    ok = SDL_SubmitGPUCommandBuffer(cmd) && ok;
    R.waited = SDL_GetTicksNS() - since;
    return ok ? 1 : 0;
}

// Where a ray meets a model or, when that is 0, a mesh, both standing where they were made. `ray` is where
// it starts and which way it goes, and the answer counts in lengths of that way. -1 is a miss.
float render_pick(uint32_t model, uint32_t mesh, const float *ray, size_t len) {
    if (len != 6) return -1;
    float best = 1e9f;
    const Part *parts = NULL;
    uint32_t n = model_parts(model, &parts);
    for (uint32_t i = 0; i < n; i++) {
        if (parts[i].mesh == 0 || parts[i].mesh > R.mesh_count) continue;
        // Back through the matrix that places the part.
        const float *x = parts[i].place, *y = x + 4, *z = x + 8, *o = x + 12;
        float r[3][3] = {
            { y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0] },
            { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] },
            { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] },
        };
        float det = x[0] * r[0][0] + x[1] * r[0][1] + x[2] * r[0][2], at[3], way[3];
        if (SDL_fabsf(det) < 1e-20f) continue;
        for (int k = 0; k < 3; k++) {
            at[k] = way[k] = 0;
            for (int c = 0; c < 3; c++) {
                at[k] += r[k][c] * (ray[c] - o[c]) / det;
                way[k] += r[k][c] * ray[3 + c] / det;
            }
        }
        best = rays_hit(R.meshes[parts[i].mesh - 1].tree, at, way, best);
    }
    if (model == 0 && mesh > 0 && mesh <= R.mesh_count) best = rays_hit(R.meshes[mesh - 1].tree, ray, ray + 3, best);
    return best < 1e9f ? best : -1;
}

// The box around a model or, when that is 0, a mesh: its lowest corner, then its highest.
int32_t render_box_of(uint32_t model, uint32_t mesh, float *out, size_t len) {
    if (len != 6) return 0;
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f }, a[3], b[3];
    const Part *parts = NULL;
    uint32_t n = model_parts(model, &parts);
    for (uint32_t i = 0; i < n; i++) {
        if (parts[i].mesh == 0 || parts[i].mesh > R.mesh_count || !rays_box(R.meshes[parts[i].mesh - 1].tree, a, b)) continue;
        for (int corner = 0; corner < 8; corner++) {
            for (int k = 0; k < 3; k++) {
                float v = parts[i].place[12 + k];
                for (int c = 0; c < 3; c++) v += parts[i].place[c * 4 + k] * (corner >> c & 1 ? b[c] : a[c]);
                lo[k] = SDL_min(lo[k], v);
                hi[k] = SDL_max(hi[k], v);
            }
        }
    }
    if (model == 0 && mesh > 0 && mesh <= R.mesh_count && rays_box(R.meshes[mesh - 1].tree, a, b)) {
        SDL_memcpy(lo, a, sizeof lo);
        SDL_memcpy(hi, b, sizeof hi);
    }
    if (lo[0] > hi[0]) return 0;
    SDL_memcpy(out, lo, sizeof lo);
    SDL_memcpy(out + 3, hi, sizeof hi);
    return 1;
}

// 1 when the card has ray tracing hardware that can be used.
int32_t render_ray_hardware(void) { return rays_can_be_hard() ? 1 : 0; }

// What the last frame drew: draws, copies, triangles in thousands, bones.
void render_drawn(uint32_t *out, size_t len) {
    if (len != 4) return;
    uint64_t corners = 0;
    for (size_t i = 0; i < F.draw_count; i++) corners += (uint64_t)F.draws[i].mesh->count * F.draws[i].count;
    out[0] = (uint32_t)F.draw_count, out[1] = (uint32_t)F.copy_count, out[2] = (uint32_t)(corners / 3000), out[3] = (uint32_t)F.bone_count;
}

// How long the last frame waited for the graphics card or the screen, in nanoseconds.
int64_t render_waited(void) { return (int64_t)R.waited; }

// The size of the last frame in pixels, packed as width * 65536 + height.
uint32_t render_size(void) {
    int w = 0, h = 0;
    if (R.window) SDL_GetWindowSizeInPixels(R.window, &w, &h);
    return ((uint32_t)SDL_max(w, 1) << 16) | ((uint32_t)SDL_max(h, 1) & 0xffff);
}

// Copies the last finished frame into `out`, 4 bytes a pixel from the top left. Slow; for tests.
int32_t render_read(uint8_t *out, size_t size) {
    if (!R.gpu || !R.color || size != (size_t)R.w * R.h * 4) {
        SDL_SetError("render_read needs a finished frame and room for every pixel");
        return 0;
    }
    SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = (uint32_t)size };
    SDL_GPUTransferBuffer *back = SDL_CreateGPUTransferBuffer(R.gpu, &info);
    if (!back) return 0;
    bool ok = false;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(R.gpu);
    if (cmd) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion from = { .texture = R.color, .w = R.w, .h = R.h, .d = 1 };
        SDL_GPUTextureTransferInfo into = { .transfer_buffer = back, .pixels_per_row = R.w, .rows_per_layer = R.h };
        SDL_DownloadFromGPUTexture(copy, &from, &into);
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (fence) {
            SDL_WaitForGPUFences(R.gpu, true, &fence, 1);
            SDL_ReleaseGPUFence(R.gpu, fence);
            void *p = SDL_MapGPUTransferBuffer(R.gpu, back, false);
            if (p) {
                SDL_memcpy(out, p, size);
                SDL_UnmapGPUTransferBuffer(R.gpu, back);
                ok = true;
            }
        }
    }
    SDL_ReleaseGPUTransferBuffer(R.gpu, back);
    return ok ? 1 : 0;
}

// Key numbers match engine/input.blood.
static int32_t key_number(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: return 63232;
        case SDLK_DOWN: return 63233;
        case SDLK_LEFT: return 63234;
        case SDLK_RIGHT: return 63235;
        case SDLK_BACKSPACE: return 127;
        case SDLK_KP_ENTER: return 13;
        case SDLK_LSHIFT: case SDLK_RSHIFT: return 63272;
        case SDLK_LCTRL: case SDLK_RCTRL: return 63273;
        case SDLK_LALT: case SDLK_RALT: return 63274;
        case SDLK_INSERT: return 63275;
        case SDLK_DELETE: return 63276;
        case SDLK_HOME: return 63277;
        case SDLK_END: return 63278;
        case SDLK_PAGEUP: return 63279;
        case SDLK_PAGEDOWN: return 63280;
        case SDLK_CAPSLOCK: return 63281;
        case SDLK_KP_0: return 63300;
        case SDLK_KP_PLUS: return 63310;
        case SDLK_KP_MINUS: return 63311;
        case SDLK_KP_MULTIPLY: return 63312;
        case SDLK_KP_DIVIDE: return 63313;
        case SDLK_KP_PERIOD: return 63314;
        default:
            if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return 63301 + (int32_t)(k - SDLK_KP_1);
            if (k >= SDLK_F1 && k <= SDLK_F12) return 63236 + (int32_t)(k - SDLK_F1);
            return k < 0x110000 ? (int32_t)k : 0;
    }
}

static int32_t pad_count(void) {
    int32_t n = 0;
    for (size_t i = 0; i < SDL_arraysize(R.pads); i++) if (R.pads[i]) n++;
    return n;
}

// Opens a gamepad that was plugged in, or closes one that was pulled out.
static void change_pad(SDL_JoystickID id, bool added) {
    size_t empty = SDL_arraysize(R.pads);
    for (size_t i = 0; i < SDL_arraysize(R.pads); i++) {
        if (!R.pads[i]) {
            if (empty == SDL_arraysize(R.pads)) empty = i;
        } else if (SDL_GetGamepadID(R.pads[i]) == id) {
            if (added) return;
            SDL_CloseGamepad(R.pads[i]);
            R.pads[i] = NULL;
        }
    }
    if (added && empty < SDL_arraysize(R.pads)) R.pads[empty] = SDL_OpenGamepad(id);
}

// Shakes every gamepad. `strength` goes from 0 to 1.
void render_rumble(float strength, float seconds) {
    if (!(strength >= 0.0f) || !(seconds >= 0.0f)) return;
    Uint16 power = (Uint16)(SDL_min(strength, 1.0f) * 65535.0f);
    for (size_t i = 0; i < SDL_arraysize(R.pads); i++) {
        if (R.pads[i]) SDL_RumbleGamepad(R.pads[i], power, power, (Uint32)(SDL_min(seconds, 5.0f) * 1000.0f));
    }
}

// Gamepad buttons are key numbers from here up, in SDL's order.
#define PAD_KEY 0x200000
#define MOUSE_KEY 0x300000

// Writes one event as 4 numbers and returns 1, or returns 0 when there are none left.
// 1 quit | 2 key down, key | 3 key up, key | 4 mouse at x, y | 5 left button down | 6 left button up
// 7 wheel, amount in 1/16 | 8 lost focus | 9 gamepad stick or trigger, which one, -32768 to 32767
// 10 gamepads changed, how many | 11 a held mouse moved, in 1/16 | 12 right button, 1 when down
// 0 anything else
int32_t render_event(int32_t *out, size_t len) {
    SDL_Event e;
    if (len != 4 || !R.window || !SDL_PollEvent(&e)) return 0;
    out[0] = out[1] = out[2] = out[3] = 0;
    switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: out[0] = 1; break;
        case SDL_EVENT_KEY_DOWN: out[0] = 2; out[1] = key_number(e.key.key); break;
        case SDL_EVENT_KEY_UP: out[0] = 3; out[1] = key_number(e.key.key); break;
        case SDL_EVENT_MOUSE_MOTION:
            // A held mouse has no place, only movement, sent in sixteenths.
            if (SDL_GetWindowRelativeMouseMode(R.window)) out[0] = 11, out[1] = (int32_t)(e.motion.xrel * 16.0f), out[2] = (int32_t)(e.motion.yrel * 16.0f);
            else out[0] = 4, out[1] = (int32_t)e.motion.x, out[2] = (int32_t)e.motion.y;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: if (e.button.button == SDL_BUTTON_LEFT) out[0] = 5; if (e.button.button == SDL_BUTTON_RIGHT) out[0] = 12, out[1] = 1;
            if (e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) out[0] = 2, out[1] = MOUSE_KEY + e.button.button;
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP: if (e.button.button == SDL_BUTTON_LEFT) out[0] = 6; if (e.button.button == SDL_BUTTON_RIGHT) out[0] = 12;
            if (e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) out[0] = 3, out[1] = MOUSE_KEY + e.button.button;
            break;
        case SDL_EVENT_MOUSE_WHEEL: out[0] = 7; out[1] = (int32_t)(e.wheel.y * 16.0f); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: out[0] = 8; break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: out[0] = 2; out[1] = PAD_KEY + e.gbutton.button; break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP: out[0] = 3; out[1] = PAD_KEY + e.gbutton.button; break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: out[0] = 9; out[1] = e.gaxis.axis; out[2] = e.gaxis.value; break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            change_pad(e.gdevice.which, e.type == SDL_EVENT_GAMEPAD_ADDED);
            out[0] = 10;
            out[1] = pad_count();
            break;
        default: break;
    }
    return 1;
}
