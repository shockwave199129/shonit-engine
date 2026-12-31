# Our changes to SDL

`SDL3.dll` in the engine's main folder is SDL 3.4.22 with ray tracing added to its GPU API. **It is not the
official SDL.** SDL's licence, in `../SDL3-LICENSE.txt`, allows this and asks that changed versions say so.

The eight new functions are in `../include/SDL3/SDL_gpu_rays.h`. They work through Direct3D 12 (DXR 1.1 with
shader model 6.5) and Vulkan (`VK_KHR_ray_query`). Everything else in SDL is as it was.

## Build it

1. Get SDL `release-3.4.22` from https://github.com/libsdl-org/SDL and run `patch -p1 < sdl-3.4.22-rays.patch` in it.
2. For Windows, from Linux with MinGW:
   `cmake -B build -DCMAKE_TOOLCHAIN_FILE=build-scripts/cmake-toolchain-mingw64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build`.
   For Linux, run `sh linux.sh` instead of all this. It checks that sound, gamepads and Wayland are in.
3. Put `SDL3.dll` in the engine's main folder. `../lib/SDL3.lib` stays the same, because the engine looks the new functions up
   while it runs.

`test.c` and `test.hlsl` shoot one ray for each pixel and check every answer. `test.c` expects the compiled shaders in `sh.h`, as byte arrays
named `vs_main_dxil`, `vs_main_spv`, `fs_main_dxil` and `fs_main_spv`.

## Where it has run

| Card | Through | Result |
|---|---|---|
| NVIDIA GeForce RTX 5060, Windows 10 | Direct3D 12 | works |
| Mesa's software renderer (llvmpipe) | Vulkan | works |
| The same, with vkd3d-proton under Wine | Direct3D 12 | works |

No AMD or Intel card has been tried yet. Please add yours.
