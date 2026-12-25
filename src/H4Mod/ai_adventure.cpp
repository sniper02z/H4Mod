#include "h4mod_core.hpp"
#include <cmath>

namespace h4mod {

// ============================================================================
// H4Mod v1.3 - SEPARATE ADVENTURE AI MODULE (ai_adventure.cpp)
//
// Controlled independently via H4Mod.ini -> [AI] BetterAdventureAI=1
// (and MaxAiHeroesPerArmy=3).
//
// Targets HoMM 4's Adventure AI army consolidation & splitting logic
// (verified byte-for-byte on Equilibris 3.51 h4mod.exe & Complete 3.0 heroes4.exe):
//   1. ArmyHeroMult (0x005197C0):
//      - Fixes 3DO's vanilla Leadership bug at 0x00519856 (compared Leadership
//        against Defense instead of max Leadership, dropping Leadership credit).
//      - Adds Mage hero synergy (Life/Order/Death/Chaos/Nature), so AI stops
//        treating high-level Mages as zero-synergy units and consolidates troops
//        under them!
//      - Adds Tactician + Mage duo synergy bonus so AI pairs its Tactician with
//        a Mass-Buff/Debuff Mage in its main strike force.
//   2. t_army::GetStrength (0x006421D0 - called by AI PairOpt / TownArmy / ArmyArmy):
//      - Applies Lanchester concentration scaling for hero-led armies + penalty
//        for hero-less wandering stacks (0.82x), making PairOpt (0x004857F0 /
//        0x00486F80 / 0x00487270) strongly prefer consolidating scattered troops
//        and town recruits into the main strike hero instead of weird splits!
//   3. PairOpt Hero Split Cap (0x00484E1A & 0x00485917):
//      - Raises vanilla hardcoded 2-hero split limit to MaxAiHeroesPerArmy (default 3)
//        so AI can keep a Tactician + Mage + support hero together cleanly.
// ============================================================================

namespace {

constexpr uintptr_t kArmyHeroMult       = 0x005197C0;
constexpr uintptr_t kArmyHeroMultCont   = 0x005197C7;
constexpr uintptr_t kArmyGetStrength    = 0x006421D0;
constexpr uintptr_t kArmyGetStrengthCont= 0x006421D7;
constexpr uintptr_t kPairOptHeroCapCmp  = 0x00484E1A; // 83 FB 02 7E 10
constexpr uintptr_t kSlotTransHeroCapCmp= 0x00485917; // 83 FE 02 7F 08

static inline bool IsValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x00010000u && v < 0x7FFF0000u;
}

static void* GetSlotHero(void* slot) {
    if (!IsValidPtr(slot)) return nullptr;
    void* sub = reinterpret_cast<uint8_t*>(slot) + 8;
    void** vt = *reinterpret_cast<void***>(sub);
    if (!IsValidPtr(vt)) return nullptr;
    using Fn = void* (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0x14 / 4])(sub);
}

static int GetSlotCreatureCount(void* slot) {
    if (!IsValidPtr(slot)) return 0;
    void* sub = reinterpret_cast<uint8_t*>(slot) + 8;
    void** vt = *reinterpret_cast<void***>(sub);
    if (!IsValidPtr(vt)) return 0;
    using Fn = int (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0x40 / 4])(sub);
}

static bool IsHeroDead(void* hero) {
    if (!IsValidPtr(hero)) return true;
    void** vt = *reinterpret_cast<void***>(hero);
    if (!IsValidPtr(vt)) return true;
    using Fn = uint8_t (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0xB0 / 4])(hero) != 0;
}

static int GetHeroSkill(void* hero, int skillId) {
    if (!IsValidPtr(hero)) return 0;
    void* skillObj = reinterpret_cast<uint8_t*>(hero) + 8;
    void** vt = *reinterpret_cast<void***>(skillObj);
    if (!IsValidPtr(vt)) return 0;
    using Fn = int (__thiscall*)(void*, int);
    int lvl = reinterpret_cast<Fn>(vt[0x50 / 4])(skillObj, skillId);
    return (lvl > 0 && lvl <= 5) ? lvl : 0;
}

static int GetHeroLevel(void* hero) {
    if (!IsValidPtr(hero)) return 1;
    int lvl = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(hero) + 0x6A0);
    return (lvl >= 1 && lvl <= 99) ? lvl : 1;
}

// ============================================================================
// Trampolines to Original Engine Functions
// ============================================================================

__attribute__((naked)) float __cdecl Tramp_ArmyHeroMult(void* army, uint8_t includeDead) {
    asm volatile(
        "subl $0x14, %%esp\n\t"
        "movl 0x18(%%esp), %%eax\n\t"
        "pushl $0x005197C7\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) float __thiscall Tramp_ArmyGetStrength(void* army) {
    asm volatile(
        "subl $0x0C, %%esp\n\t"
        "pushl %%ebx\n\t"
        "pushl %%ebp\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "pushl $0x006421D7\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// ============================================================================
// 1. Upgraded ArmyHeroMult (0x005197C0): Leadership Bugfix + Mage & Duo Synergy
// ============================================================================

static float __cdecl Hook_ArmyHeroMult(void* army, uint8_t includeDead) {
    float baseMult = Tramp_ArmyHeroMult(army, includeDead);
    if (!g_cfg.betterAdventureAi) return baseMult;
    if (!IsValidPtr(army) || !std::isfinite(baseMult)) return baseMult;

    int maxTactics    = 0;
    int maxOffense    = 0;
    int maxDefense    = 0;
    int maxLeadership = 0;
    int bestMage      = 0;
    int totalMagic    = 0;

    void** slots = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(army) + 0x10);
    for (int i = 0; i < 7; ++i) {
        void* slot = slots[i];
        if (!IsValidPtr(slot)) continue;
        void* hero = GetSlotHero(slot);
        if (!hero) continue;
        if (!includeDead && IsHeroDead(hero)) continue;

        int tac = GetHeroSkill(hero, 0x00);
        int off = GetHeroSkill(hero, 0x09);
        int def = GetHeroSkill(hero, 0x0A);
        int ldr = GetHeroSkill(hero, 0x0B);
        if (tac > maxTactics)    maxTactics    = tac;
        if (off > maxOffense)    maxOffense    = off;
        if (def > maxDefense)    maxDefense    = def;
        if (ldr > maxLeadership) maxLeadership = ldr;

        for (int sk = 4; sk <= 8; ++sk) { // Life, Order, Death, Chaos, Nature
            int m = GetHeroSkill(hero, sk);
            if (m > bestMage) bestMage = m;
            totalMagic += m;
        }
    }

    float bonus = 0.0f;

    // A) Fix 3DO's 0x00519856 bug: vanilla compared Leadership against Defense!
    if (maxLeadership > 0 && maxDefense >= maxLeadership) {
        bonus += 0.045f * static_cast<float>(maxLeadership);
    }

    // B) Mage army synergy: high-level Mages (mass buffs/debuffs/CC) multiply army power!
    if (bestMage > 0) {
        int clampedTotal = (totalMagic > 12) ? 12 : totalMagic;
        bonus += 0.055f * static_cast<float>(bestMage) + 0.015f * static_cast<float>(clampedTotal);
    }

    // C) Tactician + Mage strike-force combo synergy
    bool hasTactician = (maxTactics >= 1 || maxOffense >= 1 || maxDefense >= 1);
    if (hasTactician && bestMage >= 2) {
        bonus += 0.14f;
    }

    return baseMult + bonus;
}

// ============================================================================
// 2. Upgraded t_army::GetStrength (0x006421D0): Anti-Split Concentration
// ============================================================================

static float __thiscall Hook_ArmyGetStrength(void* army) {
    float baseStr = Tramp_ArmyGetStrength(army);
    if (!g_cfg.betterAdventureAi) return baseStr;
    if (!IsValidPtr(army) || !std::isfinite(baseStr) || baseStr <= 0.0f) return baseStr;

    int heroCount      = 0;
    int creatureStacks = 0;
    int maxHeroLevel   = 0;

    void** slots = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(army) + 0x10);
    for (int i = 0; i < 7; ++i) {
        void* slot = slots[i];
        if (!IsValidPtr(slot)) continue;
        void* hero = GetSlotHero(slot);
        if (hero) {
            ++heroCount;
            int lvl = GetHeroLevel(hero);
            if (lvl > maxHeroLevel) maxHeroLevel = lvl;
        } else {
            if (GetSlotCreatureCount(slot) > 0) {
                ++creatureStacks;
            }
        }
    }

    if (heroCount == 0) {
        // Penalize hero-less wandering creature stacks so PairOpt (Army-Army & Town-Army)
        // strongly favors consolidating stray stacks onto the AI's hero-led armies!
        return baseStr * 0.82f;
    }

    // Hero-led army: Lanchester concentration & main-hero priority scaling
    float mult = 1.0f;
    if (creatureStacks > 0) {
        int cappedStacks = (creatureStacks > 5) ? 5 : creatureStacks;
        mult += 0.035f * static_cast<float>(cappedStacks); // up to +17.5% for consolidated army

        if (baseStr > 1500.0f) {
            float sz = (baseStr - 1500.0f) / 10000.0f;
            if (sz > 1.0f) sz = 1.0f;
            mult += 0.06f * sz;
        }
    }

    // Higher-level main hero gets clear priority as the Receiver in PairOpt exchanges
    int cappedLvl = (maxHeroLevel > 20) ? 20 : maxHeroLevel;
    mult += 0.008f * static_cast<float>(cappedLvl); // up to +16%

    return baseStr * mult;
}

static bool g_capSitesVerified = false;

} // anonymous namespace

void ApplyAdventureAiHeroCap() {
    if (!g_capSitesVerified) return;
    int cap = g_cfg.betterAdventureAi ? g_cfg.maxAiHeroesPerArmy : 2;
    if (cap < 2) cap = 2;
    if (cap > 4) cap = 4;
    uint8_t bCap = static_cast<uint8_t>(cap);
    WriteBytes(kPairOptHeroCapCmp + 2, &bCap, 1);
    WriteBytes(kSlotTransHeroCapCmp + 2, &bCap, 1);
}

bool InstallAdventureAiHooks() {
    static const uint8_t expHeroMult[] = { 0x83, 0xEC, 0x14, 0x8B, 0x44, 0x24, 0x18 };
    static const uint8_t expGetStr[]   = { 0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56, 0x57 };
    static const uint8_t expCap1[]     = { 0x83, 0xFB, 0x02, 0x7E, 0x10 };
    static const uint8_t expCap2[]     = { 0x83, 0xFE, 0x02, 0x7F, 0x08 };

    if (!CheckBytes(kArmyHeroMult, expHeroMult, sizeof(expHeroMult)) ||
        !CheckBytes(kArmyGetStrength, expGetStr, sizeof(expGetStr))) {
        Log("ERROR: Adventure AI hook byte signatures did not match! Skipping Adventure AI overhaul.");
        return false;
    }

    PatchJmp(kArmyHeroMult, reinterpret_cast<void*>(&Hook_ArmyHeroMult), 7);
    PatchJmp(kArmyGetStrength, reinterpret_cast<void*>(&Hook_ArmyGetStrength), 7);

    if (CheckBytes(kPairOptHeroCapCmp, expCap1, sizeof(expCap1)) &&
        CheckBytes(kSlotTransHeroCapCmp, expCap2, sizeof(expCap2))) {
        g_capSitesVerified = true;
        ApplyAdventureAiHeroCap();
    }

    Log("Adventure AI Overhaul (ai_adventure.cpp) installed (BetterAdventureAI=%d, MaxAiHeroesPerArmy=%d, capVerified=%d).",
        g_cfg.betterAdventureAi ? 1 : 0, g_cfg.maxAiHeroesPerArmy, g_capSitesVerified ? 1 : 0);
    return true;
}

} // namespace h4mod
