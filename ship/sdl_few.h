// The few parts of SDL 3 that exporting uses. A package cannot reach the headers of another one, and a second
// copy of all of them would be worse. To check these against SDL's own after an update:
//   cc -std=c2x -fsyntax-only -include SDL3/SDL.h -I ../render/vendor/include sdl_few.h
#ifndef SHIP_SDL_FEW_H
#define SHIP_SDL_FEW_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifndef SDL_h_
#if defined(_WIN32)
#define SDL_PLATFORM_WINDOWS 1
#define SDLCALL __cdecl
#else
#define SDLCALL
#endif
typedef int64_t Sint64;
typedef uint32_t Uint32, SDL_PropertiesID, SDL_GlobFlags;
typedef struct SDL_IOStream SDL_IOStream;
typedef struct SDL_Process SDL_Process;
typedef struct SDL_Palette SDL_Palette;
typedef enum { SDL_PATHTYPE_NONE, SDL_PATHTYPE_FILE, SDL_PATHTYPE_DIRECTORY, SDL_PATHTYPE_OTHER } SDL_PathType;
typedef struct { SDL_PathType type; uint64_t size; Sint64 create_time, modify_time, access_time; } SDL_PathInfo;
typedef uint32_t SDL_PixelFormat;
typedef struct { uint32_t flags; SDL_PixelFormat format; int w, h, pitch; void *pixels; int refcount; void *reserved; } SDL_Surface;
typedef int SDL_ScaleMode;
#define SDL_SCALEMODE_LINEAR 1
#define SDL_PIXELFORMAT_BGRA32 0x16362004u
#define SDL_PROCESS_STDIO_NULL 1
#define SDL_PROCESS_STDIO_APP 2
#define SDL_PROP_PROCESS_CREATE_ARGS_POINTER "SDL.process.create.args"
#define SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING "SDL.process.create.working_directory"
#define SDL_PROP_PROCESS_CREATE_STDIN_NUMBER "SDL.process.create.stdin_option"
#define SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER "SDL.process.create.stdout_option"
#define SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN "SDL.process.create.stderr_to_stdout"
#define SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN "SDL.process.create.background"
#define SDL_min(a, b) ((a) < (b) ? (a) : (b))
#define SDL_max(a, b) ((a) > (b) ? (a) : (b))
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_memcpy memcpy
#define SDL_memmove memmove
#define SDL_memset memset
#define SDL_memcmp memcmp
#define SDL_strlen strlen
#else
// What this header says has to be what SDL says.
_Static_assert(SDL_PIXELFORMAT_BGRA32 == 0x16362004u && SDL_SCALEMODE_LINEAR == 1 && SDL_PROCESS_STDIO_NULL == 1 && SDL_PROCESS_STDIO_APP == 2, "numbers");
_Static_assert(SDL_PATHTYPE_FILE == 1 && offsetof(SDL_PathInfo, size) == 8 && offsetof(SDL_PathInfo, modify_time) == 24 && sizeof(SDL_PathInfo) == 40, "SDL_PathInfo");
_Static_assert(offsetof(SDL_Surface, w) == 8 && offsetof(SDL_Surface, h) == 12 && offsetof(SDL_Surface, pitch) == 16 && offsetof(SDL_Surface, pixels) == 24, "SDL_Surface");
#endif

const char *SDLCALL SDL_GetBasePath(void);
char *SDLCALL SDL_GetCurrentDirectory(void);
const char *SDLCALL SDL_GetError(void);
bool SDLCALL SDL_SetError(const char *format, ...);
int SDLCALL SDL_snprintf(char *out, size_t cap, const char *format, ...);
int SDLCALL SDL_sscanf(const char *text, const char *format, ...);
size_t SDLCALL SDL_strlcpy(char *out, const char *text, size_t cap);
char *SDLCALL SDL_strchr(const char *text, int c);
int SDLCALL SDL_isalnum(int c);
int SDLCALL SDL_isxdigit(int c);
void SDLCALL SDL_Delay(Uint32 ms);
void SDLCALL SDL_free(void *all);
bool SDLCALL SDL_OpenURL(const char *url);

bool SDLCALL SDL_GetPathInfo(const char *path, SDL_PathInfo *info);
bool SDLCALL SDL_CreateDirectory(const char *path);
bool SDLCALL SDL_CopyFile(const char *from, const char *to);
char **SDLCALL SDL_GlobDirectory(const char *path, const char *pattern, SDL_GlobFlags flags, int *count);
void *SDLCALL SDL_LoadFile(const char *path, size_t *size);
bool SDLCALL SDL_SaveFile(const char *path, const void *data, size_t size);
SDL_IOStream *SDLCALL SDL_IOFromFile(const char *path, const char *mode);
size_t SDLCALL SDL_ReadIO(SDL_IOStream *f, void *out, size_t size);
size_t SDLCALL SDL_WriteIO(SDL_IOStream *f, const void *data, size_t size);
bool SDLCALL SDL_CloseIO(SDL_IOStream *f);

SDL_PropertiesID SDLCALL SDL_CreateProperties(void);
void SDLCALL SDL_DestroyProperties(SDL_PropertiesID p);
bool SDLCALL SDL_SetPointerProperty(SDL_PropertiesID p, const char *name, void *value);
bool SDLCALL SDL_SetStringProperty(SDL_PropertiesID p, const char *name, const char *value);
bool SDLCALL SDL_SetNumberProperty(SDL_PropertiesID p, const char *name, Sint64 value);
bool SDLCALL SDL_SetBooleanProperty(SDL_PropertiesID p, const char *name, bool value);
SDL_Process *SDLCALL SDL_CreateProcessWithProperties(SDL_PropertiesID p);
SDL_IOStream *SDLCALL SDL_GetProcessOutput(SDL_Process *process);
bool SDLCALL SDL_WaitProcess(SDL_Process *process, bool block, int *code);
bool SDLCALL SDL_KillProcess(SDL_Process *process, bool force);
void SDLCALL SDL_DestroyProcess(SDL_Process *process);

SDL_Surface *SDLCALL SDL_LoadPNG(const char *path);
SDL_Surface *SDLCALL SDL_ConvertSurface(SDL_Surface *s, SDL_PixelFormat format);
SDL_Surface *SDLCALL SDL_DuplicateSurface(SDL_Surface *s);
SDL_Surface *SDLCALL SDL_ScaleSurface(SDL_Surface *s, int w, int h, SDL_ScaleMode mode);
void SDLCALL SDL_DestroySurface(SDL_Surface *s);

#endif
