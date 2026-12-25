// H4Mod VERSION.dll Proxy Loader
// Transparently forwards all Windows version.dll exports to the real system version.dll
// and loads H4Mod.dll from the game directory. Zero conflict with Heroes4GL (DDRAW.dll)
// and zero modification to h4mod.exe / heroes4.exe.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>

static HMODULE g_realVersion = nullptr;
static HMODULE g_h4Mod = nullptr;

// Function pointers for all 17 standard Windows version.dll exports
#define DECL_PROC(name) static FARPROC p_##name = nullptr;

DECL_PROC(GetFileVersionInfoA)
DECL_PROC(GetFileVersionInfoByHandle)
DECL_PROC(GetFileVersionInfoExA)
DECL_PROC(GetFileVersionInfoExW)
DECL_PROC(GetFileVersionInfoSizeA)
DECL_PROC(GetFileVersionInfoSizeExA)
DECL_PROC(GetFileVersionInfoSizeExW)
DECL_PROC(GetFileVersionInfoSizeW)
DECL_PROC(GetFileVersionInfoW)
DECL_PROC(VerFindFileA)
DECL_PROC(VerFindFileW)
DECL_PROC(VerInstallFileA)
DECL_PROC(VerInstallFileW)
DECL_PROC(VerLanguageNameA)
DECL_PROC(VerLanguageNameW)
DECL_PROC(VerQueryValueA)
DECL_PROC(VerQueryValueW)

static void EnsureRealVersionLoaded() {
    if (g_realVersion) return;
    char sysDir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryA(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 16) return;
    char dllPath[MAX_PATH] = {};
    wsprintfA(dllPath, "%s\\version.dll", sysDir);
    g_realVersion = LoadLibraryA(dllPath);
    if (!g_realVersion) return;

#define LOAD_PROC(name) p_##name = GetProcAddress(g_realVersion, #name);
    LOAD_PROC(GetFileVersionInfoA)
    LOAD_PROC(GetFileVersionInfoByHandle)
    LOAD_PROC(GetFileVersionInfoExA)
    LOAD_PROC(GetFileVersionInfoExW)
    LOAD_PROC(GetFileVersionInfoSizeA)
    LOAD_PROC(GetFileVersionInfoSizeExA)
    LOAD_PROC(GetFileVersionInfoSizeExW)
    LOAD_PROC(GetFileVersionInfoSizeW)
    LOAD_PROC(GetFileVersionInfoW)
    LOAD_PROC(VerFindFileA)
    LOAD_PROC(VerFindFileW)
    LOAD_PROC(VerInstallFileA)
    LOAD_PROC(VerInstallFileW)
    LOAD_PROC(VerLanguageNameA)
    LOAD_PROC(VerLanguageNameW)
    LOAD_PROC(VerQueryValueA)
    LOAD_PROC(VerQueryValueW)
#undef LOAD_PROC
}

// Naked jump thunks preserve exact stdcall stack & registers for every export
#define DEFINE_THUNK(name) \
    extern "C" __attribute__((naked)) void Proxy_##name() { \
        __asm__ __volatile__("jmp *%0" : : "m"(p_##name)); \
    }

DEFINE_THUNK(GetFileVersionInfoA)
DEFINE_THUNK(GetFileVersionInfoByHandle)
DEFINE_THUNK(GetFileVersionInfoExA)
DEFINE_THUNK(GetFileVersionInfoExW)
DEFINE_THUNK(GetFileVersionInfoSizeA)
DEFINE_THUNK(GetFileVersionInfoSizeExA)
DEFINE_THUNK(GetFileVersionInfoSizeExW)
DEFINE_THUNK(GetFileVersionInfoSizeW)
DEFINE_THUNK(GetFileVersionInfoW)
DEFINE_THUNK(VerFindFileA)
DEFINE_THUNK(VerFindFileW)
DEFINE_THUNK(VerInstallFileA)
DEFINE_THUNK(VerInstallFileW)
DEFINE_THUNK(VerLanguageNameA)
DEFINE_THUNK(VerLanguageNameW)
DEFINE_THUNK(VerQueryValueA)
DEFINE_THUNK(VerQueryValueW)

static void LoadH4Mod(HMODULE hSelf) {
    char modPath[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(hSelf, modPath, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        g_h4Mod = LoadLibraryA("H4Mod.dll");
        return;
    }
    // Replace filename with H4Mod.dll
    char* slash = nullptr;
    for (char* p = modPath; *p; ++p) {
        if (*p == '\\' || *p == '/') slash = p;
    }
    if (slash) {
        lstrcpynA(slash + 1, "H4Mod.dll", MAX_PATH - (int)(slash + 1 - modPath));
        g_h4Mod = LoadLibraryA(modPath);
    } else {
        g_h4Mod = LoadLibraryA("H4Mod.dll");
    }
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        EnsureRealVersionLoaded();
        LoadH4Mod(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (g_h4Mod) {
            FreeLibrary(g_h4Mod);
            g_h4Mod = nullptr;
        }
        if (g_realVersion) {
            FreeLibrary(g_realVersion);
            g_realVersion = nullptr;
        }
    }
    return TRUE;
}
