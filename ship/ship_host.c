// The parts of exporting a game that need the system: files, the compiler, the lock and the program's icon.

#include "old_glibc.h"
#include <stdlib.h>
#include "sdl_few.h"
#include "seal.h"

#ifdef SDL_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <elf.h>
#endif
#ifdef __APPLE__
#include <crt_externs.h>
#endif

#define MAX_PATH_SIZE 1200

// The engine's folder: where the program is, or else where it was started.
static const char *root(void) {
    static char found[1024];
    static bool looked;
    if (looked) return found;
    looked = true;
    const char *base = SDL_GetBasePath();
    char mark[1100];
    SDL_snprintf(mark, sizeof mark, "%sworkspace.blood", base ? base : "");
    if (base && SDL_GetPathInfo(mark, NULL)) SDL_strlcpy(found, base, sizeof found);
    return found;
}

static const char *text(const uint8_t *s, size_t n, char *out, size_t cap) {
    n = SDL_min(n, cap - 1);
    if (n > 0) SDL_memcpy(out, s, n);
    out[n] = 0;
    return out;
}

static const char *place(const uint8_t *s, size_t n, char *out, size_t cap) {
    char name[1024];
    SDL_snprintf(out, cap, "%s%s", root(), text(s, n, name, sizeof name));
    return out;
}

static int32_t give(const char *s, uint8_t *out, size_t cap) {
    size_t n = SDL_min(SDL_strlen(s), cap);
    if (n > 0) SDL_memcpy(out, s, n);
    return (int32_t)n;
}

int32_t ship_error(uint8_t *out, size_t cap) { return give(SDL_GetError(), out, cap); }

int32_t ship_exists(const uint8_t *path, size_t n) {
    char full[MAX_PATH_SIZE];
    return SDL_GetPathInfo(place(path, n, full, sizeof full), NULL) ? 1 : 0;
}

int32_t ship_folder(const uint8_t *path, size_t n) {
    char full[MAX_PATH_SIZE];
    return SDL_CreateDirectory(place(path, n, full, sizeof full)) ? 1 : 0;
}

int32_t ship_copy(const uint8_t *from, size_t from_size, const uint8_t *to, size_t to_size) {
    char a[MAX_PATH_SIZE], b[MAX_PATH_SIZE];
    return SDL_CopyFile(place(from, from_size, a, sizeof a), place(to, to_size, b, sizeof b)) ? 1 : 0;
}

int32_t ship_write(const uint8_t *path, size_t n, const uint8_t *data, size_t size) {
    char full[MAX_PATH_SIZE];
    return SDL_SaveFile(place(path, n, full, sizeof full), data, size) ? 1 : 0;
}

// Every file under a folder, one in a line, with "/" between folders.
int32_t ship_list(const uint8_t *path, size_t n, uint8_t *out, size_t cap) {
    char full[MAX_PATH_SIZE], one[MAX_PATH_SIZE];
    int count = 0;
    size_t used = 0;
    char **all = SDL_GlobDirectory(place(path, n, full, sizeof full), NULL, 0, &count);
    if (!all) return -1;
    for (int i = 0; i < count; i++) {
        SDL_PathInfo info;
        SDL_snprintf(one, sizeof one, "%s/%s", full, all[i]);
        if (!SDL_GetPathInfo(one, &info) || info.type != SDL_PATHTYPE_FILE) continue;
        for (char *c = all[i]; *c; c++) if (*c == '\\') *c = '/';
        size_t m = SDL_strlen(all[i]);
        if (used + m + 1 <= cap) {
            SDL_memcpy(out + used, all[i], m);
            out[used + m] = '\n';
        }
        used += m + 1;
    }
    SDL_free(all);
    return (int32_t)used;
}

// ---- Running the compiler ----

static struct { SDL_Process *process; char said[4000]; size_t size; } J;

int32_t ship_start(const uint8_t *args, size_t n) {
    static char all[4000];
    const char *list[32] = { text(args, n, all, sizeof all) };
    int count = 1;
    for (char *c = all; *c; c++) if (*c == '\n') {
        *c = 0;
        if (count < 31) list[count++] = c + 1;
    }
    if (J.process) return SDL_SetError("something is being built already"), 0;
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, list);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    if (root()[0]) SDL_SetStringProperty(p, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, root());
#ifndef SDL_PLATFORM_WINDOWS
    // Tells Blood to leave out a new way of linking, so that systems from 2022 can start the program as well.
    setenv("BLOOD_NO_RELR", "1", 1);
#endif
    J.process = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    J.size = 0;
    return J.process ? 1 : 0;
}

static void listen(void) {
    SDL_IOStream *out = SDL_GetProcessOutput(J.process);
    char some[1000];
    for (size_t n; out && (n = SDL_ReadIO(out, some, sizeof some)) > 0;) {
        // Only the end is worth keeping.
        size_t keep = SDL_min(J.size, sizeof J.said - n);
        SDL_memmove(J.said, J.said + J.size - keep, keep);
        SDL_memcpy(J.said + keep, some, n);
        J.size = keep + n;
    }
}

// Starts a program that goes on by itself, also after this one has ended.
int32_t ship_launch(const uint8_t *path, size_t n) {
    char full[MAX_PATH_SIZE];
    const char *list[2] = { place(path, n, full, sizeof full) };
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, list);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    if (root()[0]) SDL_SetStringProperty(p, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, root());
    SDL_Process *process = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    if (process) SDL_DestroyProcess(process);
    return process ? 1 : 0;
}

// -1 while it runs, then how it ended.
int32_t ship_poll(void) {
    int code = 0;
    if (!J.process) return 1;
    listen();
    if (!SDL_WaitProcess(J.process, false, &code)) return -1;
    listen();
    SDL_DestroyProcess(J.process);
    J.process = NULL;
    return code < 0 ? 1 : code;
}

int32_t ship_said(uint8_t *out, size_t cap) {
    size_t n = SDL_min(J.size, cap);
    SDL_memcpy(out, J.said + J.size - n, n);
    return (int32_t)n;
}

void ship_stop(void) {
    if (J.process) SDL_KillProcess(J.process, true), SDL_DestroyProcess(J.process);
    J.process = NULL;
}

// Shows a folder in the system's file window.
int32_t ship_show(const uint8_t *path, size_t n) {
    char full[MAX_PATH_SIZE], url[MAX_PATH_SIZE * 3];
    place(path, n, full, sizeof full);
    if (!root()[0]) {
        char *here = SDL_GetCurrentDirectory();
        char name[1024];
        SDL_snprintf(full, sizeof full, "%s%s", here ? here : "", text(path, n, name, sizeof name));
        SDL_free(here);
    }
    size_t m = (size_t)SDL_snprintf(url, sizeof url, full[0] == '/' ? "file://" : "file:///");
    for (const char *c = full; *c && m + 4 < sizeof url; c++) {
        if (SDL_isalnum(*c) || SDL_strchr("/:._-", *c)) url[m++] = *c;
        else if (*c == '\\') url[m++] = '/';
        else m += (size_t)SDL_snprintf(url + m, 4, "%%%02X", (unsigned char)*c);
    }
    url[m] = 0;
    return SDL_OpenURL(url) ? 1 : 0;
}

// What was written behind the program's name when it was started, one in a line.
int32_t ship_args(uint8_t *out, size_t cap) {
#ifdef SDL_PLATFORM_WINDOWS
    const char *c = GetCommandLineA();
    char all[1000];
    size_t n = 0;
    bool quoted = false, first = true;
    for (; *c && n + 1 < sizeof all; c++) {
        if (*c == '"') quoted = !quoted;
        else if (*c == ' ' && !quoted) {
            if (!first && n > 0 && all[n - 1] != '\n') all[n++] = '\n';
            first = false;
        } else if (!first) all[n++] = *c;
    }
    all[n] = 0;
    return give(all, out, cap);
#elif defined(__APPLE__)
    char all[1000] = "";
    size_t n = 0;
    for (int i = 1; i < *_NSGetArgc() && n + 1 < sizeof all; i++) {
        if (i > 1) all[n++] = '\n';
        SDL_strlcpy(all + n, (*_NSGetArgv())[i], sizeof all - n);
        n = SDL_strlen(all);
    }
    return give(all, out, cap);
#else
    char all[1000];
    int f = open("/proc/self/cmdline", O_RDONLY);
    ssize_t n = f >= 0 ? read(f, all, sizeof all - 1) : 0;
    if (f >= 0) close(f);
    if (n <= 0) return 0;
    all[n] = 0;
    size_t skip = SDL_strlen(all) + 1;
    for (ssize_t i = (ssize_t)skip; i < n; i++) if (!all[i]) all[i] = '\n';
    return (ssize_t)skip < n ? give(all + skip, out, cap) : 0;
#endif
}

void ship_wait(int32_t ms) { SDL_Delay((Uint32)SDL_max(ms, 0)); }

// ---- The lock ----

static bool random_bytes(uint8_t *out, size_t n) {
#ifdef SDL_PLATFORM_WINDOWS
    typedef BOOLEAN(WINAPI * Random)(void *, ULONG);
    HMODULE m = LoadLibraryA("advapi32.dll");
    union { FARPROC p; Random f; } r = { .p = m ? GetProcAddress(m, "SystemFunction036") : NULL };
    return (r.p && r.f(out, (ULONG)n)) || SDL_SetError("the system gave no random numbers");
#else
    int f = open("/dev/urandom", O_RDONLY);
    bool ok = f >= 0 && read(f, out, n) == (ssize_t)n;
    if (f >= 0) close(f);
    return ok || SDL_SetError("the system gave no random numbers");
#endif
}

// The game's own key, kept as text in a file. The first export makes it.
static bool game_key(const char *path, uint8_t key[32]) {
    size_t size = 0;
    char *old = SDL_LoadFile(path, &size), hex[65];
    if (old) {
        bool ok = size >= 64;
        for (int i = 0; ok && i < 32; i++) {
            unsigned v = 0;
            ok = SDL_isxdigit(old[i * 2]) && SDL_isxdigit(old[i * 2 + 1]) && SDL_sscanf(old + i * 2, "%2x", &v) == 1;
            key[i] = (uint8_t)v;
        }
        SDL_free(old);
        return ok || SDL_SetError("\"%s\" is not a key. Put your copy of it back", path);
    }
    if (SDL_GetPathInfo(path, NULL)) return SDL_SetError("\"%s\" cannot be read", path);
    if (!random_bytes(key, 32)) return false;
    for (int i = 0; i < 32; i++) SDL_snprintf(hex + i * 2, 3, "%02x", key[i]);
    return SDL_SaveFile(path, hex, 64);
}

static bool write_part(SDL_IOStream *f, const uint8_t key[32], uint64_t number, uint8_t *data, size_t size) {
    uint8_t nonce[12], tag[SEAL_TAG];
    seal_nonce(number, nonce);
    seal_close(key, nonce, data, size, tag);
    return SDL_WriteIO(f, data, size) == size && SDL_WriteIO(f, tag, sizeof tag) == sizeof tag;
}

// Reads everything back, as the game will.
static bool check_pack(const char *path, const uint8_t key[32], uint32_t count) {
    SDL_IOStream *f = SDL_IOFromFile(path, "rb");
    uint8_t head[PACK_HEAD], files[32], nonce[12], *list = NULL;
    bool ok = f && SDL_ReadIO(f, head, sizeof head) == sizeof head;
    if (ok) seal_derive(key, head, files), seal_nonce(0, nonce);
    ok = ok && seal_open(files, nonce, head + SEAL_SALT, 16, head + SEAL_SALT + 16);
    size_t size = ok ? (size_t)seal_get64(head + SEAL_SALT + 8) : 0, at = 4;
    ok = ok && (list = malloc(size + SEAL_TAG)) && SDL_ReadIO(f, list, size + SEAL_TAG) == size + SEAL_TAG;
    seal_nonce(1, nonce);
    ok = ok && seal_open(files, nonce, list, size, list + size) && seal_get(list) == count;
    for (uint32_t i = 0; ok && i < count; i++) {
        uint32_t name = (uint32_t)list[at] | (uint32_t)list[at + 1] << 8;
        size_t n = (size_t)seal_get64(list + at + 10);
        uint8_t *data = malloc(n + SEAL_TAG);
        seal_nonce((uint64_t)i + 2, nonce);
        ok = data && SDL_ReadIO(f, data, n + SEAL_TAG) == n + SEAL_TAG && seal_open(files, nonce, data, n, data + n);
        free(data);
        at += 18 + name;
    }
    free(list);
    if (f) SDL_CloseIO(f);
    return ok || SDL_SetError("the locked file could not be read back");
}

// Locks files, named one in a line, into one file.
int32_t ship_pack(const uint8_t *out, size_t out_size, const uint8_t *key_path, size_t key_size, const uint8_t *names, size_t names_size) {
    char path[MAX_PATH_SIZE], key_file[MAX_PATH_SIZE], full[MAX_PATH_SIZE];
    uint8_t key[32], head[PACK_HEAD], files[32], nonce[12];
    if (!game_key(place(key_path, key_size, key_file, sizeof key_file), key) || !random_bytes(head, SEAL_SALT)) return 0;
    uint32_t count = 0;
    size_t list_size = 4;
    for (size_t i = 0, start = 0; i < names_size; i++) if (names[i] == '\n') {
        if (i - start > 1000) return SDL_SetError("a file has too long a name"), 0;
        count++, list_size += 18 + (i - start), start = i + 1;
    }
    uint8_t *list = malloc(list_size + 1);
    if (!list) return 0;
    seal_put(list, count);
    uint64_t at = PACK_HEAD + list_size + SEAL_TAG;
    bool ok = true;
    for (size_t i = 0, start = 0, to = 4; ok && i < names_size; i++) if (names[i] == '\n') {
        SDL_PathInfo info;
        size_t n = i - start;
        ok = SDL_GetPathInfo(place(names + start, n, full, sizeof full), &info);
        if (!ok) break;
        list[to] = (uint8_t)n, list[to + 1] = (uint8_t)(n >> 8);
        seal_put64(list + to + 2, at), seal_put64(list + to + 10, info.size);
        SDL_memcpy(list + to + 18, names + start, n);
        at += info.size + SEAL_TAG, to += 18 + n, start = i + 1;
    }
    seal_derive(key, head, files);
    seal_nonce(0, nonce);
    SDL_memcpy(head + SEAL_SALT, PACK_MARK, 8);
    seal_put64(head + SEAL_SALT + 8, list_size);
    seal_close(files, nonce, head + SEAL_SALT, 16, head + SEAL_SALT + 16);
    SDL_IOStream *f = ok ? SDL_IOFromFile(place(out, out_size, path, sizeof path), "wb") : NULL;
    // The list is locked as it is written, so the sizes are kept for comparing.
    uint8_t *plain = malloc(list_size + 1);
    ok = f && plain && SDL_WriteIO(f, head, sizeof head) == sizeof head;
    if (plain) SDL_memcpy(plain, list, list_size);
    ok = ok && write_part(f, files, 1, list, list_size);
    uint64_t number = 2;
    for (size_t i = 0, start = 0, to = 4; ok && i < names_size; i++) if (names[i] == '\n') {
        size_t size = 0, n = i - start;
        uint8_t *data = SDL_LoadFile(place(names + start, n, full, sizeof full), &size);
        ok = data && (size == seal_get64(plain + to + 10) || SDL_SetError("\"%s\" changed while it was read", full)) && write_part(f, files, number++, data, size);
        SDL_free(data);
        to += 18 + n, start = i + 1;
    }
    free(plain);
    free(list);
    if (f) ok = SDL_CloseIO(f) && ok;
    return ok && check_pack(path, key, count) ? 1 : 0;
}

// ---- The program ----

#ifdef SDL_PLATFORM_WINDOWS
// Gives the program a picture, in the sizes that Windows shows.
static bool set_icon(const char *exe, const char *picture) {
    static const int SIZES[] = { 256, 64, 48, 32, 24, 16 };
    enum { COUNT = SDL_arraysize(SIZES) };
    wchar_t wide[MAX_PATH_SIZE];
    SDL_Surface *loaded = SDL_LoadPNG(picture), *all = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_BGRA32) : NULL;
    SDL_DestroySurface(loaded);
    if (!all) return false;
    if (!MultiByteToWideChar(CP_UTF8, 0, exe, -1, wide, SDL_arraysize(wide))) return SDL_SetError("the path is too long");
    HANDLE h = BeginUpdateResourceW(wide, FALSE);
    if (!h) return SDL_SetError("the program cannot be changed (Windows says %lu)", GetLastError());
    uint8_t group[6 + 14 * COUNT] = { 0, 0, 1, 0, COUNT, 0 };
    bool ok = true;
    for (int k = 0; ok && k < COUNT; k++) {
        int s = SIZES[k];
        size_t mask = (size_t)((s + 31) / 32 * 4) * (size_t)s, size = 40 + (size_t)s * (size_t)s * 4 + mask;
        uint8_t *image = calloc(size, 1);
        // Halving first keeps small pictures clean.
        SDL_Surface *now = SDL_DuplicateSurface(all);
        while (now && now->w / 2 >= s) {
            SDL_Surface *half = SDL_ScaleSurface(now, now->w / 2, now->h / 2, SDL_SCALEMODE_LINEAR);
            SDL_DestroySurface(now);
            now = half;
        }
        SDL_Surface *small = now ? SDL_ScaleSurface(now, s, s, SDL_SCALEMODE_LINEAR) : NULL;
        SDL_DestroySurface(now);
        ok = image && small;
        if (ok) {
            seal_put(image, 40), seal_put(image + 4, (uint32_t)s), seal_put(image + 8, (uint32_t)s * 2);
            image[12] = 1, image[14] = 32;
            for (int y = 0; y < s; y++) SDL_memcpy(image + 40 + (size_t)(s - 1 - y) * (size_t)s * 4, (uint8_t *)small->pixels + y * small->pitch, (size_t)s * 4);
            uint8_t *g = group + 6 + 14 * k;
            g[0] = g[1] = (uint8_t)s, g[4] = 1, g[6] = 32, seal_put(g + 8, (uint32_t)size), g[12] = (uint8_t)(k + 1);
            ok = UpdateResourceW(h, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(k + 1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), image, (DWORD)size);
        }
        SDL_DestroySurface(small);
        free(image);
    }
    SDL_DestroySurface(all);
    ok = ok && UpdateResourceW(h, MAKEINTRESOURCEW(14), MAKEINTRESOURCEW(1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), group, sizeof group);
    ok = EndUpdateResourceW(h, !ok) && ok;
    return ok || SDL_SetError("the icon could not be put into the program (Windows says %lu)", GetLastError());
}
#endif

#ifdef __linux__
// Where in the file something is that the program has at `address` when it runs, or 0.
static size_t file_place(const uint8_t *all, size_t size, uint64_t address) {
    const Elf64_Ehdr *head = (const Elf64_Ehdr *)all;
    for (int i = 0; i < head->e_phnum; i++) {
        size_t at = (size_t)head->e_phoff + (size_t)i * sizeof(Elf64_Phdr);
        if (at + sizeof(Elf64_Phdr) > size) return 0;
        Elf64_Phdr p;
        SDL_memcpy(&p, all + at, sizeof p);
        if (p.p_type == PT_LOAD && address >= p.p_vaddr && address - p.p_vaddr < p.p_filesz) return (size_t)(address - p.p_vaddr + p.p_offset);
    }
    return 0;
}

// Makes a Linux program look for its libraries in its own folder, not where this computer has them.
static bool look_beside(uint8_t *all, size_t size) {
    static const char beside[] = "$ORIGIN";
    if (size < sizeof(Elf64_Ehdr) || SDL_memcmp(all, ELFMAG, 4) != 0 || all[EI_CLASS] != ELFCLASS64) return SDL_SetError("it is not a program for this computer");
    const Elf64_Ehdr *head = (const Elf64_Ehdr *)all;
    for (int i = 0; i < head->e_phnum; i++) {
        size_t at = (size_t)head->e_phoff + (size_t)i * sizeof(Elf64_Phdr);
        Elf64_Phdr p;
        if (at + sizeof p > size) break;
        SDL_memcpy(&p, all + at, sizeof p);
        if (p.p_type != PT_DYNAMIC || p.p_offset + p.p_filesz > size) continue;
        uint64_t names = 0, path = UINT64_MAX;
        for (size_t d = 0; d + sizeof(Elf64_Dyn) <= p.p_filesz; d += sizeof(Elf64_Dyn)) {
            Elf64_Dyn e;
            SDL_memcpy(&e, all + p.p_offset + d, sizeof e);
            if (e.d_tag == DT_STRTAB) names = e.d_un.d_ptr;
            if (e.d_tag == DT_RUNPATH || e.d_tag == DT_RPATH) path = e.d_un.d_val;
        }
        size_t to = path == UINT64_MAX ? 0 : file_place(all, size, names + path);
        if (to == 0 || to + sizeof beside > size || strnlen((char *)all + to, size - to) < sizeof beside - 1) break;
        SDL_memcpy(all + to, beside, sizeof beside);
        return true;
    }
    return SDL_SetError("the program does not say where its libraries are");
}
#endif

// The file that SDL is in on this computer. Windows has it beside the program.
int32_t ship_library(uint8_t *out, size_t cap) {
#ifdef SDL_PLATFORM_WINDOWS
    return give("SDL3.dll", out, cap);
#else
    Dl_info info;
    char real[4096];
    if (!dladdr((void *)SDL_GetBasePath, &info) || !info.dli_fname || !realpath(info.dli_fname, real)) return SDL_SetError("SDL was not found"), 0;
    return give(real, out, cap);
#endif
}

// Copies a file from anywhere on this computer.
int32_t ship_fetch(const uint8_t *from, size_t from_size, const uint8_t *to, size_t to_size) {
    char a[MAX_PATH_SIZE], b[MAX_PATH_SIZE], full[MAX_PATH_SIZE + 1024];
    text(from, from_size, a, sizeof a);
    bool anywhere = a[0] == '/' || (a[0] && a[1] == ':');
    SDL_snprintf(full, sizeof full, "%s%s", anywhere ? "" : root(), a);
    return SDL_CopyFile(full, place(to, to_size, b, sizeof b)) ? 1 : 0;
}

// Turns a program that was just built into a finished one: with an icon, without a console, and with the key.
int32_t ship_finish(const uint8_t *path, size_t n, const uint8_t *key_path, size_t key_size, const uint8_t *icon, size_t icon_size) {
    char exe[MAX_PATH_SIZE], key_file[MAX_PATH_SIZE], picture[MAX_PATH_SIZE];
    uint8_t key[32], salt[SEAL_SALT], tail[TAIL_SIZE], back[32];
    if (!game_key(place(key_path, key_size, key_file, sizeof key_file), key) || !random_bytes(salt, sizeof salt)) return 0;
    place(path, n, exe, sizeof exe);
    place(icon, icon_size, picture, sizeof picture);
#ifdef SDL_PLATFORM_WINDOWS
    if (icon_size > 0 && !set_icon(exe, picture)) return 0;
#endif
    size_t size = 0;
    uint8_t *all = SDL_LoadFile(exe, &size);
    if (!all) return 0;
    bool ok = size > 1024;
    if (ok && all[0] == 'M' && all[1] == 'Z') {
        uint32_t pe = seal_get(all + 60);
        ok = pe < size - 400 && seal_get(all + pe) == 0x4550u;
        // 3 is a program with a console, 2 one without.
        if (ok && all[pe + 24 + 68] == 3) all[pe + 24 + 68] = 2;
        ok = ok && (tail_end(all, size, size) == size || SDL_SetError("the program is signed already. Sign it after exporting"));
    }
#ifdef __linux__
    else ok = ok && look_beside(all, size);
#elif !defined(SDL_PLATFORM_WINDOWS)
    // A Mac refuses a program that was changed after it was signed, and every program is signed when it is built.
    else ok = SDL_SetError("exporting on a Mac is not possible yet");
#endif
    if (!ok) {
        SDL_free(all);
        return 0;
    }
    // A signature begins at a multiple of eight, right behind the tail.
    size_t whole = (size + 7) & ~(size_t)7;
    uint8_t *more = calloc(whole + TAIL_SIZE, 1);
    if (more) SDL_memcpy(more, all, size);
    SDL_free(all);
    if (!more) return 0;
    tail_make(key, salt, tail);
    SDL_memcpy(more + whole, tail, TAIL_SIZE);
    ok = tail_read(tail, back) && SDL_memcmp(back, key, 32) == 0 && SDL_SaveFile(exe, more, whole + TAIL_SIZE);
    free(more);
#ifndef SDL_PLATFORM_WINDOWS
    ok = ok && chmod(exe, 0755) == 0;
#endif
    return ok ? 1 : 0;
}
