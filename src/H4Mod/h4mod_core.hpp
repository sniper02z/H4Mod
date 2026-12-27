#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>

#ifndef H4MOD_DEFAULT_DEBUG_LOG
#define H4MOD_DEFAULT_DEBUG_LOG 0
#endif

namespace h4mod {

struct Config {
    bool enabled = true;
    bool russianLanguage = false;     // Language=en|ru: switch to H4Rus (data\h4rus_eq.h4r / data\h4rus.h4r) without overwriting files!
    bool smartQuickCombat = true;
    bool alwaysQuickCombat = false;   // Default 0: show QC preview only when in-game Quick Combat is ON or on flee prompt
    bool quickCombatViaAutoCombat = false; // Optional: simulate Quick Combat via real tactical Auto-Combat (with BetterCombatAI!)
    bool retryCombat = true;          // Add Cancel/Fight Manually [X] button on Battle Results dialog
    bool retryManualCombat = false;
    bool alwaysShowXp = true;         // Guarantee per-hero / exact XP is always shown on Battle Results
    bool fixQuickCombatMechanics = true; // Fix 3DO Defense bug + Tactics Speed/Move + Leadership + Mage Back-Row
    bool quickCombatNoMana = false;   // Set to 1 to prevent human heroes spending mana in Quick Combat
    bool autoCombatNoMana = false;
    bool quickFinishKey = false;
    int  turboCombatSpeed = 24000;
    bool equiMenuButtons = true;      // Add localized Necromancy & Summoning items to Game Menu (Equilibris 3.51)
    bool fixSoundOverlap = true;      // Prevent simultaneous identical SFX stacking/clipping (e.g. High Morale)
    bool showQuantityRanges = true;   // Show exact numeric ranges in vague creature counts: e.g. Few (1-4), Band (10-19)
    int  skillChoiceMode = 0;         // Level-up skills: 0 = Standard (3), 1 = Extended (6), 2 = All Skills
    int  equiButtonX = 12;
    int  equiButtonY = 12;
    // Separate AI Overhaul toggles ([AI] section in H4Mod.ini)
    bool betterCombatAi = true;            // 1-ply tactical evaluator (smart spells, target priority, mage protection)
    bool applyCombatAiToAutoCombat = false;// Set to 1 to also apply BetterCombatAI to Human Auto-Combat
    bool betterAdventureAi = true;         // Anti-split army consolidation + Tactician/Mage synergy + Leadership bugfix
    int  maxAiHeroesPerArmy = 3;           // Max heroes AI keeps together in one army (vanilla=2, recommended=3)
    bool debugLog = (H4MOD_DEFAULT_DEBUG_LOG != 0);
};

extern Config g_cfg;
extern char g_baseDir[MAX_PATH];

void InitPaths(HMODULE hMod);
void Log(const char* fmt, ...);
void LoadConfig();
void SaveConfig();
void ApplyAdventureAiHeroCap();
void ApplyQuickCombatDefenseFix();
bool IsTurboAutoCombatActive();
bool IsRussianPackAvailable();
void InstallLanguageRedirect();

// Safe byte verification before patching (prevents crashing unsupported exe versions)
bool CheckBytes(uintptr_t addr, const uint8_t* expected, size_t len);
bool WriteBytes(uintptr_t addr, const void* data, size_t len);
bool PatchCall(uintptr_t site, void* target);
bool PatchJmp(uintptr_t site, void* target, size_t patchLen = 5);
bool PatchNops(uintptr_t site, size_t len);

// HoMM 4 MSVC6 std::string layout (16 bytes: allocator/pad + ptr + len + cap)
struct H4String {
    uint8_t  pad[4];
    char*    ptr;
    uint32_t len;
    uint32_t cap;
};
static_assert(sizeof(H4String) == 16, "H4String must be 16 bytes");

// HoMM 4 engine addresses (verified byte-for-byte on Equilibris 3.51 h4mod.exe & Complete 3.0 heroes4.exe)
namespace addr {
    // CRT / Engine allocators & H4String
    constexpr uintptr_t OpNew                   = 0x008D98A0; // void* cdecl(size_t)
    constexpr uintptr_t StrInit                 = 0x00401CE0; // void thiscall(H4String*, uint8_t freeOld)
    constexpr uintptr_t StrAssign               = 0x00401D30; // void thiscall(H4String*, const char*, size_t)
    constexpr uintptr_t RefDec                  = 0x004043D0; // void thiscall(void* refobj)
    constexpr uintptr_t GetTickMs               = 0x0071E180; // uint32_t cdecl()
    constexpr uintptr_t PumpMessages            = 0x008D1360; // void cdecl()

    // UI / Widgets / Buttons
    constexpr uintptr_t FindLayoutWidget        = 0x0058E950; // void* thiscall(layout*, H4String* name) -> +0x18 is RECT{x,y,w,h}
    constexpr uintptr_t GetSpriteRef            = 0x004C8B80; // void* thiscall(sprite_res*, void* outBuf, int idx)
    constexpr uintptr_t ReleaseSpriteRef        = 0x00411ED0; // void thiscall(void* buf, void* ptr)
    constexpr uintptr_t ButtonCtor              = 0x005A0010; // void* thiscall(t_button*, void* spriteRef, int x, int y, void* parent, H4String* label)
    constexpr uintptr_t SetButtonTooltip        = 0x0074BE10; // void cdecl(t_button*, void* tooltipMgr, H4String* key)
    constexpr uintptr_t GetTooltipMgr           = 0x0074BC40; // void* cdecl(H4String* group)
    constexpr uintptr_t MakeDlgCallback         = 0x006AD110; // void* cdecl(void* out, void* obj, void* fn, int extra)
    constexpr uintptr_t MakeAdvCallback         = 0x004C8F70; // void* cdecl(void* out, void* obj, void* fn, int extra)
    constexpr uintptr_t AddCallback             = 0x00415970; // void thiscall(callback_list*, void* cbRef)
    constexpr uintptr_t KeySpecCtor             = 0x007D2970; // void* thiscall(void* out, int vk, int mod)
    constexpr uintptr_t KeySpecDtor             = 0x0040F600; // void thiscall(void*)
    constexpr uintptr_t BindButtonHotkey        = 0x0052A890; // void thiscall(hotkey_vec*, void* pos, int count, void* keySpec)
    constexpr uintptr_t CloseWindow             = 0x0071F5F0; // void thiscall(t_window*, int result)
    constexpr uintptr_t RunModal                = 0x00720C80; // void thiscall(t_window*, int arg)

    // Native button sprite resources
    constexpr uintptr_t SpriteCancel            = 0x00ABD7F0; // Red X Cancel button
    constexpr uintptr_t SpriteOk                = 0x00ABD800; // Green Check OK button
    constexpr uintptr_t SpriteFrame44           = 0x00AB8060; // 44x44 gold framed button
    constexpr uintptr_t SpriteSpell             = 0x00A99228; // Adventure Cast Spell icon button
    constexpr uintptr_t StrEmpty                = 0x00A8D738; // ""
    constexpr uintptr_t StrCancelTooltip        = 0x00A5137C; // "cancel"
    constexpr uintptr_t StrDialogTooltipGroup   = 0x00A51CB4; // tooltip group for dialog buttons

    // Combat & Quick Combat flow (run_combat)
    constexpr uintptr_t CombatSpeedGlobal       = 0x00A7564C; // uint32_t (default 150; duration = 300000 / speed)
    constexpr uintptr_t QuickCombatOption       = 0x00AC117B; // uint8_t (1 = Quick Combat enabled in game options)

    constexpr uintptr_t RunCombat_QcBranch      = 0x0080A53A; // cmp [ebp+10h], bl; jne 0x0080A596
    constexpr uintptr_t RunCombat_QcApplyCall   = 0x0080A6B9; // call 0x008488E0 (t_quick_combat::apply_results)
    constexpr uintptr_t RunCombat_QcShowResCall = 0x0080A6D2; // call 0x00848770 (t_quick_combat::show_results)
    constexpr uintptr_t RunCombat_QcAfterRes    = 0x0080A6D7; // mov ecx, [ebp-24h]; mov edx, [ebp-20h]
    constexpr uintptr_t RunCombat_QcDtor        = 0x00846AF0; // t_quick_combat::~t_quick_combat()
    constexpr uintptr_t RunCombat_ManualStart   = 0x0080A775; // Manual tactical combat entry
    constexpr uintptr_t RunCombat_ManualInit    = 0x0080A8B6; // call 0x0062BE20 (t_combat_screen::init)
    constexpr uintptr_t RunCombat_ManualModal   = 0x0080A8BE; // call 0x00720C80 (t_window::run_modal)
    constexpr uintptr_t RunCombat_ManualDoneJmp = 0x0080A94A; // jmp 0x0080AA87
    constexpr uintptr_t RunCombat_Exit          = 0x0080AA87;

    // Quick Combat internal functions & commit sites
    constexpr uintptr_t QcApplyResults          = 0x008488E0;
    constexpr uintptr_t QcShowResults           = 0x00848770;
    constexpr uintptr_t QcCommitUnitCall        = 0x00848973; // call 0x0040D1B0
    constexpr uintptr_t QcCleanupArmyCall       = 0x008489A3; // call 0x00641830
    constexpr uintptr_t QcCommitXpCall          = 0x008489D4; // call 0x007FCDB0

    // Real Tactical Combat (t_battlefield) functions & commit sites
    constexpr uintptr_t BfSetAutoCombat         = 0x00572630; // void thiscall(t_battlefield*, uint8_t sideFlag, uint8_t enabled)
    constexpr uintptr_t BfCleanup               = 0x00562430; // void thiscall(t_battlefield*)
    constexpr uintptr_t BfEndWaitCmp            = 0x0056F5D4; // cmp eax, 0xBB8 (3000ms) / 0x5DC (1500ms)
    constexpr uintptr_t BfApplyResults          = 0x00572F90;
    constexpr uintptr_t BfCommitUnitCall1       = 0x005730F3; // call 0x0040D1B0
    constexpr uintptr_t BfCommitUnitCall2       = 0x00573154; // call 0x0040D1B0
    constexpr uintptr_t BfCleanupArmyCall       = 0x00573193; // call 0x00641830
    constexpr uintptr_t BfCommitXpCall          = 0x005731E1; // call 0x007FCDB0
    constexpr uintptr_t BfApplySkipToCleanup    = 0x0057321A; // skips Equilibris post-combat & goes to cleanup + close window
    constexpr uintptr_t BfApplySkipToExit       = 0x005734B0; // skips post-combat army/result building on retry!
    constexpr uintptr_t BfAfterCloseWindow      = 0x0057323C; // right after CloseWindow(t_combat_screen, 1)

    // Core army/XP commit functions (shared by Quick & Tactical Combat!)
    constexpr uintptr_t CommitUnit              = 0x0040D1B0; // void thiscall(void* combatUnit, void* combatObj)
    constexpr uintptr_t CleanupArmy             = 0x00641830; // void thiscall(void* army)
    constexpr uintptr_t CommitXp                = 0x007FCDB0; // void cdecl(7 args)

    // Combat Results Dialog
    constexpr uintptr_t ShowQuickResultsDlg     = 0x007FC440; // void cdecl(8 args)
    constexpr uintptr_t ShowTacticalResultsDlg  = 0x007FC8D0; // void cdecl(3 args)
    constexpr uintptr_t AdvShowTacResCall1      = 0x004C127F; // call 0x007FC8D0
    constexpr uintptr_t AdvShowTacResCall2      = 0x004C1291; // call 0x007FC8D0
    constexpr uintptr_t ResDlgSetupOkBtnCall    = 0x006AD09C; // call 0x006AA320
    constexpr uintptr_t ResDlgSetupOkBtn        = 0x006AA320;

    // Combat AI Spell Scoring (for optional AutoCombatNoMana)
    constexpr uintptr_t AiSpellScore            = 0x007185F0; // double thiscall(t_combat_ai_spell_action*, t_battlefield*)
    constexpr uintptr_t DoubleNegInfOrZero      = 0x00970648; // qword used when spell cannot be cast

    // Adventure Screen & Equilibris 3.51 Alt+E (Necromancy & Summoning)
    constexpr uintptr_t AdvInitAfterEndTurn     = 0x004ABB3F; // call 0x0040F600 at end of end_turn button creation
    constexpr uintptr_t EquiAltEJump            = 0x004BEB1B; // Equilibris jmp 0x0096FA30
    constexpr uintptr_t EquiAltEEntry           = 0x0096FA30; // Equilibris Alt+E handler
    constexpr uintptr_t EquiSelectedHeroGlobal  = 0x00A8AE04; // t_hero* used by Equilibris menus
    constexpr uintptr_t EquiOpenNecroMenu       = 0x0096FBDF; // void(ecx = t_adventure_window*)
    constexpr uintptr_t EquiOpenSummonMenu      = 0x0096FCC0; // void(ecx = t_adventure_window*)
    constexpr uintptr_t EquiShowPopupMenu       = 0x0096F970; // Equilibris popup builder
}

} // namespace h4mod
