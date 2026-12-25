#include "h4mod_core.hpp"
#include <cmath>

namespace h4mod {

// ============================================================================
// Accurate Quick Combat Mechanics (H4Mod v1.2)
// Fixes vanilla HoMM 4's t_quick_combat engine (0x00845C00..0x00848B00):
//   1. Fixes the 24-year-old 3DO bug at 0x00845DD8 where ComputeDamage read
//      attacker->defenseMult ([edi+0x928]) instead of target->defenseMult!
//   2. Adds Tactics Initiative/Speed (vtable+0xA4) & Movement (vtable+0x9C)
//      (including Equilibris 3.51 hero-level scaling via 0x00400B70!).
//   3. Adds Leadership / Morale bonus (skill 0x0B): +Morale to Initiative
//      and +4% effective combat power per Leadership tier for allied creatures.
//   4. Back-Row Caster Hero Protection: prevents fragile mage heroes
//      (Combat <= 1 && Melee <= 1) from suicide-charging into melee while
//      allied frontline creatures are still alive (they still cast spells & shoot!).
//   5. Optional QuickCombatNoMana=1 to preserve human hero mana in Quick Combat.
// ============================================================================

using QcInitFn        = void    (__attribute__((thiscall))*)(void* qc);
using GetObjFn        = void*   (__attribute__((thiscall))*)(void* stackObj);
using GetTacticsIntFn = int32_t (__attribute__((thiscall))*)(void* unitObj, uint8_t isSiege);
using GetSkillFn      = int32_t (__attribute__((thiscall))*)(void* iface, uint32_t skillId);
using GetCreatureIdFn = int32_t (__attribute__((thiscall))*)(void* stackObj);
using GetCountFn      = int32_t (__attribute__((thiscall))*)(void* stackObj);
using GetHeroFn       = void*   (__attribute__((thiscall))*)(void* stackObj);

static constexpr uintptr_t QcDmgLoadDefSite = 0x00845DD8; // 12 bytes: mov ecx,[edi+928h]; mov edx,[edi+92Ch]
static constexpr uintptr_t QcDmgLoadDefRet  = 0x00845DE4;
static constexpr uintptr_t QcInitCallSite   = 0x0084866E; // call 0x008484B0 inside t_quick_combat::run
static constexpr uintptr_t QcInitOriginal   = 0x008484B0;
static constexpr uintptr_t QcNextUnitSpd    = 0x00848AAF; // 7 bytes: mov edx,[esi]; mov ecx,esi; call [edx+54h]
static constexpr uintptr_t QcNextUnitSpdRet = 0x00848AB6;
static constexpr uintptr_t QcUnitMoveSite   = 0x008476A2; // 7 bytes: mov eax,[esi]; mov ecx,esi; call [eax+18h]
static constexpr uintptr_t QcUnitMoveRet    = 0x008476A9;

// Per-battle Quick Combat side bonuses (reset on every t_quick_combat::init)
static void*   g_activeQc           = nullptr;
static int32_t g_qcSideInitBonus[2] = { 0, 0 }; // Tactics Speed + Leadership Morale
static int32_t g_qcSideMoveBonus[2] = { 0, 0 }; // Tactics Movement (in 1/100th tiles, e.g. 300..900)
static int32_t g_qcSideLeadership[2]= { 0, 0 }; // Leadership skill level (0..5)

static int32_t SafeGetHeroSkill(void* hero, uint32_t skillId) {
    if (!hero) return 0;
    void* iface = reinterpret_cast<char*>(hero) + 8;
    void** vt = *reinterpret_cast<void***>(iface);
    if (!vt) return 0;
    int32_t lvl = reinterpret_cast<GetSkillFn>(vt[0x50 / 4])(iface, skillId);
    return (lvl > 0 && lvl <= 10) ? lvl : 0;
}

static bool HasAliveAlliedCreatures(void* qc, uint8_t side) {
    if (!qc) return false;
    void* sentinel = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(qc) + 0x1C);
    if (!sentinel) return false;
    void* node = *reinterpret_cast<void**>(sentinel);
    int safety = 0;
    while (node && node != sentinel && safety++ < 64) {
        void* unit = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(node) + 8);
        if (unit && *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(unit) + 0x10) == side) {
            void* stackObj = reinterpret_cast<char*>(unit) + 8;
            void** vt = *reinterpret_cast<void***>(stackObj);
            if (vt) {
                int32_t creatureId = reinterpret_cast<GetCreatureIdFn>(vt[0x1C / 4])(stackObj);
                int32_t count      = reinterpret_cast<GetCountFn>(vt[0x40 / 4])(stackObj);
                if (creatureId != -1 && count > 0) return true;
            }
        }
        node = *reinterpret_cast<void**>(node);
    }
    return false;
}

static bool IsFragileCasterHero(void* qcUnit) {
    if (!qcUnit) return false;
    void* stackObj = reinterpret_cast<char*>(qcUnit) + 8;
    void** vt = *reinterpret_cast<void***>(stackObj);
    if (!vt) return false;

    void* hero = reinterpret_cast<GetHeroFn>(vt[0x14 / 4])(stackObj);
    if (!hero) return false; // Creature, not a hero

    // Check Combat (skill 0x01) and Melee (skill 0x0C) on the real hero
    void* realHero = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(stackObj) + 0x0C);
    if (!realHero) realHero = hero;

    int32_t combatLvl = SafeGetHeroSkill(realHero, 0x01u); // Combat
    int32_t meleeLvl  = SafeGetHeroSkill(realHero, 0x0Cu); // Melee
    // Warrior heroes (Combat >= 2 or Melee >= 2) are allowed to engage in melee
    return (combatLvl <= 1 && meleeLvl <= 1);
}

// ============================================================================
// Hook 1: Fix 3DO's Tactics Defense Inversion Bug at 0x00845DD8!
// Vanilla: mov ecx,[edi+928h]; mov edx,[edi+92Ch] (reads ATTACKER's defense!)
// Fixed:   reads TARGET's defense ([target+928h] / [target+92Ch], target=[esp+2Ch])!
// ============================================================================
extern "C" __attribute__((naked)) void Hook_QcLoadTargetDefense() {
    __asm__ __volatile__(
        // NOTE: eax holds minDmg (live at 0x00845DE4: add ebx, eax)! Do NOT clobber eax!
        "mov 0x2C(%%esp), %%ecx\n\t"   // target (t_qc_unit*)
        "test %%ecx, %%ecx\n\t"
        "je 1f\n\t"
        "mov 0x92C(%%ecx), %%edx\n\t"  // hi32(target->defenseMult)
        "mov 0x928(%%ecx), %%ecx\n\t"  // lo32(target->defenseMult)
        "push $0x00845DE4\n\t"
        "ret\n\t"
        "1:\n\t"
        "mov 0x928(%%edi), %%ecx\n\t"
        "mov 0x92C(%%edi), %%edx\n\t"
        "push $0x00845DE4\n\t"
        "ret\n\t"
        :
    );
}

// ============================================================================
// Hook 2: Enhanced t_quick_combat::init (0x0084866E -> wraps 0x008484B0)
// Computes Tactics Speed/Movement, Leadership Morale, Back-Row Mage protection,
// and optional QuickCombatNoMana.
// ============================================================================
static void __attribute__((thiscall)) Hook_QcInit(void* qc) {
    // 1. Run vanilla init first (computes Tactics Offense [+0x948] & Defense [+0x928] + Siege walls)
    reinterpret_cast<QcInitFn>(QcInitOriginal)(qc);

    g_activeQc = qc;
    g_qcSideInitBonus[0] = g_qcSideInitBonus[1] = 0;
    g_qcSideMoveBonus[0] = g_qcSideMoveBonus[1] = 0;
    g_qcSideLeadership[0] = g_qcSideLeadership[1] = 0;

    if (!qc || !g_cfg.fixQuickCombatMechanics) return;

    uintptr_t qcAddr = reinterpret_cast<uintptr_t>(qc);
    uint8_t isSiege  = *reinterpret_cast<uint8_t*>(qcAddr + 0x104);
    void* sentinel   = *reinterpret_cast<void**>(qcAddr + 0x1C);
    if (!sentinel) return;

    bool hasCreatures[2] = { false, false };
    double minSidePos[2] = { 1e9, 1e9 };
    double maxSidePos[2] = { -1e9, -1e9 };

    // Pass 1: Collect max Tactics Speed (vtable+0xA4), Tactics Move (vtable+0x9C), Leadership (skill 0x0B)
    void* node = *reinterpret_cast<void**>(sentinel);
    int safety = 0;
    while (node && node != sentinel && safety++ < 64) {
        void* unit = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(node) + 8);
        if (unit) {
            uintptr_t u = reinterpret_cast<uintptr_t>(unit);
            uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x10);
            if (side <= 1) {
                double pos = *reinterpret_cast<double*>(u + 0x950);
                if (pos < minSidePos[side]) minSidePos[side] = pos;
                if (pos > maxSidePos[side]) maxSidePos[side] = pos;

                void* stackObj = reinterpret_cast<void*>(u + 8);
                void** svt = *reinterpret_cast<void***>(stackObj);
                if (svt) {
                    int32_t creatureId = reinterpret_cast<GetCreatureIdFn>(svt[0x1C / 4])(stackObj);
                    int32_t count      = reinterpret_cast<GetCountFn>(svt[0x40 / 4])(stackObj);
                    if (creatureId != -1 && count > 0) {
                        hasCreatures[side] = true;
                    }
                }

                // Call 0x0040C9C0 (same helper vanilla 0x0084850F calls!) to get unit's t_hero/t_creature stats object
                void* obj = reinterpret_cast<GetObjFn>(0x0040C9C0)(stackObj);
                if (obj) {
                    void** ovt = *reinterpret_cast<void***>(obj);
                    if (ovt) {
                        int32_t spdBonus = reinterpret_cast<GetTacticsIntFn>(ovt[0xA4 / 4])(obj, isSiege);
                        int32_t movBonus = reinterpret_cast<GetTacticsIntFn>(ovt[0x9C / 4])(obj, isSiege);
                        if (spdBonus > g_qcSideInitBonus[side] && spdBonus <= 30) g_qcSideInitBonus[side] = spdBonus;
                        if (movBonus > g_qcSideMoveBonus[side] && movBonus <= 3000) g_qcSideMoveBonus[side] = movBonus;
                    }
                }

                // Check Leadership skill (0x0B) if this is a hero
                if (svt && reinterpret_cast<GetHeroFn>(svt[0x14 / 4])(stackObj) != nullptr) {
                    void* realHero = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(stackObj) + 0x0C);
                    int32_t leadLvl = SafeGetHeroSkill(realHero, 0x0Bu);
                    if (leadLvl > g_qcSideLeadership[side]) g_qcSideLeadership[side] = leadLvl;
                }
            }
        }
        node = *reinterpret_cast<void**>(node);
    }

    // Add Leadership Morale (+1..+5) into side Initiative bonus (in HoMM 4, Morale adds directly to Initiative!)
    g_qcSideInitBonus[0] += g_qcSideLeadership[0];
    g_qcSideInitBonus[1] += g_qcSideLeadership[1];

    // Pass 2: Apply Leadership combat effectiveness to creatures & Back-Row protection to fragile caster heroes
    node = *reinterpret_cast<void**>(sentinel);
    safety = 0;
    while (node && node != sentinel && safety++ < 64) {
        void* unit = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(node) + 8);
        if (unit) {
            uintptr_t u = reinterpret_cast<uintptr_t>(unit);
            uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x10);
            if (side <= 1) {
                void* stackObj = reinterpret_cast<void*>(u + 8);
                void** svt = *reinterpret_cast<void***>(stackObj);
                int32_t creatureId = svt ? reinterpret_cast<GetCreatureIdFn>(svt[0x1C / 4])(stackObj) : -1;

                if (creatureId != -1) {
                    // Creature: apply modest Leadership/Morale DPS bonus (+4% per Leadership tier)
                    if (g_qcSideLeadership[side] > 0) {
                        double& dmgMult = *reinterpret_cast<double*>(u + 0x930);
                        dmgMult *= (1.0 + 0.04 * static_cast<double>(g_qcSideLeadership[side]));
                    }
                } else if (hasCreatures[side] && IsFragileCasterHero(unit)) {
                    // Fragile Mage Hero with allied frontline creatures: push 4 tiles behind frontline!
                    double& pos = *reinterpret_cast<double*>(u + 0x950);
                    double otherMid = (minSidePos[1 - side] + maxSidePos[1 - side]) * 0.5;
                    if (pos <= otherMid) pos -= 4.0;
                    else                 pos += 4.0;
                }
            }
        }
        node = *reinterpret_cast<void**>(node);
    }

    // Optional QuickCombatNoMana=1: disable spellcasting for human side(s) in Quick Combat
    bool hasHumanSide = false;
    for (int s = 0; s < 2; ++s) {
        void* player = *reinterpret_cast<void**>(qcAddr + 0xF4 + static_cast<uintptr_t>(s) * 4);
        if (player && *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(player) + 0x88) == 0) {
            hasHumanSide = true;
            if (g_cfg.quickCombatNoMana) {
                *reinterpret_cast<uint8_t*>(qcAddr + 0x105 + static_cast<uintptr_t>(s)) = 0;
            }
        }
    }

    // Only log real Human 1D Quick Combat init (avoid spamming AI evaluations & internal Turbo Auto-Combat evals!)
    if (hasHumanSide && !IsTurboAutoCombatActive()) {
        Log("Enhanced QuickCombat init: Side0(init+%d mov+%d lead=%d) Side1(init+%d mov+%d lead=%d) siege=%u",
            g_qcSideInitBonus[0], g_qcSideMoveBonus[0], g_qcSideLeadership[0],
            g_qcSideInitBonus[1], g_qcSideMoveBonus[1], g_qcSideLeadership[1], isSiege);
    }
}

// ============================================================================
// Hook 3: Tactics Speed + Leadership Initiative inside NextActingUnit (0x00848AAF)
// Registers at 0x00848AAF: ebp = t_qc_unit*, esi = ebp + 8 (stackObj)
// Returns adjusted initiative in eax!
// ============================================================================
static int32_t __cdecl ComputeEnhancedUnitInit(void* qcUnit, int32_t baseInit) {
    if (!qcUnit || !g_cfg.fixQuickCombatMechanics) return baseInit;
    uintptr_t u = reinterpret_cast<uintptr_t>(qcUnit);
    uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x10);
    if (side > 1) return baseInit;

    void* stackObj = reinterpret_cast<void*>(u + 8);
    void** svt = *reinterpret_cast<void***>(stackObj);
    if (!svt) return baseInit;
    int32_t creatureId = reinterpret_cast<GetCreatureIdFn>(svt[0x1C / 4])(stackObj);
    if (creatureId != -1) {
        return baseInit + g_qcSideInitBonus[side];
    }
    return baseInit;
}

extern "C" __attribute__((naked)) void Hook_QcNextUnitSpeed() {
    __asm__ __volatile__(
        // Original 7 bytes: mov edx,[esi]; mov ecx,esi; call [edx+54h]
        "mov (%%esi), %%edx\n\t"
        "mov %%esi, %%ecx\n\t"
        "call *0x54(%%edx)\n\t"
        // Adjust eax with Tactics Speed + Leadership bonus
        "push %%ecx\n\t"
        "push %%edx\n\t"
        "push %%eax\n\t"
        "push %%ebp\n\t"
        "call %P0\n\t"
        "add $8, %%esp\n\t"
        "pop %%edx\n\t"
        "pop %%ecx\n\t"
        "mov $0x00848AB6, %%edx\n\t"
        "jmp *%%edx\n\t"
        : : "i"(ComputeEnhancedUnitInit)
    );
}

// ============================================================================
// Hook 4: Tactics Movement + Back-Row Mage Hold Position (0x008476A2)
// Registers at 0x008476A2: ebx = t_qc_unit*, esi = ebx + 8 (stackObj)
// Returns adjusted movement (in 1/100th tiles) in eax!
// ============================================================================
static int32_t __cdecl ComputeEnhancedUnitMove(void* qcUnit, int32_t baseMove) {
    if (!qcUnit || !g_cfg.fixQuickCombatMechanics) return baseMove;
    uintptr_t u = reinterpret_cast<uintptr_t>(qcUnit);
    uint8_t side = *reinterpret_cast<uint8_t*>(u + 0x10);
    if (side > 1) return baseMove;

    void* stackObj = reinterpret_cast<void*>(u + 8);
    void** svt = *reinterpret_cast<void***>(stackObj);
    if (!svt) return baseMove;
    int32_t creatureId = reinterpret_cast<GetCreatureIdFn>(svt[0x1C / 4])(stackObj);
    if (creatureId != -1) {
        return baseMove + g_qcSideMoveBonus[side];
    }

    // Hero: if fragile caster hero AND allied frontline creatures are still alive, hold back-row position!
    if (IsFragileCasterHero(qcUnit) && HasAliveAlliedCreatures(g_activeQc, side)) {
        return 0;
    }
    return baseMove;
}

extern "C" __attribute__((naked)) void Hook_QcUnitMove() {
    __asm__ __volatile__(
        // Original 7 bytes: mov eax,[esi]; mov ecx,esi; call [eax+18h]
        "mov (%%esi), %%eax\n\t"
        "mov %%esi, %%ecx\n\t"
        "call *0x18(%%eax)\n\t"
        // Adjust eax with Tactics Movement / Back-Row Mage protection
        "push %%ecx\n\t"
        "push %%edx\n\t"
        "push %%eax\n\t"
        "push %%ebx\n\t"
        "call %P0\n\t"
        "add $8, %%esp\n\t"
        "pop %%edx\n\t"
        "pop %%ecx\n\t"
        "mov $0x008476A9, %%edx\n\t"
        "jmp *%%edx\n\t"
        : : "i"(ComputeEnhancedUnitMove)
    );
}

static bool g_qcDmgSiteVerified = false;
static const uint8_t kOrigQcDmgDefBytes[12] = { 0x8B, 0x8F, 0x28, 0x09, 0x00, 0x00, 0x8B, 0x97, 0x2C, 0x09, 0x00, 0x00 };

void ApplyQuickCombatDefenseFix() {
    if (!g_qcDmgSiteVerified) return;
    if (g_cfg.fixQuickCombatMechanics) {
        PatchJmp(QcDmgLoadDefSite, reinterpret_cast<void*>(&Hook_QcLoadTargetDefense), 12);
    } else {
        WriteBytes(QcDmgLoadDefSite, kOrigQcDmgDefBytes, sizeof(kOrigQcDmgDefBytes));
    }
}

bool InstallQuickCombatMechanicsHooks() {
    static const uint8_t sig_init[]   = { 0xE8, 0x3D, 0xFE, 0xFF, 0xFF };
    static const uint8_t sig_spd[]    = { 0x8B, 0x16, 0x8B, 0xCE, 0xFF, 0x52, 0x54 };
    static const uint8_t sig_mov[]    = { 0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x50, 0x18 };

    bool ok = true;
    ok &= CheckBytes(QcDmgLoadDefSite, kOrigQcDmgDefBytes, sizeof(kOrigQcDmgDefBytes));
    ok &= CheckBytes(QcInitCallSite,   sig_init,           sizeof(sig_init));
    ok &= CheckBytes(QcNextUnitSpd,    sig_spd,            sizeof(sig_spd));
    ok &= CheckBytes(QcUnitMoveSite,   sig_mov,            sizeof(sig_mov));

    if (!ok) {
        Log("WARN: Quick Combat mechanics signatures did not match -> skipping enhancements.");
        return false;
    }

    g_qcDmgSiteVerified = true;
    ApplyQuickCombatDefenseFix();
    PatchCall(QcInitCallSite,   reinterpret_cast<void*>(&Hook_QcInit));
    PatchJmp (QcNextUnitSpd,    reinterpret_cast<void*>(&Hook_QcNextUnitSpeed), 7);
    PatchJmp (QcUnitMoveSite,   reinterpret_cast<void*>(&Hook_QcUnitMove), 7);

    Log("Installed Accurate Quick Combat hooks (FixQuickCombatMechanics=%d, NoMana=%d)!",
        (int)g_cfg.fixQuickCombatMechanics, (int)g_cfg.quickCombatNoMana);
    return true;
}

} // namespace h4mod
