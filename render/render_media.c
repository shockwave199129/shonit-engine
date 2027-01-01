// Picture files, sound files and the sound mixer for the `render` package.
//
// Every sound is turned into 48,000 stereo samples a second when it is loaded. SDL asks for sound on
// a thread of its own, so everything that thread reads is only changed under its lock.

#include "old_glibc.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include "render_int.h"

#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "vendor/stb/stb_image.h"
#include "vendor/stb/stb_vorbis.c"
// The decoder leaves short names behind.
#undef L
#undef C
#undef R
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define RATE 48000
#define MAX_SOUNDS 512
#define MAX_VOICES 64
// How much louder or quieter a layer gets with each sample: all the way in about two seconds.
#define GLIDE (1.0f / (2 * RATE))

uint32_t render_texture(const uint8_t *pixels, size_t size, int32_t w, int32_t h, int32_t pixelated);

typedef struct { float *samples; uint32_t frames; } Sound;
typedef struct { uint32_t sound; double at, step; float left, right; bool loop, music; int layer; float want_left, want_right; } Voice;

static struct {
    SDL_AudioStream *stream;
    Sound sounds[MAX_SOUNDS];
    uint32_t sound_count;
    Voice voices[MAX_VOICES];
    float volume;
} A = { .volume = 1.0f };

static void lock(void) { if (A.stream) SDL_LockAudioStream(A.stream); }
static void unlock(void) { if (A.stream) SDL_UnlockAudioStream(A.stream); }

// Finds a file beside the program or, failing that, from the current folder. `name` gets the path as
// asked for and `full` the one that works.
bool find_file(const uint8_t *path, size_t len, char *name, size_t name_cap, char *full, size_t full_cap) {
    size_t n = SDL_min(len, name_cap - 1);
    if (n > 0) SDL_memcpy(name, path, n);
    name[n] = 0;
    if (file_is_packed(name)) {
        SDL_strlcpy(full, name, full_cap);
        return true;
    }
    const char *base = SDL_GetBasePath();
    if (base && SDL_snprintf(full, full_cap, "%s%s", base, name) < (int)full_cap && SDL_GetPathInfo(full, NULL)) return true;
    SDL_strlcpy(full, name, full_cap);
    if (SDL_GetPathInfo(full, NULL)) return true;
    if (pack_trouble()) return SDL_SetError("%s", pack_trouble());
    SDL_SetError("could not find the file \"%s\" beside the program or in the current folder", name);
    return false;
}

static void *read_file(const uint8_t *path, size_t len, size_t *size, char *name, size_t name_cap) {
    char full[1024];
    return find_file(path, len, name, name_cap, full, sizeof full) ? load_file(full, size) : NULL;
}

// Replaces a file that the game has read, such as a level. The first time in each run, how it was is kept
// beside it as ".bak". The new one is complete before the old one goes.
int32_t render_write_file(const uint8_t *path, size_t len, const uint8_t *data, size_t size) {
    static char kept[32][256];
    static int kept_count;
    char name[512], full[1024], other[1040];
    if (!find_file(path, len, name, sizeof name, full, sizeof full)) return 0;
    if (file_is_packed(name)) return SDL_SetError("a finished game cannot change its own files"), 0;
    bool known = false;
    for (int i = 0; i < kept_count; i++) known = known || SDL_strcmp(kept[i], name) == 0;
    if (!known) {
        SDL_snprintf(other, sizeof other, "%s.bak", full);
        if (!SDL_CopyFile(full, other)) return 0;
        if (kept_count < (int)SDL_arraysize(kept)) SDL_strlcpy(kept[kept_count++], name, sizeof kept[0]);
    }
    SDL_snprintf(other, sizeof other, "%s.new", full);
    return SDL_SaveFile(other, data, size) && SDL_RenamePath(other, full) ? 1 : 0;
}

// When a file was last saved, or 0 when it is not there.
int64_t render_file_time(const uint8_t *path, size_t len) {
    char name[512], full[1024];
    SDL_PathInfo info;
    if (!find_file(path, len, name, sizeof name, full, sizeof full) || file_is_packed(name) || !SDL_GetPathInfo(full, &info)) return 0;
    return info.modify_time;
}

// ---- What a game keeps on the player's computer ----

// The game's own folder, or NULL before render_app.
static char *own_folder;

// Names the game, which decides where its settings and saved games are kept.
int32_t render_app(const uint8_t *title, size_t len) {
    char name[64];
    size_t n = 0;
    // Only what every system allows in the name of a folder.
    for (size_t i = 0; i < len && n + 1 < sizeof name; i++) {
        uint8_t c = title[i];
        if (SDL_isalnum(c) || c == '-' || c == '_' || (c == ' ' && n > 0)) name[n++] = (char)c;
    }
    while (n > 0 && name[n - 1] == ' ') n--;
    name[n] = 0;
    SDL_free(own_folder);
    // A finished game keeps its files apart from those of the game while it is being made.
    own_folder = SDL_GetPrefPath(render_finished() ? "Shonit Games" : "Blood Games", n > 0 ? name : "Game");
    return own_folder != NULL;
}

const char *game_folder(void) { return own_folder; }

static bool own_file(const uint8_t *name, size_t len, const char *end, char *out, size_t cap) {
    if (!own_folder) return SDL_SetError("no game is running, so there is nowhere to keep files");
    bool plain = len > 0 && len < 100 && name[0] != '.';
    for (size_t i = 0; i < len; i++) plain = plain && (SDL_isalnum(name[i]) || name[i] == '-' || name[i] == '_' || name[i] == '.');
    if (!plain) return SDL_SetError("\"%.*s\" cannot be the name of a saved file", (int)SDL_min(len, 60), (const char *)name);
    return SDL_snprintf(out, cap, "%s%.*s%s", own_folder, (int)len, (const char *)name, end) < (int)cap || SDL_SetError("the path is too long");
}

// Keeps a file in the game's own folder. The old one stays until the new one is complete, and after that
// as a spare, so a power cut never costs both.
int32_t render_store(const uint8_t *name, size_t len, const uint8_t *data, size_t size) {
    char path[1024], half[1024], spare[1024];
    if (!own_file(name, len, "", path, sizeof path) || !own_file(name, len, ".new", half, sizeof half) || !own_file(name, len, ".old", spare, sizeof spare)) return 0;
    uint8_t *locked = NULL;
    if (is_locked_name(name, len)) {
        locked = lock_save(data, size, &size);
        if (!locked) return 0;
        data = locked;
    }
    SDL_IOStream *file = SDL_IOFromFile(half, "wb");
    bool ok = file && SDL_WriteIO(file, data, size) == size && SDL_FlushIO(file);
    ok = file && SDL_CloseIO(file) && ok;
    SDL_free(locked);
    if (!ok) return 0;
    if (SDL_GetPathInfo(path, NULL)) SDL_RenamePath(path, spare);
    return SDL_RenamePath(half, path) ? 1 : 0;
}

// Reads such a file like render_read_file does. With `spare`, or when the file is gone, it is the one
// before. Returns -1 when there is none.
int64_t render_fetch(const uint8_t *name, size_t len, int32_t spare, uint8_t *out, size_t cap) {
    char path[1024];
    if (!own_file(name, len, spare ? ".old" : "", path, sizeof path)) return -1;
    if (!spare && !SDL_GetPathInfo(path, NULL)) return render_fetch(name, len, 1, out, cap);
    size_t size = 0;
    uint8_t *all = SDL_LoadFile(path, &size), *begin = all;
    if (all && is_locked_name(name, len)) begin = unlock_save(all, &size);
    if (!begin) {
        SDL_free(all);
        return -1;
    }
    if (size <= cap && size > 0) SDL_memcpy(out, begin, size);
    SDL_free(all);
    return (int64_t)size;
}

// The date and time, such as "30 Dec, 19:47". Returns its length.
int32_t render_now(uint8_t *out, size_t cap) {
    static const char *const MONTHS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    SDL_Time now;
    SDL_DateTime t;
    char text[40] = "";
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &t, true)) SDL_snprintf(text, sizeof text, "%d %s, %02d:%02d", t.day, MONTHS[SDL_clamp(t.month, 1, 12) - 1], t.hour, t.minute);
    size_t n = SDL_min(SDL_strlen(text), cap);
    SDL_memcpy(out, text, n);
    return (int32_t)n;
}

// Copies a file into `out` and returns its size. When it does not fit, only the size is returned, so
// call once with no room and again with enough. Returns -1 when it cannot be read.
int64_t render_read_file(const uint8_t *path, size_t len, uint8_t *out, size_t cap) {
    char name[512];
    size_t size = 0;
    void *file = read_file(path, len, &size, name, sizeof name);
    if (!file) return -1;
    if (size > 0 && size <= cap) SDL_memcpy(out, file, size);
    SDL_free(file);
    return (int64_t)size;
}

// The size of a PNG or JPG that `decode_picture` can read, without unpacking it.
bool picture_size(const void *file, size_t size, int *w, int *h) {
    int parts = 0;
    return size <= INT32_MAX && stbi_info_from_memory(file, (int)size, w, h, &parts) && *w <= 16384 && *h <= 16384;
}

uint8_t *decode_picture(const void *file, size_t size, int most, int *w, int *h) {
    int parts = 0;
    if (!picture_size(file, size, w, h)) {
        SDL_SetError("it is not a PNG or JPG picture of up to 16384 pixels");
        return NULL;
    }
    stbi_uc *all = stbi_load_from_memory(file, (int)size, w, h, &parts, 4);
    uint8_t *out = all ? SDL_malloc((size_t)*w * (size_t)*h * 4) : NULL;
    if (out) SDL_memcpy(out, all, (size_t)*w * (size_t)*h * 4);
    else SDL_SetError("the picture is damaged");
    stbi_image_free(all);
    // Averages four pixels into one until it fits. The result is written over what was already read.
    while (out && (*w > most || *h > most)) {
        int nw = SDL_max(*w / 2, 1), nh = SDL_max(*h / 2, 1);
        for (int y = 0; y < nh; y++) {
            const uint8_t *a = out + (size_t)y * 2 * (size_t)*w * 4, *b = *h > 1 ? a + (size_t)*w * 4 : a;
            uint8_t *to = out + (size_t)y * (size_t)nw * 4;
            for (int x = 0; x < nw; x++) {
                int l = x * 8, r = *w > 1 ? l + 4 : l;
                for (int k = 0; k < 4; k++) to[x * 4 + k] = (uint8_t)((a[l + k] + a[r + k] + b[l + k] + b[r + k] + 2) / 4);
            }
        }
        *w = nw;
        *h = nh;
    }
    return out;
}

// Loads a PNG, JPG, BMP or TGA file. Returns a texture number from 1, or 0.
uint32_t render_texture_file(const uint8_t *path, size_t len, int32_t pixelated) {
    char name[512];
    size_t size = 0;
    void *file = read_file(path, len, &size, name, sizeof name);
    if (!file) return 0;
    uint32_t made = 0;
    int w = 0, h = 0, parts = 0;
    if (size > INT32_MAX || !stbi_info_from_memory(file, (int)size, &w, &h, &parts)) {
        SDL_SetError("\"%s\" is not a PNG, JPG, BMP or TGA picture", name);
    } else if (w > 16384 || h > 16384) {
        SDL_SetError("\"%s\" is larger than 16384 pixels", name);
    } else {
        stbi_uc *pixels = stbi_load_from_memory(file, (int)size, &w, &h, &parts, 4);
        if (pixels) made = render_texture(pixels, (size_t)w * (size_t)h * 4, w, h, pixelated);
        else SDL_SetError("\"%s\" is damaged: %s", name, stbi_failure_reason());
        stbi_image_free(pixels);
    }
    SDL_free(file);
    return made;
}

// Takes sound in any format SDL knows and keeps it as stereo at RATE.
static uint32_t keep_sound(const SDL_AudioSpec *spec, const void *data, size_t size) {
    if (A.sound_count == MAX_SOUNDS || size == 0 || size > INT32_MAX) {
        SDL_SetError(size == 0 ? "the sound is empty" : "too many sounds, or one that is too long");
        return 0;
    }
    Uint8 *out = NULL;
    int out_size = 0;
    const SDL_AudioSpec want = { SDL_AUDIO_F32, 2, RATE };
    if (!SDL_ConvertAudioSamples(spec, data, (int)size, &want, &out, &out_size)) return 0;
    uint32_t frames = (uint32_t)out_size / 8;
    if (frames == 0) {
        SDL_free(out);
        SDL_SetError("the sound is empty");
        return 0;
    }
    lock();
    A.sounds[A.sound_count++] = (Sound){ (float *)(void *)out, frames };
    uint32_t made = A.sound_count;
    unlock();
    return made;
}

// Mono samples at RATE, from -1 to 1. Returns a sound number from 1, or 0.
uint32_t render_sound(const float *samples, size_t count) {
    return keep_sound(&(SDL_AudioSpec){ SDL_AUDIO_F32, 1, RATE }, samples, count * sizeof(float));
}

// Loads a WAV or OGG file. Returns a sound number from 1, or 0.
uint32_t render_sound_file(const uint8_t *path, size_t len) {
    char name[512];
    size_t size = 0;
    uint8_t *file = read_file(path, len, &size, name, sizeof name);
    if (!file) return 0;
    uint32_t made = 0;
    if (size >= 4 && SDL_memcmp(file, "OggS", 4) == 0 && size <= INT32_MAX) {
        int channels = 0, rate = 0;
        short *samples = NULL;
        int frames = stb_vorbis_decode_memory(file, (int)size, &channels, &rate, &samples);
        if (frames > 0) made = keep_sound(&(SDL_AudioSpec){ SDL_AUDIO_S16, channels, rate }, samples, (size_t)frames * (size_t)channels * 2);
        else SDL_SetError("it is not an OGG Vorbis sound");
        free(samples);
    } else {
        SDL_AudioSpec spec;
        Uint8 *samples = NULL;
        Uint32 bytes = 0;
        if (SDL_LoadWAV_IO(SDL_IOFromConstMem(file, size), true, &spec, &samples, &bytes)) made = keep_sound(&spec, samples, bytes);
        else SDL_SetError("it is not a WAV or OGG sound");
        SDL_free(samples);
    }
    SDL_free(file);
    if (!made) {
        char why[256];
        SDL_strlcpy(why, SDL_GetError(), sizeof why);
        SDL_SetError("could not load \"%s\": %s", name, why);
    }
    return made;
}

// Adds every playing sound into `out`, which holds stereo pairs. Call it under the lock.
static void mix(float *out, uint32_t frames) {
    SDL_memset(out, 0, (size_t)frames * 8);
    for (int v = 0; v < MAX_VOICES; v++) {
        Voice *p = &A.voices[v];
        if (p->sound == 0) continue;
        const Sound *s = &A.sounds[p->sound - 1];
        float left = p->left * A.volume, right = p->right * A.volume;
        for (uint32_t i = 0; i < frames; i++) {
            if (p->layer) {
                // Layers glide to how loud they should be.
                p->left += SDL_clamp(p->want_left - p->left, -GLIDE, GLIDE);
                p->right += SDL_clamp(p->want_right - p->right, -GLIDE, GLIDE);
                left = p->left * A.volume;
                right = p->right * A.volume;
                if (p->want_left == 0 && p->want_right == 0 && p->left == 0 && p->right == 0) {
                    p->sound = 0;
                    break;
                }
            }
            if (p->at >= s->frames) {
                if (!p->loop) {
                    p->sound = 0;
                    break;
                }
                p->at = fmod(p->at, s->frames);
            }
            uint32_t a = (uint32_t)p->at;
            uint32_t b = a + 1 < s->frames ? a + 1 : (p->loop ? 0 : a);
            float t = (float)(p->at - a);
            out[i * 2] += (s->samples[a * 2] * (1 - t) + s->samples[b * 2] * t) * left;
            out[i * 2 + 1] += (s->samples[a * 2 + 1] * (1 - t) + s->samples[b * 2 + 1] * t) * right;
            p->at += p->step;
        }
    }
    // Many loud sounds together bend smoothly towards the limit instead of crackling.
    for (uint32_t i = 0; i < frames * 2; i++) {
        float x = out[i], loud = fabsf(x);
        if (loud > 0.8f) out[i] = copysignf(0.8f + 0.2f * tanhf((loud - 0.8f) / 0.2f), x);
    }
}

static void SDLCALL feed(void *user, SDL_AudioStream *stream, int more, int total) {
    (void)user;
    (void)total;
    float block[1024];
    while (more > 0) {
        // SDL already holds the lock here.
        uint32_t frames = SDL_min((uint32_t)more / 8 + 1, SDL_arraysize(block) / 2);
        mix(block, frames);
        SDL_PutAudioStreamData(stream, block, (int)frames * 8);
        more -= (int)frames * 8;
    }
}

// Starts the speakers. Returns 0 when there are none, and then the game runs silently.
int32_t render_audio_open(void) {
    if (A.stream) return 1;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, RATE };
    A.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, NULL);
    return A.stream && SDL_ResumeAudioStreamDevice(A.stream) ? 1 : 0;
}

void render_audio_close(void) {
    if (A.stream) SDL_DestroyAudioStream(A.stream);
    for (uint32_t i = 0; i < A.sound_count; i++) SDL_free(A.sounds[i].samples);
    SDL_zero(A);
    A.volume = 1.0f;
}

// `pan` goes from -1 (left) to 1 (right). `kind`: 0 once, 1 as the looping music, replacing any other.
// Returns 0 when the sound is not loaded or too many are already playing.
int32_t render_play(uint32_t sound, float volume, float pitch, float pan, int32_t kind) {
    if (sound == 0 || sound > A.sound_count || !isfinite(volume) || !isfinite(pitch) || !isfinite(pan)) return 0;
    volume = SDL_clamp(volume, 0.0f, 4.0f);
    pan = SDL_clamp(pan, -1.0f, 1.0f);
    Voice v = {
        .sound = sound, .step = SDL_clamp(pitch, 0.05f, 20.0f),
        .left = volume * SDL_min(1.0f, 1.0f - pan), .right = volume * SDL_min(1.0f, 1.0f + pan),
        .loop = kind == 1, .music = kind == 1,
    };
    int32_t started = 0;
    lock();
    if (v.music) {
        for (int i = 0; i < MAX_VOICES; i++) {
            Voice *p = &A.voices[i];
            if (p->sound == 0 || !p->music) continue;
            // The same music carries on from where it is.
            if (p->sound == sound) v.at = p->at;
            p->sound = 0;
        }
    }
    for (int i = 0; i < MAX_VOICES && !started; i++) {
        if (A.voices[i].sound != 0) continue;
        A.voices[i] = v;
        started = 1;
    }
    unlock();
    return started;
}

// One of the sounds that go on all the time, such as rain, a humming room or music. Each has a layer, from 1. Another sound
// on the same layer fades in while the old one fades out, and sound 0 or volume 0 lets it fade away.
int32_t render_layer(int32_t layer, uint32_t sound, float volume, float pan) {
    if (layer < 1 || sound > A.sound_count || !isfinite(volume) || !isfinite(pan)) return 0;
    volume = SDL_clamp(volume, 0.0f, 4.0f);
    pan = SDL_clamp(pan, -1.0f, 1.0f);
    float left = volume * SDL_min(1.0f, 1.0f - pan), right = volume * SDL_min(1.0f, 1.0f + pan);
    bool goes_on = false;
    lock();
    for (int i = 0; i < MAX_VOICES; i++) {
        Voice *p = &A.voices[i];
        if (p->sound == 0 || p->layer != layer) continue;
        bool same = p->sound == sound && !goes_on;
        p->want_left = same ? left : 0;
        p->want_right = same ? right : 0;
        goes_on = goes_on || same;
    }
    for (int i = 0; i < MAX_VOICES && !goes_on && sound && volume > 0; i++) {
        if (A.voices[i].sound != 0) continue;
        A.voices[i] = (Voice){ .sound = sound, .step = 1, .loop = true, .layer = layer, .want_left = left, .want_right = right };
        goes_on = true;
    }
    unlock();
    return goes_on || sound == 0 || volume == 0;
}

void render_stop_music(void) {
    lock();
    for (int i = 0; i < MAX_VOICES; i++) if (A.voices[i].music) A.voices[i].sound = 0;
    unlock();
}

void render_volume(float volume) {
    lock();
    A.volume = isfinite(volume) ? SDL_clamp(volume, 0.0f, 1.0f) : 1.0f;
    unlock();
}

// Mixes the next stereo pairs into `out` without speakers, for tests.
int32_t render_mix(float *out, size_t len) {
    if (A.stream || len % 2 != 0 || len > UINT32_MAX) return 0;
    mix(out, (uint32_t)(len / 2));
    return 1;
}
