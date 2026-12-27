#include "h4mod_core.hpp"

namespace h4mod {

Config g_cfg{};
char g_baseDir[MAX_PATH] = {};
static char g_logPath[MAX_PATH] = {};
static char g_iniPath[MAX_PATH] = {};
static CRITICAL_SECTION g_logCs;
static bool g_logCsInit = false;

void InitPaths(HMODULE hMod) {
    if (!g_logCsInit) {
        InitializeCriticalSection(&g_logCs);
        g_logCsInit = true;
    }
    char path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(hMod, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        lstrcpynA(g_baseDir, ".", MAX_PATH);
    } else {
        char* slash = nullptr;
        for (char* p = path; *p; ++p) {
            if (*p == '\\' || *p == '/') slash = p;
        }
        if (slash) *slash = '\0';
        lstrcpynA(g_baseDir, path, MAX_PATH);
    }
    wsprintfA(g_logPath, "%s\\H4Mod.log", g_baseDir);
    wsprintfA(g_iniPath, "%s\\H4Mod.ini", g_baseDir);
}

void Log(const char* fmt, ...) {
    if (!g_cfg.debugLog || g_logPath[0] == '\0') return;
    if (!g_logCsInit) return;
    EnterCriticalSection(&g_logCs);
    FILE* f = fopen(g_logPath, "ab");
    if (f) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fprintf(f, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fprintf(f, "\r\n");
        fclose(f);
    }
    LeaveCriticalSection(&g_logCs);
}

static bool FileExistsA(const char* p) {
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void WriteDefaultIni() {
    FILE* f = fopen(g_iniPath, "wb");
    if (!f) return;
    const char* text =
        "; H4Mod v1.3 Configuration (Heroes of Might and Magic IV / Equilibris 3.51)\r\n"
        "; Place VERSION.dll, H4Mod.dll, and H4Mod.ini in the game folder next to h4mod.exe / heroes4.exe.\r\n"
        "\r\n"
        "[General]\r\n"
        "Enabled=1\r\n"
        "; Language=en or ru (requires data\\h4rus.h4r for Complete 3.0 or data\\h4rus_eq.h4r for Equilibris 3.51)\r\n"
        "Language=en\r\n"
#if H4MOD_DEFAULT_DEBUG_LOG
        "DebugLog=1\r\n"
#else
        "DebugLog=0\r\n"
#endif
        "\r\n"
        "[Combat]\r\n"
        "; AlwaysQuickCombat=0: When 0 (default), Quick Combat preview runs only when HoMM 4's in-game\r\n"
        "; \"Quick Combat\" option is enabled OR when you click \"Use Quick Combat\" on fleeing enemies.\r\n"
        "; Set to 1 to force Quick Combat preview on every Human vs AI battle.\r\n"
        "AlwaysQuickCombat=0\r\n"
        "\r\n"
        "; QuickCombatViaAutoCombat=0: Optional! When 1, Quick Combat runs via the real tactical battlefield\r\n"
        "; in turbo Auto-Combat mode (with real grid, spells, and BetterCombatAI), then lets you [OK] Accept\r\n"
        "; or [X] Fight Manually with zero losses/mana spent.\r\n"
        "QuickCombatViaAutoCombat=0\r\n"
        "\r\n"
        "; RetryCombat=1: Adds the native clickable red [X] button (and Esc) on the Quick Combat\r\n"
        "; results dialog to reject the losses and play the battle manually.\r\n"
        "RetryCombat=1\r\n"
        "\r\n"
        "; AlwaysShowXp=1: Always shows earned XP on the Battle Results dialog, including per-hero\r\n"
        "; split (\"Hero1 - X\", \"Hero2 - Y\") in Quick Combat and after retreats/surrenders in Equilibris.\r\n"
        "AlwaysShowXp=1\r\n"
        "\r\n"
        "; FixQuickCombatMechanics=1: Fixes HoMM 4's Quick Combat formulas:\r\n"
        ";   - Fixes 3DO's Tactics Defense bug (vanilla divided your own attack by your own defense!)\r\n"
        ";   - Adds Tactics Speed/Initiative & Combat Movement bonuses (with Equilibris scaling)\r\n"
        ";   - Adds Leadership / Morale Initiative & combat effectiveness bonuses\r\n"
        ";   - Protects fragile caster heroes in the back row behind alive frontline creatures\r\n"
        "FixQuickCombatMechanics=1\r\n"
        "\r\n"
        "; QuickCombatNoMana=0: Set to 1 if you want Quick Combat NOT to spend human hero mana.\r\n"
        "QuickCombatNoMana=0\r\n"
        "\r\n"
        "[EquilibrisUI]\r\n"
        "; EquiMenuButtons=1: Adds localized Necromancy & Summoning items directly into the native\r\n"
        "; Adventure Screen \"Game Menu\" popup (Equilibris 3.51 Alt+E menus) when a hero is selected.\r\n"
        "EquiMenuButtons=1\r\n"
        "\r\n"
        "; ShowQuantityRanges=1: Appends exact numeric ranges to vague creature counts in EN & RU:\r\n"
        "; Few (1-4), Several (5-9), Band (10-19), Dozens (20-49), Scores (50-99), Company (100-249),\r\n"
        "; Hundreds (250-499), Host (500-999), Legion (1000-2499), Thousands (2500+).\r\n"
        "ShowQuantityRanges=1\r\n"
        "\r\n"
        "[Audio]\r\n"
        "; FixSoundOverlap=1: Prevents identical sound effects (e.g. High Morale on 7 stacks at battle start)\r\n"
        "; from playing simultaneously on top of each other and causing loud audio clipping.\r\n"
        "FixSoundOverlap=1\r\n"
        "\r\n"
        "[LevelUp]\r\n"
        "; SkillChoiceMode: 0 = Standard (3 skills, vanilla), 1 = Extended (6 skills), 2 = All Skills\r\n"
        "; All modes strictly respect map-disabled skills, the 5-branch limit, and skill prerequisites.\r\n"
        "SkillChoiceMode=0\r\n"
        "\r\n"
        "[AI]\r\n"
        "; BetterCombatAI=1 (SEPARATE MODULE - ai_combat.cpp): Fast 1-ply tactical combat evaluator:\r\n"
        ";   - Prioritizes enemy Tacticians, Mages with mana, and dangerous ranged stacks\r\n"
        ";   - Strongly values Mass Buffs/Debuffs & high-impact CC/Summons; suppresses wasteful casts on 1-unit fodder\r\n"
        ";   - Keeps fragile AI Mage heroes in the back row while allied frontline creatures are alive\r\n"
        "BetterCombatAI=1\r\n"
        "\r\n"
        "; ApplyCombatAiToAutoCombat=0: Set to 1 to also apply BetterCombatAI to Human Auto-Combat.\r\n"
        "ApplyCombatAiToAutoCombat=0\r\n"
        "\r\n"
        "; BetterAdventureAI=1 (SEPARATE MODULE - ai_adventure.cpp): Adventure map army management:\r\n"
        ";   - Fixes 3DO's vanilla Leadership bug in ArmyHeroMult & adds Mage + Tactician/Mage combo synergy\r\n"
        ";   - Adds Lanchester concentration scoring so AI consolidates armies instead of weird splitting\r\n"
        "BetterAdventureAI=1\r\n"
        "\r\n"
        "; MaxAiHeroesPerArmy=3: Max heroes AI consolidates into one strike army (vanilla=2, range 2..4).\r\n"
        "MaxAiHeroesPerArmy=3\r\n";
    fwrite(text, 1, strlen(text), f);
    fclose(f);
}

void LoadConfig() {
    if (!FileExistsA(g_iniPath)) {
        WriteDefaultIni();
    }
    g_cfg.enabled           = GetPrivateProfileIntA("General", "Enabled", 1, g_iniPath) != 0;
    {
        char langBuf[16] = {};
        GetPrivateProfileStringA("General", "Language", "en", langBuf, sizeof(langBuf), g_iniPath);
        g_cfg.russianLanguage = (langBuf[0] == 'r' || langBuf[0] == 'R');
    }
    g_cfg.debugLog          = GetPrivateProfileIntA("General", "DebugLog", H4MOD_DEFAULT_DEBUG_LOG, g_iniPath) != 0;
    if (g_cfg.debugLog && g_logPath[0] != '\0') {
        FILE* f = fopen(g_logPath, "wb");
        if (f) fclose(f);
    }
    g_cfg.smartQuickCombat  = GetPrivateProfileIntA("Combat", "SmartQuickCombat", 1, g_iniPath) != 0;
    g_cfg.alwaysQuickCombat = GetPrivateProfileIntA("Combat", "AlwaysQuickCombat", 0, g_iniPath) != 0;
    g_cfg.quickCombatViaAutoCombat = GetPrivateProfileIntA("Combat", "QuickCombatViaAutoCombat", 0, g_iniPath) != 0;
    g_cfg.retryCombat       = GetPrivateProfileIntA("Combat", "RetryCombat", 1, g_iniPath) != 0;
    g_cfg.retryManualCombat = GetPrivateProfileIntA("Combat", "RetryManualCombat", 1, g_iniPath) != 0;
    g_cfg.alwaysShowXp            = GetPrivateProfileIntA("Combat", "AlwaysShowXp", 1, g_iniPath) != 0;
    g_cfg.fixQuickCombatMechanics = GetPrivateProfileIntA("Combat", "FixQuickCombatMechanics", 1, g_iniPath) != 0;
    g_cfg.quickCombatNoMana       = GetPrivateProfileIntA("Combat", "QuickCombatNoMana", 0, g_iniPath) != 0;
    g_cfg.autoCombatNoMana  = GetPrivateProfileIntA("Combat", "AutoCombatNoMana", 0, g_iniPath) != 0;
    g_cfg.quickFinishKey    = GetPrivateProfileIntA("Combat", "QuickFinishKey", 1, g_iniPath) != 0;
    g_cfg.turboCombatSpeed  = GetPrivateProfileIntA("Combat", "TurboCombatSpeed", 24000, g_iniPath);
    if (g_cfg.turboCombatSpeed < 300) g_cfg.turboCombatSpeed = 300;
    if (g_cfg.turboCombatSpeed > 60000) g_cfg.turboCombatSpeed = 60000;
    g_cfg.equiMenuButtons   = GetPrivateProfileIntA("EquilibrisUI", "EquiMenuButtons", 1, g_iniPath) != 0;
    g_cfg.showQuantityRanges= GetPrivateProfileIntA("EquilibrisUI", "ShowQuantityRanges", 1, g_iniPath) != 0;
    g_cfg.fixSoundOverlap   = GetPrivateProfileIntA("Audio", "FixSoundOverlap", 1, g_iniPath) != 0;
    g_cfg.skillChoiceMode   = GetPrivateProfileIntA("LevelUp", "SkillChoiceMode", 0, g_iniPath);
    if (g_cfg.skillChoiceMode < 0 || g_cfg.skillChoiceMode > 2) g_cfg.skillChoiceMode = 0;
    g_cfg.equiButtonX       = GetPrivateProfileIntA("EquilibrisUI", "EquiButtonX", 12, g_iniPath);
    g_cfg.equiButtonY       = GetPrivateProfileIntA("EquilibrisUI", "EquiButtonY", 12, g_iniPath);
    g_cfg.betterCombatAi            = GetPrivateProfileIntA("AI", "BetterCombatAI", 1, g_iniPath) != 0;
    g_cfg.applyCombatAiToAutoCombat = GetPrivateProfileIntA("AI", "ApplyCombatAiToAutoCombat", 0, g_iniPath) != 0;
    g_cfg.betterAdventureAi         = GetPrivateProfileIntA("AI", "BetterAdventureAI", 1, g_iniPath) != 0;
    g_cfg.maxAiHeroesPerArmy        = GetPrivateProfileIntA("AI", "MaxAiHeroesPerArmy", 3, g_iniPath);
    if (g_cfg.maxAiHeroesPerArmy < 2) g_cfg.maxAiHeroesPerArmy = 2;
    if (g_cfg.maxAiHeroesPerArmy > 4) g_cfg.maxAiHeroesPerArmy = 4;
}

void SaveConfig() {
    auto writeBool = [](const char* sec, const char* key, bool v) {
        WritePrivateProfileStringA(sec, key, v ? "1" : "0", g_iniPath);
    };
    auto writeInt = [](const char* sec, const char* key, int v) {
        char buf[32];
        wsprintfA(buf, "%d", v);
        WritePrivateProfileStringA(sec, key, buf, g_iniPath);
    };

    WritePrivateProfileStringA("General", "Language", g_cfg.russianLanguage ? "ru" : "en", g_iniPath);
    writeBool("Combat", "AlwaysQuickCombat", g_cfg.alwaysQuickCombat);
    writeBool("Combat", "QuickCombatViaAutoCombat", g_cfg.quickCombatViaAutoCombat);
    writeBool("Combat", "RetryCombat", g_cfg.retryCombat);
    writeBool("Combat", "AlwaysShowXp", g_cfg.alwaysShowXp);
    writeBool("Combat", "FixQuickCombatMechanics", g_cfg.fixQuickCombatMechanics);
    writeBool("Combat", "QuickCombatNoMana", g_cfg.quickCombatNoMana);
    writeBool("EquilibrisUI", "EquiMenuButtons", g_cfg.equiMenuButtons);
    writeBool("EquilibrisUI", "ShowQuantityRanges", g_cfg.showQuantityRanges);
    writeBool("Audio", "FixSoundOverlap", g_cfg.fixSoundOverlap);
    writeInt ("LevelUp", "SkillChoiceMode", g_cfg.skillChoiceMode);
    writeBool("AI", "BetterCombatAI", g_cfg.betterCombatAi);
    writeBool("AI", "ApplyCombatAiToAutoCombat", g_cfg.applyCombatAiToAutoCombat);
    writeBool("AI", "BetterAdventureAI", g_cfg.betterAdventureAi);
    writeInt ("AI", "MaxAiHeroesPerArmy", g_cfg.maxAiHeroesPerArmy);
}

bool CheckBytes(uintptr_t addr, const uint8_t* expected, size_t len) {
    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(addr);
    for (size_t i = 0; i < len; ++i) {
        if (ptr[i] != expected[i]) return false;
    }
    return true;
}

bool WriteBytes(uintptr_t addr, const void* data, size_t len) {
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("ERROR: VirtualProtect failed at 0x%08X (err=%lu)", (uint32_t)addr, GetLastError());
        return false;
    }
    memcpy(reinterpret_cast<void*>(addr), data, len);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(addr), len);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &dummy);
    return true;
}

bool PatchCall(uintptr_t site, void* target) {
    uint8_t buf[5];
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (site + 5));
    buf[0] = 0xE8;
    memcpy(buf + 1, &rel, 4);
    return WriteBytes(site, buf, 5);
}

bool PatchJmp(uintptr_t site, void* target, size_t patchLen) {
    if (patchLen < 5 || patchLen > 32) return false;
    uint8_t buf[32];
    memset(buf, 0x90, patchLen);
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (site + 5));
    buf[0] = 0xE9;
    memcpy(buf + 1, &rel, 4);
    return WriteBytes(site, buf, patchLen);
}

bool PatchNops(uintptr_t site, size_t len) {
    if (len == 0 || len > 32) return false;
    uint8_t buf[32];
    memset(buf, 0x90, len);
    return WriteBytes(site, buf, len);
}

static int g_isEquiExeCached = -1;

static bool IsEquilibrisExe() {
    if (g_isEquiExeCached < 0) {
        static const char kEquiStr[] = "data\\new_mod.h4r";
        g_isEquiExeCached = CheckBytes(0x0096F41B, reinterpret_cast<const uint8_t*>(kEquiStr), sizeof(kEquiStr)) ? 1 : 0;
    }
    return g_isEquiExeCached != 0;
}

static bool GetRussianPackRelPath(char* outRel, size_t outCap) {
    char fullPath[MAX_PATH] = {};
    if (IsEquilibrisExe()) {
        snprintf(fullPath, sizeof(fullPath), "%s\\data\\h4rus_eq.h4r", g_baseDir);
        if (FileExistsA(fullPath)) {
            snprintf(outRel, outCap, "data\\h4rus_eq.h4r");
            return true;
        }
        snprintf(fullPath, sizeof(fullPath), "%s\\data\\h4rus.h4r", g_baseDir);
        if (FileExistsA(fullPath)) {
            snprintf(outRel, outCap, "data\\h4rus.h4r");
            return true;
        }
        return false;
    } else {
        snprintf(fullPath, sizeof(fullPath), "%s\\data\\h4rus.h4r", g_baseDir);
        if (FileExistsA(fullPath)) {
            snprintf(outRel, outCap, "data/h4rus.h4r");
            return true;
        }
        return false;
    }
}

bool IsRussianPackAvailable() {
    char rel[32] = {};
    return GetRussianPackRelPath(rel, sizeof(rel));
}

void InstallLanguageRedirect() {
    if (!g_cfg.russianLanguage) {
        Log("Language: EN (default; H4Rus pack available=%d).", (int)IsRussianPackAvailable());
        return;
    }

    char rel[32] = {};
    if (!GetRussianPackRelPath(rel, sizeof(rel))) {
        Log("WARN: Language=ru requested, but data\\h4rus_eq.h4r / data\\h4rus.h4r not found -> staying EN.");
        return;
    }

    if (IsEquilibrisExe()) {
        // 0x0096F41B holds "data\new_mod.h4r\0\0\0\0" (20 bytes available; "data\h4rus_eq.h4r\0" is 18 bytes!)
        char buf[18] = {};
        strncpy(buf, rel, sizeof(buf) - 1);
        if (WriteBytes(0x0096F41B, buf, strlen(buf) + 1)) {
            Log("Language: RU active (Equilibris 3.51 -> redirected 0x0096F41B to '%s').", buf);
        }
    } else {
        // 0x00A6F774 holds "data/new.h4r\0\0\0\0" (16 bytes available; "data/h4rus.h4r\0" is 15 bytes!)
        static const char kCompStr[] = "data/new.h4r";
        if (CheckBytes(0x00A6F774, reinterpret_cast<const uint8_t*>(kCompStr), sizeof(kCompStr))) {
            char buf[16] = {};
            strncpy(buf, rel, sizeof(buf) - 1);
            if (WriteBytes(0x00A6F774, buf, strlen(buf) + 1)) {
                Log("Language: RU active (Complete 3.0 -> redirected 0x00A6F774 to '%s').", buf);
            }
        }
    }
}

} // namespace h4mod
