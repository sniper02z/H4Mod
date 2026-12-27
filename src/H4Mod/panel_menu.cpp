#include "h4mod_core.hpp"
#include <cwctype>

namespace h4mod {

// ============================================================================
// H4Mod v1.3 - Heroes4GL Top Panel "Mods" Menu Integration (panel_menu.cpp)
//
// Injects live, localized H4Mod checkboxes directly into the Heroes4GL
// top menu bar -> "Mods" ("Моды") menu without modifying DDRAW.dll.
// All toggles take effect IMMEDIATELY without restarting the game and
// automatically persist to H4Mod.ini!
// ============================================================================

namespace {

constexpr UINT WM_H4MOD_SYNC_MENU = WM_APP + 0x44;

// Command IDs well outside Heroes4GL's range (40000..40500) and game IDs
constexpr UINT IDM_H4MOD_BASE               = 0xD400;
constexpr UINT IDM_H4MOD_COMBAT_AI          = 0xD401;
constexpr UINT IDM_H4MOD_COMBAT_AI_AUTO     = 0xD402;
constexpr UINT IDM_H4MOD_ADVENTURE_AI       = 0xD403;
constexpr UINT IDM_H4MOD_HERO_CAP_2         = 0xD404;
constexpr UINT IDM_H4MOD_HERO_CAP_3         = 0xD405;
constexpr UINT IDM_H4MOD_HERO_CAP_4         = 0xD406;
constexpr UINT IDM_H4MOD_ALWAYS_QC          = 0xD407;
constexpr UINT IDM_H4MOD_RETRY_COMBAT       = 0xD408;
constexpr UINT IDM_H4MOD_QC_MECHANICS       = 0xD409;
constexpr UINT IDM_H4MOD_QC_NO_MANA         = 0xD40A;
constexpr UINT IDM_H4MOD_ALWAYS_XP          = 0xD40B;
constexpr UINT IDM_H4MOD_EQUI_MENU          = 0xD40C;
constexpr UINT IDM_H4MOD_QC_VIA_AUTO        = 0xD40D;
constexpr UINT IDM_H4MOD_FIX_SFX_OVERLAP    = 0xD40E;
constexpr UINT IDM_H4MOD_LANG_EN            = 0xD40F;
constexpr UINT IDM_H4MOD_LANG_RU            = 0xD410;
constexpr UINT IDM_H4MOD_QTY_RANGES         = 0xD411;
constexpr UINT IDM_H4MOD_SKILL_STD          = 0xD412;
constexpr UINT IDM_H4MOD_SKILL_EXT6         = 0xD413;
constexpr UINT IDM_H4MOD_SKILL_TREE         = 0xD414;
constexpr UINT IDM_H4MOD_LAST               = 0xD418;

static HWND    g_targetHwnd    = nullptr;
static WNDPROC g_origWndProc   = nullptr;
static bool    g_isUnicodeWnd  = false;
static bool    g_loggedInject  = false;

static bool ContainsCaseInsensitiveW(const wchar_t* hay, const wchar_t* needle) {
    if (!hay || !needle || !*needle) return false;
    for (const wchar_t* p = hay; *p; ++p) {
        const wchar_t* a = p;
        const wchar_t* b = needle;
        while (*a && *b) {
            wchar_t ca = *a;
            if (ca == L'&') { ++a; continue; }
            if (towlower(ca) != towlower(*b)) break;
            ++a; ++b;
        }
        if (*b == 0) return true;
    }
    return false;
}

static bool HasCyrillic(const wchar_t* s) {
    if (!s) return false;
    for (; *s; ++s) {
        if (*s >= 0x0400 && *s <= 0x04FF) return true;
    }
    return false;
}

// Locate the "Mods" ("Моды" / "Моди") submenu in the top-level window menu bar
static HMENU FindModsSubmenu(HMENU hMainMenu, bool* outIsRussian) {
    if (outIsRussian) *outIsRussian = false;
    if (!hMainMenu || !IsMenu(hMainMenu)) return nullptr;

    int count = GetMenuItemCount(hMainMenu);
    if (count < 4) return nullptr;

    int modsIdx = -1;
    bool isRu = false;
    for (int i = 0; i < count; ++i) {
        wchar_t buf[64] = {};
        if (GetMenuStringW(hMainMenu, i, buf, 64, MF_BYPOSITION) > 0) {
            if (HasCyrillic(buf)) isRu = true;
            if (ContainsCaseInsensitiveW(buf, L"mod") || ContainsCaseInsensitiveW(buf, L"мод")) {
                modsIdx = i;
                break;
            }
        }
    }

    // Fallback: Heroes4GL menu order is [File], Display, Image, Options, Mods, Help
    if (modsIdx < 0 && count >= 5) {
        modsIdx = count - 2;
    }
    if (modsIdx < 0) return nullptr;

    if (outIsRussian) *outIsRussian = isRu;
    return GetSubMenu(hMainMenu, modsIdx);
}

static void SyncMenuCheckmarks(HMENU hMods) {
    if (!hMods || !IsMenu(hMods)) return;

    auto setChk = [&](UINT id, bool on) {
        CheckMenuItem(hMods, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
    };

    setChk(IDM_H4MOD_COMBAT_AI,      g_cfg.betterCombatAi);
    setChk(IDM_H4MOD_COMBAT_AI_AUTO, g_cfg.applyCombatAiToAutoCombat);
    setChk(IDM_H4MOD_ADVENTURE_AI,   g_cfg.betterAdventureAi);
    setChk(IDM_H4MOD_ALWAYS_QC,      g_cfg.alwaysQuickCombat);
    setChk(IDM_H4MOD_QC_VIA_AUTO,    g_cfg.quickCombatViaAutoCombat);
    setChk(IDM_H4MOD_RETRY_COMBAT,   g_cfg.retryCombat);
    setChk(IDM_H4MOD_QC_MECHANICS,   g_cfg.fixQuickCombatMechanics);
    setChk(IDM_H4MOD_QC_NO_MANA,     g_cfg.quickCombatNoMana);
    setChk(IDM_H4MOD_ALWAYS_XP,      g_cfg.alwaysShowXp);
    setChk(IDM_H4MOD_EQUI_MENU,      g_cfg.equiMenuButtons);
    setChk(IDM_H4MOD_QTY_RANGES,     g_cfg.showQuantityRanges);
    setChk(IDM_H4MOD_FIX_SFX_OVERLAP,g_cfg.fixSoundOverlap);

    EnableMenuItem(hMods, IDM_H4MOD_COMBAT_AI_AUTO,
        MF_BYCOMMAND | (g_cfg.betterCombatAi ? MF_ENABLED : MF_GRAYED));

    UINT capId = IDM_H4MOD_HERO_CAP_3;
    if (g_cfg.maxAiHeroesPerArmy <= 2) capId = IDM_H4MOD_HERO_CAP_2;
    else if (g_cfg.maxAiHeroesPerArmy >= 4) capId = IDM_H4MOD_HERO_CAP_4;
    CheckMenuRadioItem(hMods, IDM_H4MOD_HERO_CAP_2, IDM_H4MOD_HERO_CAP_4, capId, MF_BYCOMMAND);

    bool rusAvail = IsRussianPackAvailable();
    EnableMenuItem(hMods, IDM_H4MOD_LANG_RU, MF_BYCOMMAND | (rusAvail ? MF_ENABLED : MF_GRAYED));
    UINT langId = (g_cfg.russianLanguage && rusAvail) ? IDM_H4MOD_LANG_RU : IDM_H4MOD_LANG_EN;
    CheckMenuRadioItem(hMods, IDM_H4MOD_LANG_EN, IDM_H4MOD_LANG_RU, langId, MF_BYCOMMAND);

    UINT skId = IDM_H4MOD_SKILL_STD;
    if (g_cfg.skillChoiceMode == 1) skId = IDM_H4MOD_SKILL_EXT6;
    else if (g_cfg.skillChoiceMode == 2) skId = IDM_H4MOD_SKILL_TREE;
    CheckMenuRadioItem(hMods, IDM_H4MOD_SKILL_STD, IDM_H4MOD_SKILL_TREE, skId, MF_BYCOMMAND);
}

static void EnsureH4ModItemsInMenu(HWND hwnd) {
    HMENU hMain = GetMenu(hwnd);
    if (!hMain || !IsMenu(hMain)) return;

    bool ru = false;
    HMENU hMods = FindModsSubmenu(hMain, &ru);
    if (!hMods || !IsMenu(hMods)) return;
    if (g_cfg.russianLanguage) ru = true;

    // Already injected into this HMENU instance? Just sync checkmarks!
    if (GetMenuState(hMods, IDM_H4MOD_COMBAT_AI, MF_BYCOMMAND) != static_cast<UINT>(-1)) {
        SyncMenuCheckmarks(hMods);
        return;
    }

    // Add separator if Mods menu already has items
    if (GetMenuItemCount(hMods) > 0) {
        AppendMenuW(hMods, MF_SEPARATOR, 0, nullptr);
    }

    // 1. Direct 1-click AI toggles inside "Mods"
    AppendMenuW(hMods, MF_STRING, IDM_H4MOD_COMBAT_AI,
        ru ? L"H4Mod: Умный боевой ИИ (заклинания и фокус)"
           : L"H4Mod: Better Combat AI (Smart Spells & Focus)");
    AppendMenuW(hMods, MF_STRING, IDM_H4MOD_COMBAT_AI_AUTO,
        ru ? L"H4Mod: Боевой ИИ также для автобоя игрока"
           : L"H4Mod: Apply Combat AI to Auto-Combat");
    AppendMenuW(hMods, MF_STRING, IDM_H4MOD_ADVENTURE_AI,
        ru ? L"H4Mod: Умный ИИ на карте (без дробления армий)"
           : L"H4Mod: Better Adventure AI (Anti-Split & Synergy)");

    // 2. Max AI Heroes per Army submenu
    HMENU hCapSub = CreatePopupMenu();
    if (hCapSub) {
        AppendMenuW(hCapSub, MF_STRING, IDM_H4MOD_HERO_CAP_2,
            ru ? L"2 героя (оригинал)" : L"2 Heroes (Vanilla)");
        AppendMenuW(hCapSub, MF_STRING, IDM_H4MOD_HERO_CAP_3,
            ru ? L"3 героя (рекомендуется)" : L"3 Heroes (Recommended)");
        AppendMenuW(hCapSub, MF_STRING, IDM_H4MOD_HERO_CAP_4,
            ru ? L"4 героя" : L"4 Heroes");
        AppendMenuW(hMods, MF_POPUP, reinterpret_cast<UINT_PTR>(hCapSub),
            ru ? L"H4Mod: Макс. героев ИИ в одной армии"
               : L"H4Mod: Max AI Heroes per Army");
    }

    // 3. Compact submenu for Quick Combat, XP & Equilibris UI toggles
    HMENU hQcSub = CreatePopupMenu();
    if (hQcSub) {
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_QC_VIA_AUTO,
            ru ? L"Симулировать быстрый бой через Автобой (точнее, с умным ИИ)"
               : L"Simulate Quick Combat via Auto-Combat (Slower, Smarter)");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_ALWAYS_QC,
            ru ? L"Всегда показывать предпросмотр быстрого боя (на каждом бою)"
               : L"Force Quick Combat Preview on Every Battle");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_RETRY_COMBAT,
            ru ? L"Кнопка [X] «Сразиться вручную» в итогах боя"
               : L"Retry / Fight Manually [X] Button");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_QC_MECHANICS,
            ru ? L"Точный расчёт 1D быстрого боя (Тактика / Лидерство / Маги)"
               : L"Accurate 1D Quick Combat Mechanics (Tactics / Leadership / Mages)");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_QC_NO_MANA,
            ru ? L"1D быстрый бой: беречь ману героев игрока"
               : L"1D Quick Combat: Conserve Human Hero Mana");
        AppendMenuW(hQcSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_ALWAYS_XP,
            ru ? L"Всегда показывать опыт по героям"
               : L"Always Show Per-Hero XP");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_EQUI_MENU,
            ru ? L"Equilibris: Некромантия и Призыв в Game Menu"
               : L"Equilibris: Necromancy & Summoning in Game Menu");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_QTY_RANGES,
            ru ? L"Показывать числа в численности войск (1-4, 5-9...)"
               : L"Show Exact Quantity Ranges (1-4, 5-9, 10-19...)");
        AppendMenuW(hQcSub, MF_STRING, IDM_H4MOD_FIX_SFX_OVERLAP,
            ru ? L"Убрать наложение громких одинаковых звуков (мораль и т.п.)"
               : L"Fix Loud Overlapping Sounds (Morale / Mass Spells)");
        AppendMenuW(hMods, MF_POPUP, reinterpret_cast<UINT_PTR>(hQcSub),
            ru ? L"H4Mod: Быстрый бой и интерфейс"
               : L"H4Mod: Quick Combat && UI");
    }

    // 3b. Level-Up Skill Choice mode submenu (Standard 3 / Extended 6 / All Branches Tree)
    HMENU hSkillSub = CreatePopupMenu();
    if (hSkillSub) {
        AppendMenuW(hSkillSub, MF_STRING, IDM_H4MOD_SKILL_STD,
            ru ? L"Стандарт (3 случайных навыка)" : L"Standard (3 Random Skills)");
        AppendMenuW(hSkillSub, MF_STRING, IDM_H4MOD_SKILL_EXT6,
            ru ? L"Расширенный (6 навыков)" : L"Extended (6 Skills)");
        AppendMenuW(hSkillSub, MF_STRING, IDM_H4MOD_SKILL_TREE,
            ru ? L"Все навыки" : L"All Skills");
        AppendMenuW(hMods, MF_POPUP, reinterpret_cast<UINT_PTR>(hSkillSub),
            ru ? L"H4Mod: Выбор навыков при повышении"
               : L"H4Mod: Level-Up Skill Choice");
    }

    // 4. Language switcher submenu (English / Русский H4Rus without overwriting original game files!)
    HMENU hLangSub = CreatePopupMenu();
    if (hLangSub) {
        bool rusAvail = IsRussianPackAvailable();
        AppendMenuW(hLangSub, MF_STRING, IDM_H4MOD_LANG_EN, L"English (Original)");
        AppendMenuW(hLangSub, MF_STRING, IDM_H4MOD_LANG_RU,
            rusAvail ? L"Русский (H4Rus)" : L"Русский (нет data\\h4rus*.h4r)");
        AppendMenuW(hMods, MF_POPUP, reinterpret_cast<UINT_PTR>(hLangSub),
            ru ? L"H4Mod: Язык игры (Language)"
               : L"H4Mod: Language / Язык");
    }

    SyncMenuCheckmarks(hMods);

    if (!g_loggedInject) {
        g_loggedInject = true;
        Log("PanelMenu: injected H4Mod options into Heroes4GL Mods menu (hwnd=0x%08X, lang=%s).",
            (uint32_t)(uintptr_t)hwnd, ru ? "RU" : "EN");
    }
}

static bool HandleH4ModCommand(HWND hwnd, UINT cmd) {
    if (cmd < IDM_H4MOD_BASE || cmd > IDM_H4MOD_LAST) return false;

    switch (cmd) {
        case IDM_H4MOD_COMBAT_AI:
            g_cfg.betterCombatAi = !g_cfg.betterCombatAi;
            Log("PanelMenu: BetterCombatAI = %d", (int)g_cfg.betterCombatAi);
            break;
        case IDM_H4MOD_COMBAT_AI_AUTO:
            g_cfg.applyCombatAiToAutoCombat = !g_cfg.applyCombatAiToAutoCombat;
            Log("PanelMenu: ApplyCombatAiToAutoCombat = %d", (int)g_cfg.applyCombatAiToAutoCombat);
            break;
        case IDM_H4MOD_ADVENTURE_AI:
            g_cfg.betterAdventureAi = !g_cfg.betterAdventureAi;
            ApplyAdventureAiHeroCap();
            Log("PanelMenu: BetterAdventureAI = %d", (int)g_cfg.betterAdventureAi);
            break;
        case IDM_H4MOD_HERO_CAP_2:
            g_cfg.maxAiHeroesPerArmy = 2;
            ApplyAdventureAiHeroCap();
            Log("PanelMenu: MaxAiHeroesPerArmy = 2");
            break;
        case IDM_H4MOD_HERO_CAP_3:
            g_cfg.maxAiHeroesPerArmy = 3;
            ApplyAdventureAiHeroCap();
            Log("PanelMenu: MaxAiHeroesPerArmy = 3");
            break;
        case IDM_H4MOD_HERO_CAP_4:
            g_cfg.maxAiHeroesPerArmy = 4;
            ApplyAdventureAiHeroCap();
            Log("PanelMenu: MaxAiHeroesPerArmy = 4");
            break;
        case IDM_H4MOD_ALWAYS_QC:
            g_cfg.alwaysQuickCombat = !g_cfg.alwaysQuickCombat;
            Log("PanelMenu: AlwaysQuickCombat = %d", (int)g_cfg.alwaysQuickCombat);
            break;
        case IDM_H4MOD_QC_VIA_AUTO:
            g_cfg.quickCombatViaAutoCombat = !g_cfg.quickCombatViaAutoCombat;
            Log("PanelMenu: QuickCombatViaAutoCombat = %d", (int)g_cfg.quickCombatViaAutoCombat);
            break;
        case IDM_H4MOD_RETRY_COMBAT:
            g_cfg.retryCombat = !g_cfg.retryCombat;
            Log("PanelMenu: RetryCombat = %d", (int)g_cfg.retryCombat);
            break;
        case IDM_H4MOD_QC_MECHANICS:
            g_cfg.fixQuickCombatMechanics = !g_cfg.fixQuickCombatMechanics;
            ApplyQuickCombatDefenseFix();
            Log("PanelMenu: FixQuickCombatMechanics = %d", (int)g_cfg.fixQuickCombatMechanics);
            break;
        case IDM_H4MOD_QC_NO_MANA:
            g_cfg.quickCombatNoMana = !g_cfg.quickCombatNoMana;
            Log("PanelMenu: QuickCombatNoMana = %d", (int)g_cfg.quickCombatNoMana);
            break;
        case IDM_H4MOD_ALWAYS_XP:
            g_cfg.alwaysShowXp = !g_cfg.alwaysShowXp;
            Log("PanelMenu: AlwaysShowXp = %d", (int)g_cfg.alwaysShowXp);
            break;
        case IDM_H4MOD_EQUI_MENU:
            g_cfg.equiMenuButtons = !g_cfg.equiMenuButtons;
            Log("PanelMenu: EquiMenuButtons = %d", (int)g_cfg.equiMenuButtons);
            break;
        case IDM_H4MOD_QTY_RANGES:
            g_cfg.showQuantityRanges = !g_cfg.showQuantityRanges;
            Log("PanelMenu: ShowQuantityRanges = %d", (int)g_cfg.showQuantityRanges);
            break;
        case IDM_H4MOD_FIX_SFX_OVERLAP:
            g_cfg.fixSoundOverlap = !g_cfg.fixSoundOverlap;
            Log("PanelMenu: FixSoundOverlap = %d", (int)g_cfg.fixSoundOverlap);
            break;
        case IDM_H4MOD_SKILL_STD:
            g_cfg.skillChoiceMode = 0;
            Log("PanelMenu: SkillChoiceMode = 0 (Standard 3)");
            break;
        case IDM_H4MOD_SKILL_EXT6:
            g_cfg.skillChoiceMode = 1;
            Log("PanelMenu: SkillChoiceMode = 1 (Extended 6)");
            break;
        case IDM_H4MOD_SKILL_TREE:
            g_cfg.skillChoiceMode = 2;
            Log("PanelMenu: SkillChoiceMode = 2 (All Branches Tree)");
            break;
        case IDM_H4MOD_LANG_EN:
        case IDM_H4MOD_LANG_RU: {
            bool wantRu = (cmd == IDM_H4MOD_LANG_RU);
            if (wantRu && !IsRussianPackAvailable()) return true;
            if (g_cfg.russianLanguage == wantRu) return true;
            g_cfg.russianLanguage = wantRu;
            SaveConfig();
            EnsureH4ModItemsInMenu(hwnd);
            Log("PanelMenu: Language = %s", wantRu ? "ru" : "en");

            const wchar_t* title = wantRu ? L"H4Mod — Смена языка" : L"H4Mod — Language";
            const wchar_t* body  = wantRu
                ? L"Язык игры переключён на Русский (H4Rus).\n\nПерезапустить игру сейчас, чтобы применить?\n(Несохранённый прогресс будет потерян.)"
                : L"Game language switched to English.\n\nRestart the game now to apply?\n(Unsaved progress will be lost.)";
            if (MessageBoxW(hwnd, body, title, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                char exePath[MAX_PATH] = {};
                if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) > 0) {
                    STARTUPINFOA si{};
                    si.cb = sizeof(si);
                    PROCESS_INFORMATION pi{};
                    if (CreateProcessA(exePath, nullptr, nullptr, nullptr, FALSE, 0, nullptr, g_baseDir, &si, &pi)) {
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                        ExitProcess(0);
                    }
                }
            }
            return true;
        }
        default:
            return false;
    }

    SaveConfig();
    EnsureH4ModItemsInMenu(hwnd);
    return true;
}

static LRESULT CALLBACK H4ModSubclassWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_H4MOD_SYNC_MENU) {
        EnsureH4ModItemsInMenu(hwnd);
        return 0;
    }
    if (msg == WM_COMMAND) {
        UINT cmd = LOWORD(wParam);
        if (HandleH4ModCommand(hwnd, cmd)) {
            return 0;
        }
    }

    WNDPROC orig = g_origWndProc;
    LRESULT res = orig
        ? (g_isUnicodeWnd ? CallWindowProcW(orig, hwnd, msg, wParam, lParam)
                          : CallWindowProcA(orig, hwnd, msg, wParam, lParam))
        : (g_isUnicodeWnd ? DefWindowProcW(hwnd, msg, wParam, lParam)
                          : DefWindowProcA(hwnd, msg, wParam, lParam));

    if (msg == WM_INITMENUPOPUP || msg == WM_ENTERMENULOOP) {
        EnsureH4ModItemsInMenu(hwnd);
    }
    return res;
}

struct EnumCtx {
    DWORD pid;
    HWND  found;
};

static BOOL CALLBACK FindGameMenuWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    if (GetParent(hwnd) != nullptr) return TRUE;

    HMENU hm = GetMenu(hwnd);
    if (hm && IsMenu(hm) && GetMenuItemCount(hm) >= 4) {
        ctx->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

static DWORD WINAPI PanelMenuWatchdogThread(LPVOID) {
    DWORD myPid = GetCurrentProcessId();

    for (;;) {
        Sleep(g_targetHwnd ? 1500 : 300);

        if (g_targetHwnd && IsWindow(g_targetHwnd)) {
            // Re-ensure our menu items exist (handles language change / fullscreen toggle)
            HMENU hm = GetMenu(g_targetHwnd);
            if (hm && IsMenu(hm)) {
                HMENU hMods = FindModsSubmenu(hm, nullptr);
                if (hMods && GetMenuState(hMods, IDM_H4MOD_COMBAT_AI, MF_BYCOMMAND) == static_cast<UINT>(-1)) {
                    PostMessageA(g_targetHwnd, WM_H4MOD_SYNC_MENU, 0, 0);
                }
            }
            continue;
        }

        EnumCtx ctx{ myPid, nullptr };
        EnumWindows(FindGameMenuWindowProc, reinterpret_cast<LPARAM>(&ctx));
        if (!ctx.found) continue;

        // Wait briefly so Heroes4GL finishes its own SetWindowLongPtr subclassing first
        Sleep(250);
        if (!IsWindow(ctx.found)) continue;

        g_isUnicodeWnd = (IsWindowUnicode(ctx.found) != FALSE);
        LONG_PTR curProc = g_isUnicodeWnd
            ? GetWindowLongPtrW(ctx.found, GWLP_WNDPROC)
            : GetWindowLongPtrA(ctx.found, GWLP_WNDPROC);
        if (curProc && curProc != reinterpret_cast<LONG_PTR>(&H4ModSubclassWndProc)) {
            g_origWndProc = reinterpret_cast<WNDPROC>(curProc);
            g_targetHwnd = ctx.found;
            if (g_isUnicodeWnd) {
                SetWindowLongPtrW(ctx.found, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&H4ModSubclassWndProc));
            } else {
                SetWindowLongPtrA(ctx.found, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&H4ModSubclassWndProc));
            }
            PostMessageA(ctx.found, WM_H4MOD_SYNC_MENU, 0, 0);
        }
    }
    return 0;
}

} // anonymous namespace

bool InstallPanelMenuHook() {
    HANDLE hThread = CreateThread(nullptr, 0, PanelMenuWatchdogThread, nullptr, 0, nullptr);
    if (hThread) {
        CloseHandle(hThread);
        Log("PanelMenu watchdog started (waiting for Heroes4GL Mods menu bar).");
        return true;
    }
    return false;
}

} // namespace h4mod
