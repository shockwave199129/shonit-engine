// Shonit Engine: ray tracing by the graphics card, added to SDL's GPU API. Not part of official SDL.
// A ray mesh holds triangles, a ray scene holds placed copies of meshes, and a fragment shader asks
// about it with HLSL's RayQuery. Look the functions up with SDL_LoadFunction, so that a game also runs
// with an SDL that lacks them.
#ifndef SDL_gpu_rays_h_
#define SDL_gpu_rays_h_
#include <SDL3/SDL_gpu.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct SDL_GPURayMesh SDL_GPURayMesh;
typedef struct SDL_GPURayScene SDL_GPURayScene;

typedef struct SDL_GPURayThing
{
    float rows[12];       // three rows of four that take the mesh into the world
    Uint32 number;        // what the shader sees as InstanceID, up to 24 bits
    SDL_GPURayMesh *mesh; // must have been built before the scene is
} SDL_GPURayThing;

// The last storage buffer of a fragment shader with this number property set to 1 is a ray scene.
#define SDL_PROP_GPU_SHADER_CREATE_RAY_SCENE_NUMBER "SDL.gpu.shader.create.ray_scene"

extern SDL_DECLSPEC bool SDLCALL SDL_GPUSupportsRayScenes(SDL_GPUDevice *device);
// A mesh that does not change can be built only once, and is quicker for rays.
extern SDL_DECLSPEC SDL_GPURayMesh * SDLCALL SDL_CreateGPURayMesh(SDL_GPUDevice *device, Uint32 triangles, bool changes);
// Nine floats for each triangle. Like the next one, not to be called inside a pass.
extern SDL_DECLSPEC bool SDLCALL SDL_BuildGPURayMesh(SDL_GPUCommandBuffer *command_buffer, SDL_GPURayMesh *mesh, const float *corners);
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPURayMesh(SDL_GPUDevice *device, SDL_GPURayMesh *mesh);
extern SDL_DECLSPEC SDL_GPURayScene * SDLCALL SDL_CreateGPURayScene(SDL_GPUDevice *device, Uint32 most_things);
extern SDL_DECLSPEC bool SDLCALL SDL_BuildGPURayScene(SDL_GPUCommandBuffer *command_buffer, SDL_GPURayScene *scene, const SDL_GPURayThing *things, Uint32 count);
// For SDL_BindGPUFragmentStorageBuffers. Bind it after building; it stays the scene's own.
extern SDL_DECLSPEC SDL_GPUBuffer * SDLCALL SDL_GetGPURaySceneBuffer(SDL_GPURayScene *scene);
extern SDL_DECLSPEC void SDLCALL SDL_ReleaseGPURayScene(SDL_GPUDevice *device, SDL_GPURayScene *scene);

#ifdef __cplusplus
}
#endif
#endif
