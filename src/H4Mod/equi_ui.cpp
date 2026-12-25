#include "h4mod_core.hpp"

namespace h4mod {

// ============================================================================
// Equilibris 3.51 Game Menu Integration (Necromancy & Summoning)
// Hooks OnGameMenuClick's popup ctor (0x004BA320) & unconditional ShowAt (0x004BAA51)
// so localized Necromancy & Summoning items ALWAYS appear at the bottom of Game Menu
// whenever the selected army contains a hero (even without clicking the portrait first!).
// ============================================================================
using GetScratchBufFn  = void* (__cdecl*)();
using BuildSkillStrFn  = void* (__cdecl*)(void* outH4Str, uint32_t skillId);
using MakePopupCbFn    = void* (__cdecl*)(void* outCb, void* advWin, void* fn, uint32_t itemId);
using PopupCtorFn      = void* (__attribute__((thiscall))*)(void* menu, void* parent);
using PopupAddItemFn   = void  (__attribute__((thiscall))*)(void* menu, void* h4StrText, void* cb, void* extra);
using PopupShowAtFn    = void  (__attribute__((thiscall))*)(void* menu, int x, int y);

static constexpr uintptr_t GameMenuCtorCall    = 0x004BA320; // call 0x00838100 (t_popup_menu::ctor)
static constexpr uintptr_t GameMenuShowAtCall  = 0x004BAA51; // call 0x008390D0 (t_popup_menu::ShowAt)
static constexpr uintptr_t PopupMenuCtor       = 0x00838100;
static constexpr uintptr_t PopupMenuAddItem    = 0x00838630;
static constexpr uintptr_t PopupMenuShowAt     = 0x008390D0;
static constexpr uintptr_t MakePopupCallback   = 0x004C8DF0;
static constexpr uintptr_t EquiGetScratchBuf   = 0x0096FA00;
static constexpr uintptr_t EquiBuildSkillStr   = 0x0096FAE0;
static constexpr uintptr_t EquiPopupDispatcher = 0x0096FB20;

static void* g_lastGameMenuAdvWin = nullptr;

static void* TryGetHeroFromSlot(uintptr_t armySlotsBase, int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 7) return nullptr;
    uintptr_t entryAddr = *reinterpret_cast<uintptr_t*>(armySlotsBase + static_cast<uintptr_t>(slotIdx) * 4);
    if (!entryAddr) return nullptr;
    void* iface = reinterpret_cast<void*>(entryAddr + 8);
    void** vt = *reinterpret_cast<void***>(iface);
    if (!vt) return nullptr;
    using GetHeroFn = void* (__attribute__((thiscall))*)(void*);
    return reinterpret_cast<GetHeroFn>(vt[0x14 / 4])(iface);
}

static int GetHeroSkillLevel(void* hero, uint32_t skillId) {
    if (!hero) return 0;
    void* iface = reinterpret_cast<char*>(hero) + 8;
    void** vt = *reinterpret_cast<void***>(iface);
    if (!vt) return 0;
    using GetSkillFn = int (__attribute__((thiscall))*)(void*, uint32_t);
    int lvl = reinterpret_cast<GetSkillFn>(vt[0x50 / 4])(iface, skillId);
    return lvl > 0 ? lvl : 0;
}

// Finds the currently selected hero:
// 1) If an individual portrait in the army bar is clicked (slotIdx 0..6), use that hero.
// 2) Otherwise (player just selected the army on the map), auto-pick the first hero in the
//    army who knows Necromancy or Summoning, or the first hero in slots 0..6!
static void* GetSelectedOrArmyHero(void* advWin) {
    if (!advWin) return nullptr;
    uintptr_t adv = reinterpret_cast<uintptr_t>(advWin);
    uintptr_t slotHolder = *reinterpret_cast<uintptr_t*>(adv + 0xFC);
    uintptr_t armyPtr    = *reinterpret_cast<uintptr_t*>(adv + 0x2D4);
    if (!armyPtr) return nullptr;

    uintptr_t base = armyPtr - 0x0C;
    if (!base) return nullptr;
    uintptr_t armySlotsBase = base + 0x74 + 0x10; // fixed 7-slot array (verified at 0x006413E8)

    if (slotHolder) {
        int32_t slotIdx = *reinterpret_cast<int32_t*>(slotHolder + 0x110);
        if (slotIdx >= 0 && slotIdx < 7) {
            void* clickedHero = TryGetHeroFromSlot(armySlotsBase, slotIdx);
            if (clickedHero) return clickedHero;
        }
    }

    // Fallback: scan all 7 slots of the selected army!
    void* firstHero = nullptr;
    for (int i = 0; i < 7; ++i) {
        void* h = TryGetHeroFromSlot(armySlotsBase, i);
        if (!h) continue;
        if (!firstHero) firstHero = h;
        if (GetHeroSkillLevel(h, 0x1Du) > 0 || GetHeroSkillLevel(h, 0x23u) > 0) {
            return h;
        }
    }
    return firstHero;
}

static void AddEquiPopupItem(void* menu, void* advWin, void* h4StrText, uint32_t itemId) {
    uint32_t extra[4] = { 0x7Fu, 0u, 0u, 0u };
    void* cb = nullptr;
    reinterpret_cast<MakePopupCbFn>(MakePopupCallback)(
        &cb, advWin, reinterpret_cast<void*>(EquiPopupDispatcher), itemId);
    reinterpret_cast<PopupAddItemFn>(PopupMenuAddItem)(menu, h4StrText, cb, extra);
}

static void AppendEquilibrisItemsToGameMenu(void* menu, void* advWin) {
    if (!menu || !advWin || !g_cfg.equiMenuButtons) return;

    void* hero = GetSelectedOrArmyHero(advWin);
    if (!hero) {
        Log("Game Menu opened: no hero in selected army.");
        return;
    }

    *reinterpret_cast<void**>(addr::EquiSelectedHeroGlobal) = hero;

    char* strBuf = reinterpret_cast<char*>(reinterpret_cast<GetScratchBufFn>(EquiGetScratchBuf)());
    if (!strBuf) return;

    void* necroStr  = reinterpret_cast<BuildSkillStrFn>(EquiBuildSkillStr)(strBuf,        0x1Du); // Necromancy
    void* summonStr = reinterpret_cast<BuildSkillStrFn>(EquiBuildSkillStr)(strBuf + 0x10, 0x23u); // Summoning

    AddEquiPopupItem(menu, advWin, necroStr,  0x1000u);
    AddEquiPopupItem(menu, advWin, summonStr, 0x1001u);

    Log("Injected Equilibris Necromancy & Summoning into Game Menu (hero=0x%08X)", (uint32_t)(uintptr_t)hero);
}

static void* __attribute__((thiscall)) Hook_GameMenu_Ctor(void* menu, void* parent) {
    g_lastGameMenuAdvWin = parent;
    return reinterpret_cast<PopupCtorFn>(PopupMenuCtor)(menu, parent);
}

static void __attribute__((thiscall)) Hook_GameMenu_ShowAt(void* menu, int x, int y) {
    AppendEquilibrisItemsToGameMenu(menu, g_lastGameMenuAdvWin);
    reinterpret_cast<PopupShowAtFn>(PopupMenuShowAt)(menu, x, y);
}

bool InstallEquilibrisUiHooks() {
    static const uint8_t sig_equiJump[]  = { 0xE9, 0x10, 0x0F, 0x4B, 0x00 };
    static const uint8_t sig_equiEntry[] = { 0x6A, 0x02, 0x6A, 0x45, 0x8D, 0x4C, 0x24, 0x44 };
    static const uint8_t sig_gmCtor[]    = { 0xE8, 0xDB, 0xDD, 0x37, 0x00 };
    static const uint8_t sig_gmShow[]    = { 0xE8, 0x7A, 0xE6, 0x37, 0x00 };

    if (!CheckBytes(addr::EquiAltEJump, sig_equiJump, sizeof(sig_equiJump)) ||
        !CheckBytes(addr::EquiAltEEntry, sig_equiEntry, sizeof(sig_equiEntry)))
    {
        Log("Equilibris 3.51 Alt+E handler not detected -> skipping Game Menu items.");
        return false;
    }

    if (!CheckBytes(GameMenuCtorCall, sig_gmCtor, sizeof(sig_gmCtor)) ||
        !CheckBytes(GameMenuShowAtCall, sig_gmShow, sizeof(sig_gmShow)))
    {
        Log("WARN: Game Menu ctor/ShowAt signatures did not match -> skipping Equilibris Game Menu items.");
        return false;
    }

    PatchCall(GameMenuCtorCall,   reinterpret_cast<void*>(&Hook_GameMenu_Ctor));
    PatchCall(GameMenuShowAtCall, reinterpret_cast<void*>(&Hook_GameMenu_ShowAt));
    Log("Equilibris 3.51 detected! Installed unconditional Game Menu hook (0x004BA320 + 0x004BAA51).");
    return true;
}

} // namespace h4mod
