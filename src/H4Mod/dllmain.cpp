#include "h4mod_core.hpp"

namespace h4mod {
    bool InstallCombatHooks();
    bool InstallQuickCombatMechanicsHooks();
    bool InstallEquilibrisUiHooks();
    bool InstallCombatAiHooks();
    bool InstallAdventureAiHooks();
    bool InstallSkillTreeHooks();
    bool InstallPanelMenuHook();
}

static bool IsTargetGameProcess() {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    // Lowercase basename check (avoid hooking map editor if placed in same folder)
    const char* base = exePath;
    for (const char* p = exePath; *p; ++p) {
        if (*p == '\\' || *p == '/') base = p + 1;
    }
    char lower[MAX_PATH] = {};
    for (int i = 0; base[i] && i < MAX_PATH - 1; ++i) {
        char c = base[i];
        lower[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    h4mod::Log("Attached to process: %s", lower);
    if (strstr(lower, "editor") != nullptr) {
        h4mod::Log("Map Editor detected -> H4Mod stays inactive.");
        return false;
    }
    return true;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        h4mod::InitPaths(hinstDLL);
        h4mod::LoadConfig();
        h4mod::Log("========================================");
        h4mod::Log("H4Mod v1.3 starting up (baseDir=%s)", h4mod::g_baseDir);

        if (!h4mod::g_cfg.enabled) {
            h4mod::Log("H4Mod disabled via H4Mod.ini (Enabled=0).");
            return TRUE;
        }
        if (!IsTargetGameProcess()) {
            return TRUE;
        }

        h4mod::InstallLanguageRedirect();
        h4mod::InstallCombatHooks();
        h4mod::InstallQuickCombatMechanicsHooks();
        h4mod::InstallEquilibrisUiHooks();
        h4mod::InstallCombatAiHooks();
        h4mod::InstallAdventureAiHooks();
        h4mod::InstallSkillTreeHooks();
        h4mod::InstallPanelMenuHook();
        h4mod::Log("H4Mod v1.3 initialization complete.");
    }
    return TRUE;
}
