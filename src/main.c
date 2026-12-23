/* DINPUT8.dll stand-in: passes DirectInput through and starts the copy of zemod that matches ze.exe.
 * No C runtime is used, so a 64-bit-only MinGW can build this 32-bit DLL. */
#include <windows.h>

typedef HRESULT (WINAPI *DI8Create)(HINSTANCE, DWORD, const void *, void **, void *);
typedef struct { DWORD stamp; void (*init)(HINSTANCE); void (*input)(void *); } Build;

#define BUILD(v) void zemod_init_##v(HINSTANCE); void zemod_input_##v(void *);
BUILD(121) BUILD(122)
static const Build g_builds[] = {
    { 0x418609a1, zemod_init_121, zemod_input_121 }, /* version 1.21, November 2004 */
    { 0x41ca97bd, zemod_init_122, zemod_input_122 }, /* version 1.22, December 2004 */
};
static const Build *g_build;

static void unknown(HINSTANCE self, DWORD stamp)
{
    char p[MAX_PATH], s[200]; int i = GetModuleFileNameA(self, p, MAX_PATH); HANDLE f; DWORD n;
    while (i > 0 && p[i - 1] != '\\') i--;
    lstrcpynA(p + i, "zemod.log", MAX_PATH - i);
    f = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    n = wsprintfA(s, "This version of ze.exe (%x) is not supported; the mod is switched off.\r\n", stamp);
    WriteFile(f, s, n, &n, NULL); CloseHandle(f);
}

static void start(HINSTANCE self)
{
    BYTE *exe = (BYTE *)GetModuleHandleA(NULL); DWORD stamp = *(DWORD *)(exe + *(int *)(exe + 0x3c) + 8); char p[MAX_PATH]; int i;
    i = GetModuleFileNameA(NULL, p, MAX_PATH);
    while (i > 0 && p[i - 1] != '\\') i--;
    if (lstrcmpiA(p + i, "ze.exe")) return; /* launcher or settings tool */
    for (i = 0; i < (int)(sizeof g_builds / sizeof *g_builds); i++)
        if (g_builds[i].stamp == stamp && exe == (BYTE *)0x400000) g_build = &g_builds[i];
    if (g_build) g_build->init(self); else unknown(self, stamp);
}

HRESULT WINAPI DirectInput8Create_(HINSTANCE inst, DWORD ver, const void *iid, void **out, void *outer)
{
    static DI8Create real; HRESULT hr;
    if (!real) {
        char p[MAX_PATH]; HMODULE m;
        GetSystemDirectoryA(p, MAX_PATH); lstrcatA(p, "\\dinput8.dll");
        m = LoadLibraryA(p);
        if (m) real = (DI8Create)GetProcAddress(m, "DirectInput8Create");
        if (!real) return E_FAIL;
    }
    hr = real(inst, ver, iid, out, outer);
    if (SUCCEEDED(hr) && out && *out && g_build) g_build->input(*out);
    return hr;
}

BOOL WINAPI DllMain_(HINSTANCE inst, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) start(inst);
    return TRUE;
}
