/*
 * PvZ GOTY 1.2.0.1096 runtime widescreen loader (winmm.dll proxy).
 *
 * Loaded by popcapgame1.exe through a per-exe Wine DLL override. Before the game's
 * entry point runs, it checks that the in-memory .text is the exact known build and
 * then applies the widescreen layout patches of NeViNez/pvz-widescreen-patcher
 * (generated into patches.h). Nothing on disk is modified. If anything does not
 * match, the game runs unmodified. All winmm calls are forwarded to the real winmm.
 *
 * After that, display.c adds window size presets, scaled presentation, full-width menus
 * and a Window Size row in the Options dialog.
 *
 * Set PVZ_WIDESCREEN=0 in the environment to skip the patches for one launch.
 */
#include <windows.h>
#include "exports.h"
#include "patches.h"
#include "display.h"

#define GAME_BASE 0x400000u

FARPROC ws_real[WS_EXPORT_COUNT];   /* jump targets used by exports.S */

static HMODULE self_module;
static char log_text[512];
static int log_len;

void log_add(const char *s)
{
    while (*s && log_len < (int)sizeof(log_text) - 1)
        log_text[log_len++] = *s++;
}

void log_uint(unsigned v)
{
    char buf[11];
    int i = sizeof buf - 1;
    buf[i] = 0;
    do buf[--i] = (char)('0' + v % 10); while (v /= 10);
    log_add(buf + i);
}

/* Write the log next to this DLL (pvz_widescreen.log), replacing the previous one. */
void log_flush(void)
{
    char path[MAX_PATH + 32];
    DWORD n = GetModuleFileNameA(self_module, path, MAX_PATH), written;
    while (n && path[n - 1] != '\\') n--;
    lstrcpyA(path + n, "pvz_widescreen.log");
    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, log_text, log_len, &written, NULL);
    CloseHandle(f);
}

static char real_winmm_path[MAX_PATH + 16];

static FARPROC real_export(HMODULE real, int i)
{
    const char *name = ws_exports[i].name;
    return GetProcAddress(real, name ? name : (const char *)(ULONG_PTR)ws_exports[i].ordinal);
}

/*
 * Stand-ins for the driver calls that msacm32 can make while LoadLibrary(real winmm) is
 * still running (see ws_resolve). Each matches the real stdcall signature, so the stack
 * stays balanced; failing an ACM driver open only means that codec is skipped.
 */
static LPVOID WINAPI stub_open_driver(LPCWSTR driver, LPCWSTR section, LPARAM param)
{ (void)driver; (void)section; (void)param; return NULL; }
static LRESULT WINAPI stub_close_driver(HANDLE driver, LPARAM param1, LPARAM param2)
{ (void)driver; (void)param1; (void)param2; return 0; }
static LRESULT WINAPI stub_send_driver_message(HANDLE driver, UINT msg, LPARAM param1, LPARAM param2)
{ (void)driver; (void)msg; (void)param1; (void)param2; return 0; }
static LRESULT WINAPI stub_def_driver_proc(DWORD_PTR id, HANDLE driver, UINT msg, LPARAM param1, LPARAM param2)
{ (void)id; (void)driver; (void)msg; (void)param1; (void)param2; return 0; }

static void WINAPI stub_unresolved(void)
{
    log_add("ERROR: winmm export called before it could be resolved\r\n");
    log_flush();
    TerminateProcess(GetCurrentProcess(), 3);
}

/*
 * Slow path of every export stub in exports.S, taken while ws_real[index] is still NULL.
 * Proton's winmm imports msacm32, and msacm32's winmm imports bind to this proxy, so
 * msacm32's DllMain can call OpenDriver & co. before LoadLibrary(real winmm) returns
 * (when its driver cache is cold). The real module is already mapped at that point, so
 * resolve from it; a typed no-op is the last resort for those calls.
 */
void *WINAPI ws_resolve(unsigned index)
{
    if (!ws_real[index] && real_winmm_path[0]) {
        HMODULE real = GetModuleHandleA(real_winmm_path);
        if (real && real != self_module) ws_real[index] = real_export(real, index);
    }
    if (ws_real[index]) return (void *)ws_real[index];

    const char *name = ws_exports[index].name;
    if (name && !lstrcmpA(name, "OpenDriver")) return (void *)stub_open_driver;
    if (name && !lstrcmpA(name, "CloseDriver")) return (void *)stub_close_driver;
    if (name && !lstrcmpA(name, "SendDriverMessage")) return (void *)stub_send_driver_message;
    if (name && !lstrcmpA(name, "DefDriverProc")) return (void *)stub_def_driver_proc;
    return (void *)stub_unresolved;
}

/* Returns the number of exports the real winmm does not provide, or -1 if it did not load. */
static int load_real_winmm(void)
{
    UINT n = GetSystemDirectoryA(real_winmm_path, MAX_PATH);
    if (!n || n >= MAX_PATH) return -1;
    lstrcpyA(real_winmm_path + n, "\\winmm.dll");
    HMODULE real = LoadLibraryA(real_winmm_path);
    if (!real || real == self_module) return -1;
    int missing = 0;
    for (int i = 0; i < WS_EXPORT_COUNT; i++)
        if (!(ws_real[i] = real_export(real, i))) missing++;
    return missing;
}

static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned n)
{
    while (n--)
        if (*a++ != *b++) return 0;
    return 1;
}

static unsigned fnv1a32(const unsigned char *p, unsigned n)
{
    unsigned h = 0x811C9DC5u;
    while (n--) h = (h ^ *p++) * 0x01000193u;
    return h;
}

/*
 * Make sure this process is popcapgame1.exe, mapped at its preferred base, with a first
 * section that covers the hashed range and every patch site. Only then is it safe to
 * read (and later write) those addresses.
 */
static const char *check_game_image(void)
{
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return "could not read the process image name";
    const char *name = path + n;
    while (name > path && name[-1] != '\\' && name[-1] != '/') name--;
    if (lstrcmpiA(name, "popcapgame1.exe") != 0) return "not the game process";

    const unsigned char *base = (const unsigned char *)GetModuleHandleA(NULL);
    if ((ULONG_PTR)base != GAME_BASE) return "not the game image (unexpected base)";
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        dos->e_lfanew > 0x1000 - (LONG)sizeof(IMAGE_NT_HEADERS32) - (LONG)sizeof(IMAGE_SECTION_HEADER))
        return "not the game image (bad DOS header)";
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->FileHeader.NumberOfSections == 0 ||
        nt->FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32))
        return "not the game image (bad PE header)";

    const IMAGE_SECTION_HEADER *text = IMAGE_FIRST_SECTION(nt);
    unsigned text_end = GAME_BASE + text->VirtualAddress + ((text->Misc.VirtualSize + 0xFFFu) & ~0xFFFu);
    if (GAME_BASE + text->VirtualAddress != WS_TEXT_VA || text->Misc.VirtualSize < WS_TEXT_SIZE ||
        text_end - GAME_BASE > nt->OptionalHeader.SizeOfImage)
        return "not the game image (unexpected code section)";
    for (int i = 0; i < WS_PATCH_COUNT; i++)
        if (ws_patches[i].va < WS_TEXT_VA || ws_patches[i].va + ws_patches[i].len > text_end)
            return "patch outside the code section";
    return NULL;
}

static const char *apply_widescreen(void)
{
    char flag[8];
    /* The return value is the needed size, not a length, when the value does not fit. */
    DWORD flag_len = GetEnvironmentVariableA("PVZ_WIDESCREEN", flag, sizeof flag);
    if (flag_len > 0 && flag_len < sizeof flag && flag[0] == '0')
        return "disabled by PVZ_WIDESCREEN=0";
    const char *bad_image = check_game_image();
    if (bad_image) return bad_image;
    if (fnv1a32((const unsigned char *)WS_TEXT_VA, WS_TEXT_SIZE) != WS_TEXT_FNV1A)
        return "game code does not match PvZ GOTY 1.2.0.1096";

    unsigned lo = ws_patches[0].va, hi = lo;
    for (int i = 0; i < WS_PATCH_COUNT; i++) {
        if (!bytes_equal((const unsigned char *)ws_patches[i].va, ws_patches[i].old, ws_patches[i].len))
            return "patch site mismatch";
        if (ws_patches[i].va < lo) lo = ws_patches[i].va;
        if (ws_patches[i].va + ws_patches[i].len > hi) hi = ws_patches[i].va + ws_patches[i].len;
    }
    /* The code cave lies past the section's VirtualSize, in the mapped tail of its last
     * page. Use it only if that whole span is still zero padding in memory. */
    for (unsigned va = WS_TEXT_VA + WS_TEXT_SIZE; va < hi; va++)
        if (*(const unsigned char *)(ULONG_PTR)va) return "code cave is not zero padding";

    /* One protection change for the whole span, so a failure leaves the game untouched. */
    DWORD old_protect;
    if (!VirtualProtect((void *)(ULONG_PTR)lo, hi - lo, PAGE_EXECUTE_READWRITE, &old_protect))
        return "VirtualProtect failed (nothing patched)";
    for (int i = 0; i < WS_PATCH_COUNT; i++) {
        unsigned char *dst = (unsigned char *)(ULONG_PTR)ws_patches[i].va;
        for (unsigned j = 0; j < ws_patches[i].len; j++) dst[j] = ws_patches[i].new_[j];
    }
    VirtualProtect((void *)(ULONG_PTR)lo, hi - lo, old_protect, &old_protect);
    FlushInstructionCache(GetCurrentProcess(), (void *)(ULONG_PTR)lo, hi - lo);
    return NULL;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    self_module = instance;
    DisableThreadLibraryCalls(instance);

    log_add("pvz-widescreen: ");
    int missing = load_real_winmm();
    if (missing < 0) {
        log_add("ERROR: could not load the system winmm.dll\r\n");
        log_flush();
        return FALSE;
    }
    if (missing) {
        log_add("warning: system winmm lacks ");
        log_uint(missing);
        log_add(" forwarded exports; ");
    }
    const char *skipped = apply_widescreen();
    if (skipped) {
        log_add("not applied: ");
        log_add(skipped);
    } else {
        log_add("applied ");
        log_uint(WS_PATCH_COUNT);
        log_add(" patches, width ");
        log_uint(WS_WIDTH);
        const char *display_skipped = display_init(instance);
        if (display_skipped) {
            log_add("; display not applied: ");
            log_add(display_skipped);
        } else {
            log_add("; ");
            display_log_settings();
        }
    }
    log_add("\r\n");
    log_flush();
    return TRUE;
}
