// What a finished game does differently: it reads its files from one locked file, locks its saved games, and
// writes down what happened when something goes wrong. Also the clock behind the profiler.

#include "old_glibc.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "seal.h"
#include "render_int.h"

#ifdef SDL_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif
#ifdef SDL_PLATFORM_APPLE
#include <mach-o/dyld.h>
#endif

#ifdef SDL_PLATFORM_WINDOWS
// ---- When SDL3.dll is missing ----

// Windows loads it when the first of its functions is called, and asks here when that fails. Nothing of SDL works
// in here. The names, numbers and first places are those of Microsoft's delayimp.h.
typedef struct { DWORD size; const void *table; FARPROC *slot; const char *dll; } Late;
typedef FARPROC(WINAPI *LateHook)(unsigned what, Late *late);

static FARPROC WINAPI cannot_load(unsigned what, Late *late) {
    enum { NO_LIBRARY = 3, NO_FUNCTION = 4 };
    if (what != NO_LIBRARY && what != NO_FUNCTION) return NULL;
    char text[600];
    snprintf(text, sizeof text, what == NO_LIBRARY ? "%s is missing or damaged.\n\nIt has to be in the same folder as this program. Please unpack the whole folder again, and start the program from there."
        : "This is not the right %s.\n\nPlease unpack the whole folder again, and start the program from there.", late->dll);
    fprintf(stderr, "%s\n", text);
    fflush(stderr);
    // Nobody could close a window that a test or a script opens.
    DWORD kind = GetFileType(GetStdHandle(STD_ERROR_HANDLE));
    if (kind != FILE_TYPE_PIPE && kind != FILE_TYPE_DISK && !(GetErrorMode() & SEM_FAILCRITICALERRORS)) {
        typedef int(WINAPI * Box)(HWND, LPCSTR, LPCSTR, UINT);
        HMODULE m = LoadLibraryA("user32.dll");
        union { FARPROC p; Box f; } box = { .p = m ? GetProcAddress(m, "MessageBoxA") : NULL };
        if (box.p) box.f(NULL, text, "The program cannot start", MB_OK | MB_ICONERROR | MB_TASKMODAL);
    }
    ExitProcess(0xC0000135); // what Windows itself says when a DLL is missing
}
extern const LateHook __pfnDliFailureHook2;
const LateHook __pfnDliFailureHook2 = cannot_load;

// Finds all of SDL's functions before the program begins, when the DLL is there. This has to be: LLVM's linker (19, and
// what GitHub had in December 2026) keeps the decimal numbers of a call where Microsoft's helper writes over them, so a
// function that is found while it is being called, such as SDL_fabsf, gets a wrong number that first time.
HRESULT WINAPI __HrLoadAllImportsForDll(LPCSTR dll);
__attribute__((constructor)) static void load_early(void) {
    if (LoadLibraryA("SDL3.dll")) __HrLoadAllImportsForDll("SDL3.dll");
}
#endif

// ---- The locked file ----

typedef struct { char *name; uint64_t at, size; } Packed;

static struct {
    bool looked, finished;
    uint8_t key[32], files_key[32];
    char path[1024];
    Packed *files;
    uint32_t count;
    const char *trouble;
} P;

static bool own_program(char *out, size_t cap) {
#ifdef SDL_PLATFORM_WINDOWS
    wchar_t wide[1024];
    DWORD n = GetModuleFileNameW(NULL, wide, SDL_arraysize(wide));
    return n > 0 && n < SDL_arraysize(wide) && WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, NULL, NULL) > 0;
#elif defined(SDL_PLATFORM_APPLE)
    uint32_t size = (uint32_t)cap;
    return _NSGetExecutablePath(out, &size) == 0;
#else
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n <= 0) return false;
    out[n] = 0;
    return true;
#endif
}

static bool read_at(SDL_IOStream *f, uint64_t at, void *out, size_t size) {
    return SDL_SeekIO(f, (Sint64)at, SDL_IO_SEEK_SET) >= 0 && SDL_ReadIO(f, out, size) == size;
}

// Reads and unlocks a part of the file, with its tag behind it.
static uint8_t *open_part(SDL_IOStream *f, uint64_t at, uint64_t size, uint64_t number) {
    uint8_t nonce[12], *all = size < SIZE_MAX - 64 ? SDL_malloc((size_t)size + SEAL_TAG + 1) : NULL;
    if (!all) return NULL;
    seal_nonce(number, nonce);
    if (read_at(f, at, all, (size_t)size + SEAL_TAG) && seal_open(P.files_key, nonce, all, (size_t)size, all + size)) {
        // Texts end with a zero, as with SDL_LoadFile.
        all[size] = 0;
        return all;
    }
    SDL_free(all);
    return NULL;
}

static bool read_list(SDL_IOStream *f) {
    uint8_t head[PACK_HEAD], nonce[12];
    if (!read_at(f, 0, head, sizeof head)) return false;
    seal_derive(P.key, head, P.files_key);
    seal_nonce(0, nonce);
    if (!seal_open(P.files_key, nonce, head + SEAL_SALT, 16, head + SEAL_SALT + 16) || SDL_memcmp(head + SEAL_SALT, PACK_MARK, 8) != 0) return false;
    uint64_t size = seal_get64(head + SEAL_SALT + 8), at = 4;
    uint8_t *list = size >= 4 && size < 1u << 28 ? open_part(f, PACK_HEAD, size, 1) : NULL;
    if (!list) return false;
    uint32_t count = seal_get(list);
    P.files = SDL_calloc((size_t)count + 1, sizeof *P.files);
    bool ok = P.files != NULL;
    for (uint32_t i = 0; ok && i < count; i++) {
        ok = at + 18 <= size;
        uint32_t name = ok ? (uint32_t)list[at] | (uint32_t)list[at + 1] << 8 : 0;
        ok = ok && at + 18 + name <= size;
        if (!ok) break;
        P.files[i] = (Packed){ SDL_calloc(name + 1, 1), seal_get64(list + at + 2), seal_get64(list + at + 10) };
        if (P.files[i].name) SDL_memcpy(P.files[i].name, list + at + 18, name);
        else ok = false;
        at += 18 + name;
        P.count = i + 1;
    }
    SDL_free(list);
    return ok;
}

// Whether this is a finished game, which has its key at the end of the program.
static bool finished(void) {
    if (P.looked) return P.finished;
    P.looked = true;
    char path[1024];
    uint8_t head[4096], tail[TAIL_SIZE];
    SDL_IOStream *f = own_program(path, sizeof path) ? SDL_IOFromFile(path, "rb") : NULL;
    if (!f) return false;
    Sint64 size = SDL_GetIOSize(f);
    size_t n = SDL_ReadIO(f, head, sizeof head);
    uint64_t end = size > 0 ? tail_end(head, n, (uint64_t)size) : 0;
    P.finished = end > TAIL_SIZE && read_at(f, end - TAIL_SIZE, tail, sizeof tail) && tail_read(tail, P.key);
    SDL_CloseIO(f);
    if (!P.finished) return false;
    const char *base = SDL_GetBasePath();
    SDL_snprintf(P.path, sizeof P.path, "%sgame.shonit", base ? base : "");
    f = SDL_IOFromFile(P.path, "rb");
    if (f && !read_list(f)) {
        P.trouble = "game.shonit is damaged or belongs to another program. Install the game again";
        P.count = 0;
    }
    if (f) SDL_CloseIO(f);
    else P.trouble = "game.shonit is missing. It has to be in the same folder as the program";
    return true;
}

static int packed(const char *name) {
    if (!finished()) return -1;
    for (uint32_t i = 0; i < P.count; i++) {
        const char *a = P.files[i].name, *b = name;
        while (*a && (*a == *b || (*a == '/' && *b == '\\'))) a++, b++;
        if (!*a && !*b) return (int)i;
    }
    return -1;
}

const char *pack_trouble(void) { return finished() ? P.trouble : NULL; }

bool file_is_packed(const char *name) { return packed(name) >= 0; }

// Reads a whole file, from the locked file when it is in there.
void *load_file(const char *path, size_t *size) {
    int i = packed(path);
    if (i < 0) return SDL_LoadFile(path, size);
    SDL_IOStream *f = SDL_IOFromFile(P.path, "rb");
    uint8_t *all = f ? open_part(f, P.files[i].at, P.files[i].size, (uint64_t)i + 2) : NULL;
    if (f) SDL_CloseIO(f);
    if (!all) return SDL_SetError("\"%s\" in game.shonit is damaged. Install the game again", path), NULL;
    *size = (size_t)P.files[i].size;
    return all;
}

int32_t render_finished(void) { return finished() ? 1 : 0; }

// ---- Saved games ----

static void random_bytes(uint8_t *out, size_t n) {
#ifdef SDL_PLATFORM_WINDOWS
    typedef BOOLEAN(WINAPI * Random)(void *, ULONG);
    HMODULE m = LoadLibraryA("advapi32.dll");
    union { FARPROC p; Random f; } r = { .p = m ? GetProcAddress(m, "SystemFunction036") : NULL };
    if (r.p && r.f(out, (ULONG)n)) return;
#else
    int f = open("/dev/urandom", O_RDONLY);
    bool ok = f >= 0 && read(f, out, n) == (ssize_t)n;
    if (f >= 0) close(f);
    if (ok) return;
#endif
    // Only has to differ from last time, because the key stays secret.
    Uint64 seed = SDL_GetPerformanceCounter() ^ (Uint64)(uintptr_t)&seed;
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t)SDL_rand_bits_r(&seed);
}

// Players may change their settings by hand, but not their saved games.
bool is_locked_name(const uint8_t *name, size_t len) {
    static const char plain[] = "settings.json";
    return finished() && !(len == sizeof plain - 1 && SDL_memcmp(name, plain, len) == 0);
}

static void saves_key(const uint8_t salt[SEAL_SALT], uint8_t out[32]) {
    static const uint8_t purpose[SEAL_SALT] = "saved games";
    uint8_t key[32];
    seal_derive(P.key, purpose, key);
    seal_derive(key, salt, out);
}

// A locked copy of `data`: a salt, the data, a tag.
uint8_t *lock_save(const uint8_t *data, size_t size, size_t *out_size) {
    uint8_t *all = SDL_malloc(SEAL_SALT + size + SEAL_TAG), key[32], nonce[12] = { 0 };
    if (!all) return NULL;
    random_bytes(all, SEAL_SALT);
    saves_key(all, key);
    if (size > 0) SDL_memcpy(all + SEAL_SALT, data, size);
    seal_close(key, nonce, all + SEAL_SALT, size, all + SEAL_SALT + size);
    *out_size = SEAL_SALT + size + SEAL_TAG;
    return all;
}

// Unlocks it where it is and returns where it begins, or NULL when somebody changed it.
uint8_t *unlock_save(uint8_t *all, size_t *size) {
    uint8_t key[32], nonce[12] = { 0 };
    if (*size < SEAL_SALT + SEAL_TAG) return NULL;
    saves_key(all, key);
    *size -= SEAL_SALT + SEAL_TAG;
    return seal_open(key, nonce, all + SEAL_SALT, *size, all + SEAL_SALT + *size) ? all + SEAL_SALT : NULL;
}

// ---- What happened ----

static struct {
    int file;
    char folder[900], path[1024], title[128];
    Uint64 since;
} L = { .file = -1 };

#ifdef SDL_PLATFORM_WINDOWS
#define write_fd _write
#define close_fd _close
#else
#define write_fd write
#define close_fd close
#endif

// Milliseconds on a clock that goes on when SDL has closed.
static Uint64 clock_ms(void) {
#ifdef SDL_PLATFORM_WINDOWS
    return GetTickCount64();
#else
    struct timespec t = { 0 };
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (Uint64)t.tv_sec * 1000 + (Uint64)t.tv_nsec / 1000000;
#endif
}

// Without SDL or memory of its own, because it also runs after a crash.
static void put(const char *text) {
    size_t n = 0;
    while (text[n]) n++;
    if (L.file >= 0 && n > 0) { if (write_fd(L.file, text, (unsigned)n) < 0) return; }
}

static void put_time(void) {
    char t[32];
    Uint64 ms = clock_ms() - L.since;
    snprintf(t, sizeof t, "%4u:%02u.%03u  ", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000));
    put(t);
}

static void note(const char *text) {
    put_time();
    put(text);
    put("\n");
}

static void SDLCALL on_log(void *data, int category, SDL_LogPriority priority, const char *text) {
    (void)category;
    if (priority >= SDL_LOG_PRIORITY_INFO) note(text);
    SDL_LogOutputFunction usual = SDL_GetDefaultLogOutputFunction();
    if (!finished()) usual(data, category, priority, text);
}

int32_t render_note(const uint8_t *text, size_t len) {
    char line[1024];
    size_t n = SDL_min(len, sizeof line - 1);
    if (n > 0) SDL_memcpy(line, text, n);
    line[n] = 0;
    if (L.file < 0) return 0;
    note(line);
    return 1;
}

#ifdef SDL_PLATFORM_WINDOWS
static const char *crash_name(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "it used memory that is not its own";
        case EXCEPTION_STACK_OVERFLOW: return "too many functions called each other";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "it stopped itself";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "it divided by zero";
        case EXCEPTION_IN_PAGE_ERROR: return "a file or a disk could not be read";
        default: return "the system stopped it";
    }
}

// Asks for the picture of the program that a debugger can open.
static void write_dump(EXCEPTION_POINTERS *e) {
    typedef struct { DWORD thread; EXCEPTION_POINTERS *what; BOOL client; } Info;
    typedef BOOL(WINAPI * Dump)(HANDLE, DWORD, HANDLE, int, Info *, void *, void *);
    HMODULE m = LoadLibraryA("dbghelp.dll");
    union { FARPROC p; Dump f; } d = { .p = m ? GetProcAddress(m, "MiniDumpWriteDump") : NULL };
    char path[1100];
    wchar_t wide[1100];
    snprintf(path, sizeof path, "%scrash.dmp", L.folder);
    if (!d.p || !MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, SDL_arraysize(wide))) return;
    HANDLE f = CreateFileW(wide, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    Info info = { GetCurrentThreadId(), e, FALSE };
    d.f(GetCurrentProcess(), GetCurrentProcessId(), f, 0, &info, NULL, NULL);
    CloseHandle(f);
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *e) {
    static LONG once;
    if (InterlockedExchange(&once, 1)) return EXCEPTION_EXECUTE_HANDLER;
    char line[400];
    put_time();
    snprintf(line, sizeof line, "CRASH: %s (code %08lx)\n", crash_name(e->ExceptionRecord->ExceptionCode), (unsigned long)e->ExceptionRecord->ExceptionCode);
    put(line);
    void *at[48];
    USHORT n = RtlCaptureStackBackTrace(0, 48, at, NULL);
    for (int i = -1; i < n; i++) {
        void *a = i < 0 ? e->ExceptionRecord->ExceptionAddress : at[i];
        HMODULE m = NULL;
        char name[260] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m)) GetModuleFileNameA(m, name, sizeof name);
        const char *file = name;
        for (const char *c = name; *c; c++) if (*c == '\\' || *c == '/') file = c + 1;
        snprintf(line, sizeof line, "    %s %s+0x%llx\n", i < 0 ? "at  " : "from", file, (unsigned long long)((char *)a - (char *)m));
        put(line);
    }
    write_dump(e);
    if (finished()) {
        char text[1500];
        wchar_t wide[1500], title[128];
        snprintf(text, sizeof text, "%s has stopped because of a mistake in the program.\n\nWhat happened is written in\n%s\n\nPlease send that file to whoever made the game.", L.title, L.path);
        MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, SDL_arraysize(wide));
        MultiByteToWideChar(CP_UTF8, 0, L.title, -1, title, SDL_arraysize(title));
        typedef int(WINAPI * Box)(HWND, LPCWSTR, LPCWSTR, UINT);
        HMODULE m = LoadLibraryA("user32.dll");
        union { FARPROC p; Box f; } box = { .p = m ? GetProcAddress(m, "MessageBoxW") : NULL };
        if (box.p) box.f(NULL, wide, title, MB_OK | MB_ICONERROR | MB_TASKMODAL);
    }
    return finished() ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
#else
static void on_crash(int sig) {
    char line[100];
    put_time();
    snprintf(line, sizeof line, "CRASH: signal %d\n", sig);
    put(line);
    void *at[48];
    int n = backtrace(at, 48);
    if (L.file >= 0) backtrace_symbols_fd(at, n, L.file);
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

static int open_log(const char *path) {
#ifdef SDL_PLATFORM_WINDOWS
    wchar_t wide[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, SDL_arraysize(wide))) return -1;
    HANDLE h = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? -1 : _open_osfhandle((intptr_t)h, _O_BINARY);
#else
    return open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
#endif
}

static const char LAST_LINE[] = "Closed as usual";

// Starts "log.txt" in the game's own folder. When the last one ends in the middle, it is kept as "crash.txt"
// and its path goes into `out`. Returns the length of that, or 0.
int32_t render_log_begin(const uint8_t *title, size_t len, uint8_t *out, size_t cap) {
    const char *folder = game_folder();
    if (!folder || L.file >= 0) return 0;
    size_t n = SDL_min(len, sizeof L.title - 1);
    SDL_memcpy(L.title, title, n);
    L.title[n] = 0;
    SDL_strlcpy(L.folder, folder, sizeof L.folder);
    SDL_snprintf(L.path, sizeof L.path, "%slog.txt", folder);
    char crash[1024] = "";
    size_t size = 0;
    char *last = SDL_LoadFile(L.path, &size);
    // While another window of the same game is open, its log cannot be moved, so it is not taken for a crash.
    if (last && size > 0 && !SDL_strstr(last, LAST_LINE)) {
        SDL_snprintf(crash, sizeof crash, "%scrash.txt", folder);
#ifndef SDL_PLATFORM_WINDOWS
        const char *process = SDL_strstr(last, "process ");
        if (process && kill((pid_t)SDL_atoi(process + 8), 0) == 0) crash[0] = 0;
#endif
        if (crash[0] && !SDL_RenamePath(L.path, crash)) crash[0] = 0;
    }
    SDL_free(last);
    L.since = clock_ms();
    L.file = open_log(L.path);
    if (L.file < 0) {
        SDL_snprintf(L.path, sizeof L.path, "%slog-2.txt", folder);
        L.file = open_log(L.path);
    }
    if (L.file < 0) return 0;
    char line[400];
    SDL_Time now;
    SDL_DateTime t = { 0 };
    if (SDL_GetCurrentTime(&now)) SDL_TimeToDateTime(now, &t, true);
#ifdef SDL_PLATFORM_WINDOWS
    unsigned id = (unsigned)GetCurrentProcessId();
#else
    unsigned id = (unsigned)getpid();
#endif
    SDL_snprintf(line, sizeof line, "%s, %04d-%02d-%02d %02d:%02d, process %u%s\n%s, %d processor cores, %d MB of memory\n\n", L.title, t.year, t.month, t.day, t.hour, t.minute, id,
        finished() ? "" : " (not a finished game)", SDL_GetPlatform(), SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM());
    put(line);
    SDL_SetLogOutputFunction(on_log, NULL);
    // Blood writes its own errors to the console, which a finished game does not have.
    if (finished()) {
#ifdef SDL_PLATFORM_WINDOWS
        SetStdHandle(STD_ERROR_HANDLE, (HANDLE)_get_osfhandle(L.file));
        _dup2(L.file, 2);
#else
        dup2(L.file, 2);
#endif
    }
#ifdef SDL_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(on_crash);
#else
    for (int i = 0; i < 5; i++) signal((int[]){ SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT }[i], on_crash);
#endif
    if (!finished()) return 0;
    size_t m = SDL_min(SDL_strlen(crash), cap);
    SDL_memcpy(out, crash, m);
    return (int32_t)m;
}

void render_log_end(void) {
    if (L.file < 0) return;
    note(LAST_LINE);
    SDL_SetLogOutputFunction(SDL_GetDefaultLogOutputFunction(), NULL);
    if (!finished()) close_fd(L.file);
    L.file = -1;
}

// ---- The clock behind the profiler ----

#define MAX_PARTS 24
typedef struct { char name[24]; Uint64 now; float usual, worst; } Clock;
static struct { Clock all[MAX_PARTS]; int count, open; Uint64 since; } C = { .open = -1 };

// Ends the part that is running and begins this one. An empty name only ends.
void render_part(const uint8_t *name, size_t len) {
    Uint64 now = SDL_GetTicksNS();
    if (C.open >= 0) C.all[C.open].now += now - C.since;
    C.open = -1;
    C.since = now;
    char wanted[24];
    size_t n = SDL_min(len, sizeof wanted - 1);
    if (n == 0) return;
    SDL_memcpy(wanted, name, n);
    wanted[n] = 0;
    for (int i = 0; i < C.count; i++) if (SDL_strcmp(C.all[i].name, wanted) == 0) C.open = i;
    if (C.open < 0 && C.count < MAX_PARTS) {
        C.open = C.count++;
        C.all[C.open] = (Clock){ 0 };
        SDL_strlcpy(C.all[C.open].name, wanted, sizeof wanted);
    }
}

// Ends a frame. Writes "name|usual|worst" for each part, in thousandths of a millisecond, one in a line.
int32_t render_parts(uint8_t *out, size_t cap) {
    render_part(NULL, 0);
    char text[MAX_PARTS * 64] = "";
    size_t n = 0;
    for (int i = 0; i < C.count; i++) {
        Clock *p = &C.all[i];
        float ms = (float)p->now * 1e-6f;
        p->now = 0;
        p->usual += (ms - p->usual) * 0.05f;
        p->worst = SDL_max(ms, p->worst * 0.995f);
        n += (size_t)SDL_snprintf(text + n, sizeof text - n, "%s|%d|%d\n", p->name, (int)(p->usual * 1000.0f), (int)(p->worst * 1000.0f));
    }
    n = SDL_min(n, cap);
    SDL_memcpy(out, text, n);
    return (int32_t)n;
}
