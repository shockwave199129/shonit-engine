// What render_host.c and render_model.c share. Not for games.
#pragma once
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stddef.h>

#define CORNER_FLOATS 11
#define COPY_FLOATS 20
#define BONE_FLOATS 12

typedef struct {
    // NULL means plain: white, flat or fully rough and unmetallic as the numbers say.
    SDL_GPUTexture *color, *bumps, *finish;
    float base[4];
    float metal, rough, bump, cutoff;
    // How brightly it shines by itself, or 0 when it only reflects.
    float glow;
    // How many metres of the world one copy of its pictures covers, or 0 when the mesh says where they go.
    float metres;
    bool real, two_sided, blended;
    // `finish` also says where there is skin (red) and hair (alpha).
    bool living;
    // The sun shines through it.
    bool leaf;
    // Hills and the like: rays pass it by, and it is not lit by them.
    bool scenery;
    // The colours are stored as shown on screen, not as amounts of light.
    bool as_shown;
    // The size of `color`, and its small copy for ray tracing, from 1, made when first needed.
    uint32_t w, h, levels, thumb;
    bool thumb_tried;
} Material;

// Puts bytes into a GPU buffer or, when `texture` is set, into the top level of a texture.
// `smaller` also makes the texture's smaller levels.
bool gpu_upload(const void *data, uint32_t size, SDL_GPUBuffer *buffer, SDL_GPUTexture *texture, uint32_t w, uint32_t h, bool smaller);
SDL_GPUDevice *gpu_device(void);
uint32_t render_mesh(const float *vertices, size_t floats, const uint32_t *indices, size_t count);
// The same with 8 more numbers a corner, or NULL: four bones and how much each pulls.
uint32_t mesh_with_bones(const float *vertices, size_t floats, const uint32_t *indices, size_t count, const float *bones);

// Ray tracing. Trees are numbered from 1; 0 means there was no memory for one.
uint32_t rays_add_mesh(const float *vertices, size_t corners, const uint32_t *indices, size_t count, const float *bones);
// `hard` lets the card's own ray tracing hardware do the searching.
bool rays_begin(bool hard);
// Whether there is such hardware and it has worked so far.
bool rays_can_be_hard(void);
// Stops using it until the game is started again, and says why.
void rays_give_up(const char *why);
bool rays_add_thing(uint32_t tree, const float *copy, const float *pose, Material *m);
bool rays_send(SDL_GPUCommandBuffer *cmd);
uint32_t rays_root(void);
SDL_GPUTexture *rays_thumbs(void);
void rays_bind(SDL_GPURenderPass *pass);
// Where a ray first meets a mesh, counted in lengths of `d`, or `best` when it does not before that.
float rays_hit(uint32_t tree, const float *o, const float *d, float best);
// The box around a mesh. False when there is none.
bool rays_box(uint32_t tree, float *lo, float *hi);
// `well`: the card was still answering.
void rays_close(bool well);

// Models. A part is one mesh with one material.
typedef struct { uint32_t mesh; Material *material; float place[16]; bool bends; } Part;
uint32_t model_parts(uint32_t model, const Part **parts);
uint32_t model_bones(uint32_t model);
// Works out where every bone is. A motion is seven numbers, as in render_host.c. From the joint `upper`
// on, if it is not -1, `upper_motion` counts, and everything there is bent forwards by `lean` radians.
void model_pose(uint32_t model, const float *motion, int upper, const float *upper_motion, float lean, float *out);
void models_close(void);

// Looks for a file beside the program, then in the current folder.
const char *pack_trouble(void);
bool file_is_packed(const char *name);
void *load_file(const char *path, size_t *size);
const char *game_folder(void);
bool is_locked_name(const uint8_t *name, size_t len);
uint8_t *lock_save(const uint8_t *data, size_t size, size_t *out_size);
uint8_t *unlock_save(uint8_t *all, size_t *size);
int32_t render_finished(void);
bool find_file(const uint8_t *path, size_t len, char *name, size_t name_cap, char *full, size_t full_cap);
bool picture_size(const void *file, size_t size, int *w, int *h);
// A picture file held in memory, as 4 bytes a pixel, no larger than `most` either way. SDL_free it.
uint8_t *decode_picture(const void *file, size_t size, int most, int *w, int *h);
