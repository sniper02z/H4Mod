#include "h4mod_core.hpp"
#include <cmath>

namespace h4mod {

// ============================================================================
// H4Mod v1.3 - SEPARATE COMBAT AI MODULE (ai_combat.cpp)
//
// Controlled independently via H4Mod.ini -> [AI] BetterCombatAI=1
// (and optional ApplyCombatAiToAutoCombat=0).
//
// Architecture: Fast <0.1ms 1-Ply Tactical Expected-Value Evaluator
// Hooks HoMM 4's native combat_ai.cpp scoring choke points (identical bytes
// in Equilibris 3.51 h4mod.exe and HoMM 4 Complete 3.0 heroes4.exe):
//   1. Melee attacks:         0x005E401B (call 0x005DFBC0)
//   2. Ranged single attacks: 0x005E7434 (call 0x005DFBC0)
//   3. Single-target spells:  0x005E76B2 (call 0x005DFBC0)
//   4. Mass/AoE/Summon spells:0x005DFC30 & 0x005DFE00 (t_combat_ai_spell_action ctors)
//   5. Move actions:          0x005E6797 (call 0x005DFBC0) - AI mage preservation
// ============================================================================

namespace {

constexpr uintptr_t kAddAction          = 0x005DFBC0;
constexpr uintptr_t kMeleeAddCall       = 0x005E401B;
constexpr uintptr_t kRangedSingleCall   = 0x005E7434;
constexpr uintptr_t kSpellSingleCall    = 0x005E76B2;
constexpr uintptr_t kMoveAddCall        = 0x005E6797;
constexpr uintptr_t kSpellActionCtor1   = 0x005DFC30;
constexpr uintptr_t kSpellActionCtor2   = 0x005DFE00;
constexpr uintptr_t kSpellActionCtor1Ret= 0x005DFC37;
constexpr uintptr_t kSpellActionCtor2Ret= 0x005DFE07;
constexpr uintptr_t kGetSpellInfo       = 0x00864110;

// Safe memory helpers
static inline bool IsValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x00010000u && v < 0x7FFF0000u;
}

// ============================================================================
// HoMM 4 Combat Unit / Hero Introspection Helpers (verified on Equi & Complete)
// ============================================================================

static int GetUnitSide(void* unit) {
    if (!IsValidPtr(unit)) return -1;
    uint8_t* stack = reinterpret_cast<uint8_t*>(unit) + 0x98;
    return static_cast<int>(*(stack + 0x08));
}

static uint32_t GetUnitKey(void* unit) {
    if (!IsValidPtr(unit)) return 0;
    return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(unit) + 0xA30);
}

static void* GetUnitHero(void* unit) {
    if (!IsValidPtr(unit)) return nullptr;
    void* stack = reinterpret_cast<uint8_t*>(unit) + 0x98;
    void** vt = *reinterpret_cast<void***>(stack);
    if (!IsValidPtr(vt)) return nullptr;
    using Fn = void* (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0x14 / 4])(stack);
}

static int GetUnitCount(void* unit) {
    if (!IsValidPtr(unit)) return 0;
    void* stack = reinterpret_cast<uint8_t*>(unit) + 0x98;
    void** vt = *reinterpret_cast<void***>(stack);
    if (!IsValidPtr(vt)) return 0;
    using Fn = int (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0x40 / 4])(stack);
}

static int GetUnitMaxHp(void* unit) {
    if (!IsValidPtr(unit)) return 0;
    void* stack = reinterpret_cast<uint8_t*>(unit) + 0x98;
    void** vt = *reinterpret_cast<void***>(stack);
    if (!IsValidPtr(vt)) return 0;
    using Fn = int (__thiscall*)(void*);
    return reinterpret_cast<Fn>(vt[0x30 / 4])(stack);
}

static bool UnitHasAbility(void* unit, int abilityId) {
    if (!IsValidPtr(unit)) return false;
    void* stack = reinterpret_cast<uint8_t*>(unit) + 0x98;
    void** vt = *reinterpret_cast<void***>(stack);
    if (!IsValidPtr(vt)) return false;
    using Fn = uint8_t (__thiscall*)(void*, int);
    return reinterpret_cast<Fn>(vt[0x68 / 4])(stack, abilityId) != 0;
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

static int GetHeroMana(void* hero) {
    if (!IsValidPtr(hero)) return 0;
    int mana = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(hero) + 0x7EC);
    return (mana > 0 && mana < 10000) ? mana : 0;
}

static int GetHeroBestMagicSkill(void* hero) {
    int best = 0;
    for (int sk = 4; sk <= 8; ++sk) { // 4=Life, 5=Order, 6=Death, 7=Chaos, 8=Nature
        int lv = GetHeroSkill(hero, sk);
        if (lv > best) best = lv;
    }
    return best;
}

static int GetHeroTotalMagicSkill(void* hero) {
    int sum = 0;
    for (int sk = 4; sk <= 8; ++sk) sum += GetHeroSkill(hero, sk);
    return sum;
}

static int GetHeroTacticsScore(void* hero) {
    // Tactics (0x00) + Offense (0x09) + Defense (0x0A) + Leadership (0x0B)
    return GetHeroSkill(hero, 0x00) * 2
         + GetHeroSkill(hero, 0x09)
         + GetHeroSkill(hero, 0x0A)
         + GetHeroSkill(hero, 0x0B);
}

static bool IsFragileMageHero(void* unit) {
    void* hero = GetUnitHero(unit);
    if (!hero) return false;
    int combat = GetHeroSkill(hero, 0x01);
    int melee  = GetHeroSkill(hero, 0x0C);
    int magic  = GetHeroBestMagicSkill(hero);
    int mana   = GetHeroMana(hero);
    return (magic >= 1 && mana >= 4 && combat <= 1 && melee <= 1);
}

static bool IsAiControlledSide(void* bf, int side) {
    if (!IsValidPtr(bf) || (side != 0 && side != 1)) return false;
    void* player = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(bf) + 0x468 + side * 4);
    if (!IsValidPtr(player)) return false;
    uint8_t isAi = *(reinterpret_cast<uint8_t*>(player) + 0x88);
    if (isAi != 0) return true;
    return g_cfg.applyCombatAiToAutoCombat || IsTurboAutoCombatActive();
}

static int GetSpellManaCost(int spellId) {
    if (spellId < 0 || spellId >= 218) return 0;
    using Fn = void* (__cdecl*)(int);
    void* info = reinterpret_cast<Fn>(kGetSpellInfo)(spellId);
    if (!IsValidPtr(info)) return 0;
    int cost = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(info) + 0x24);
    return (cost >= 0 && cost <= 100) ? cost : 0;
}

// Estimate a single unit's tactical power on the battlefield (fast O(1) heuristic)
static double EstimateUnitPower(void* unit) {
    if (!IsValidPtr(unit)) return 0.0;
    int cnt = GetUnitCount(unit);
    if (cnt <= 0) return 0.0;
    int maxHp = GetUnitMaxHp(unit);
    if (maxHp < 1) maxHp = 1;

    void* hero = GetUnitHero(unit);
    if (hero) {
        int lvl = GetHeroLevel(hero);
        int tac = GetHeroTacticsScore(hero);
        int mag = GetHeroTotalMagicSkill(hero);
        int mana = GetHeroMana(hero);
        int cbt = GetHeroSkill(hero, 0x01) + GetHeroSkill(hero, 0x0C) + GetHeroSkill(hero, 0x0D);
        double p = 220.0 + lvl * 45.0 + tac * 75.0 + cbt * 50.0;
        if (mag > 0) {
            double manaFactor = (mana >= 6) ? 1.0 : (mana >= 2 ? 0.55 : 0.25);
            p += (mag * 70.0 + (mana > 40 ? 40 : mana) * 3.0) * manaFactor;
        }
        return p;
    }

    double hpPool = static_cast<double>(cnt) * static_cast<double>(maxHp);
    // Higher-tier creatures (high per-unit HP) & shooters are worth more per HP
    double tierMult = 1.0;
    if (maxHp >= 180) tierMult = 1.55;
    else if (maxHp >= 80) tierMult = 1.30;
    else if (maxHp >= 30) tierMult = 1.12;
    if (UnitHasAbility(unit, 0x33)) tierMult *= 1.25; // Ranged shooter
    return hpPool * tierMult;
}

struct BattlefieldSummary {
    int allyAliveStacks = 0;
    int allyAliveCreatures = 0;
    int allyRangedStacks = 0;
    int enemyAliveStacks = 0;
    int enemyRangedStacks = 0;
    bool enemyHasHero = false;
    bool enemyHasMageWithMana = false;
    bool enemyHasTactician = false;
    double allyTotalPower = 0.0;
    double enemyTotalPower = 0.0;
    void* unitByKey = nullptr;
};

// Walk MSVC6 std::list<t_combat_unit*> at bf + 0xD4 (single fast pass, <= 30 nodes)
static BattlefieldSummary AnalyzeBattlefield(void* bf, int mySide, uint32_t findKey = 0) {
    BattlefieldSummary s{};
    if (!IsValidPtr(bf)) return s;

    // MSVC6 std::list<t_combat_unit*> at bf + 0xD4: [bf + 0xD4] IS _Head sentinel (node[0]=_Next, node[1]=_Prev, node[2]=_Value)
    void* head = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(bf) + 0xD4);
    if (!IsValidPtr(head)) return s;

    void* node = *reinterpret_cast<void**>(head);
    int safety = 0;
    while (IsValidPtr(node) && node != head && safety < 96) {
        ++safety;
        void* unit = reinterpret_cast<void**>(node)[2];
        node = reinterpret_cast<void**>(node)[0];
        if (!IsValidPtr(unit)) continue;

        if (findKey != 0 && GetUnitKey(unit) == findKey) {
            s.unitByKey = unit;
        }

        int cnt = GetUnitCount(unit);
        if (cnt <= 0) continue;

        int uSide = GetUnitSide(unit);
        double power = EstimateUnitPower(unit);
        void* hero = GetUnitHero(unit);
        bool isRanged = UnitHasAbility(unit, 0x33);

        if (uSide == mySide) {
            s.allyAliveStacks++;
            if (!hero) s.allyAliveCreatures++;
            if (isRanged) s.allyRangedStacks++;
            s.allyTotalPower += power;
        } else if (uSide == (1 - mySide)) {
            s.enemyAliveStacks++;
            if (isRanged) s.enemyRangedStacks++;
            s.enemyTotalPower += power;
            if (hero) {
                s.enemyHasHero = true;
                if (GetHeroTacticsScore(hero) >= 2) s.enemyHasTactician = true;
                if (GetHeroBestMagicSkill(hero) >= 1 && GetHeroMana(hero) >= 3) s.enemyHasMageWithMana = true;
            }
        }
    }
    return s;
}

// ============================================================================
// Core Tactical Threat & Spell Valuation Functions
// ============================================================================

static double ComputeTargetThreatMultiplier(const BattlefieldSummary& sum, void* targetUnit, bool isRangedAttack) {
    if (!IsValidPtr(targetUnit)) return 1.0;

    void* hero = GetUnitHero(targetUnit);
    if (hero) {
        int tacScore = GetHeroTacticsScore(hero);
        int bestMag  = GetHeroBestMagicSkill(hero);
        int totMag   = GetHeroTotalMagicSkill(hero);
        int mana     = GetHeroMana(hero);
        int combat   = GetHeroSkill(hero, 0x01);

        double mult = 1.15; // Enemy heroes are generally high priority

        // 1. Enemy Tactician: killing them immediately strips Offense/Defense/Speed from ALL enemy stacks!
        if (tacScore >= 2 && sum.enemyAliveStacks >= 2) {
            double tacBonus = 0.25 + 0.04 * (tacScore > 12 ? 12 : tacScore);
            if (sum.enemyAliveStacks >= 4) tacBonus += 0.10;
            mult += tacBonus; // up to ~1.83x
        }

        // 2. Enemy Mage with remaining mana (especially Order/Life/Nature/Chaos/Death mass-spell casters!)
        if (bestMag >= 1 && mana >= 3) {
            double mageBonus = 0.22 + 0.07 * bestMag + 0.025 * (totMag > 10 ? 10 : totMag);
            if (bestMag >= 3 && mana >= 8) mageBonus += 0.14; // Mass-buff / Tier 3-5 threat!
            mult += mageBonus;
        }

        // Extra ranged-snipe incentive on squishy unarmored mages/tacticians
        if (isRangedAttack && combat <= 2 && (bestMag >= 2 || tacScore >= 3)) {
            mult += 0.15;
        }

        if (mult > 2.05) mult = 2.05;
        return mult;
    }

    // Creature stack target
    double tPower = EstimateUnitPower(targetUnit);
    double share = (sum.enemyTotalPower > 1.0) ? (tPower / sum.enemyTotalPower) : 0.5;
    int cnt = GetUnitCount(targetUnit);
    int maxHp = GetUnitMaxHp(targetUnit);
    bool isRanged = UnitHasAbility(targetUnit, 0x33);

    double mult = 1.0;
    if (isRanged && share >= 0.12) {
        // High-DPS enemy shooters: shut them down!
        mult = isRangedAttack ? 1.28 : 1.38;
    } else if (share >= 0.35) {
        // Enemy primary carry stack
        mult = 1.18;
    } else if (share < 0.07 && cnt <= 3 && (cnt * maxHp) < 75 && sum.enemyAliveStacks >= 3) {
        // Tiny cannon-fodder decoy (e.g. 1 sprite / 1 squire): don't get baited!
        mult = 0.55;
    }
    return mult;
}

// Classify exact verified HoMM 4 engine Spell IDs (from 0x00994AC0)
enum class SpellClass {
    Unknown,
    MassBuff,
    MassDebuff,
    MassRangedBuff,     // Mass Precision (90), Mass Blur (127)
    MassAntiRanged,     // Mass Forgetfulness (52)
    MassHealOrDispel,   // Divine Intervention (30), Mass Healing (88), Mass Cancellation (81), Mass Dispel (83), Mass Exorcism (84), Steal All Enchantments (149)
    SingleHardCC,       // Berserk (6), Blind (11), Confusion (21), Hypnotize (62), Short Hypnotism (138), Song of Peace (144), Wasp Swarm (174), Terror (180), Fear (36), Panic (107)
    SingleAntiRanged,   // Forgetfulness (47)
    SingleAntiMage,     // Spell Shackle (147), Power Drain (113), Magic Leech (73), Mana Leech (78)
    SingleTopBuff,      // Dragon Strength (33), Cat's Reflexes (130), Vampiric Touch (182), Immortality (116), Sanctuary (137), Guardian Angel (53), Bless (10), Haste (55), Nature Haste (104), Speed (146), Stoneskin (151), Heavenly Shield (16), Holy Armor (58), Strength (153), Giant Strength (51), Quickness (122)
    SingleMeleeBuff,    // Bloodlust (13), First Strike (45), Snake Strike (143), Fire Aura (44), Fire Shield (42), Slayer (140), Retribution (59)
    SingleRangedBuff,   // Precision (115), Blur (109)
    SingleDebuff,       // Slow (141), Order Slow (105), Curse (23), Weakness (185), Acid (0), Cowardice (22), Misfortune (102), Sorrow (145), Despair (25), Poison (111), Plague (110), Ray of Suffering (128), Choking Gas (50), Aging (1)
    DirectDamage,       // Magic Arrow (71), Magic Fist (72), Fire Bolt (39), Ice Bolt (63), Lightning (69), Implosion (65), Disintegrate (26), Hand of Death (54), Life Drain (68), Sparks (14)
    AoEDamage,          // Chain Lightning (17), Fireball (43), Fire Ring (41), Inferno (66), Armageddon (4), Holy Shout (32), Holy Word (61), Demon Fire (67)
    HighSummon,         // Tier 3-5 summons, Clone (18), Raise Vampires (126), Death Call (24), Animate Dead (2)
    LowSummon,          // Tier 1-2 summons (Sprite, Wolf, Leprechaun, Imp, Elf, Tiger, Satyr, Cerberus, Raise Skeletons/Ghosts)
    LowUtility          // Displacement (28), Terrain Walk (179), Pathfinding (108), Cold/Fire Resist (20/40), Single School Wards (117-121), Smoke (142), Mire (101), Quicksand (123), Bind Flyer (7)
};

static SpellClass ClassifySpell(int id) {
    switch (id) {
        // Mass Buffs
        case 12:  // bloodfrenzy
        case 29:  // divine aura (Celestial Armor)
        case 31:  // divine protection (Defender)
        case 80:  // mass bless
        case 85:  // mass first strike
        case 86:  // mass fortune
        case 87:  // mass haste
        case 95:  // mass slayer
        case 97:  // mass snake strike
        case 99:  // mass spiritual fervor
        case 114: // prayer
            return SpellClass::MassBuff;

        case 90:  // mass precision
        case 127: // mass_blur
            return SpellClass::MassRangedBuff;

        case 52:  // greater forgetfulness (Mass Forgetfulness)
            return SpellClass::MassAntiRanged;

        // Mass Debuffs
        case 19:  // cloud of confusion
        case 34:  // evil hour (Unholy Song)
        case 82:  // mass curse
        case 89:  // mass misfortune
        case 96:  // mass slow
        case 98:  // mass sorrow
        case 100: // mass weakness
            return SpellClass::MassDebuff;

        // Mass Healing / Dispel / Steal
        case 30:  // divine intervention
        case 81:  // mass cancellation
        case 83:  // mass dispel
        case 84:  // mass exorcism
        case 88:  // mass healing
        case 149: // steal all enchantments
            return SpellClass::MassHealOrDispel;

        // Single Hard CC
        case 6:   // berserk
        case 11:  // blind
        case 21:  // confusion
        case 36:  // fear
        case 62:  // hypnotize
        case 107: // panic
        case 138: // short hypnotism
        case 144: // song of peace
        case 174: // summon stinkbug (Wasp Swarm)
        case 180: // terror
            return SpellClass::SingleHardCC;

        case 47:  // forgetfulness
            return SpellClass::SingleAntiRanged;

        case 73:  // magic leech
        case 78:  // mana_leech
        case 113: // power drain
        case 147: // spell shackle
            return SpellClass::SingleAntiMage;

        // Single Top Buffs
        case 10:  // bless
        case 16:  // celestial armor (Heavenly Shield)
        case 33:  // dragon strength
        case 51:  // giant strength
        case 53:  // guardian angel
        case 55:  // haste
        case 58:  // holy armor
        case 104: // nature haste
        case 116: // immortality
        case 122: // quickness
        case 130: // reflexes (Cat's Reflexes)
        case 131: // regeneration
        case 137: // sanctuary
        case 146: // speed
        case 151: // stoneskin
        case 153: // strength
        case 182: // vampiric touch
            return SpellClass::SingleTopBuff;

        // Single Melee-Only Buffs
        case 13:  // bloodlust
        case 42:  // fire shield
        case 44:  // firebreathing (Fire Aura)
        case 45:  // first strike
        case 59:  // holy retribution
        case 140: // slayer
        case 143: // snake strike
            return SpellClass::SingleMeleeBuff;

        case 109: // blur
        case 115: // precision
            return SpellClass::SingleRangedBuff;

        // Single Debuffs
        case 0:   // acid
        case 1:   // aging
        case 22:  // cowardice
        case 23:  // curse
        case 25:  // despair
        case 50:  // choking gas
        case 102: // misfortune
        case 105: // order slow
        case 110: // plague
        case 111: // poison
        case 128: // ray of suffering
        case 141: // slow
        case 145: // sorrow
        case 185: // weakness
            return SpellClass::SingleDebuff;

        // Single Direct Damage
        case 14:  // burning hands (Sparks)
        case 26:  // disintegrate
        case 39:  // fire bolt
        case 54:  // hand of death
        case 63:  // ice bolt
        case 65:  // implosion
        case 68:  // life drain
        case 69:  // lightning
        case 71:  // magic arrow
        case 72:  // magic fist
            return SpellClass::DirectDamage;

        // AoE Damage
        case 4:   // armageddon
        case 17:  // chain lightning
        case 32:  // divine retribution (Holy Shout)
        case 41:  // fire ring
        case 43:  // fireball
        case 61:  // holy word
        case 66:  // inferno
        case 67:  // kreegan fire
            return SpellClass::AoEDamage;

        // High-Tier Summons & Clone
        case 2:   // animate dead
        case 18:  // clone (Phantom Image)
        case 24:  // death call
        case 126: // raise vampires
        case 157: // summon air elemental
        case 160: // summon demon
        case 161: // summon venom spawn
        case 162: // summon devils
        case 163: // summon earth elemental
        case 164: // summon faerie dragon
        case 165: // summon fire elemental
        case 166: // summon griffin
        case 167: // summon ice demon
        case 170: // summon mantis
        case 171: // summon phoenix
        case 175: // summon unicorn
        case 176: // summon water elemental
        case 187: // summon_waspwort
            return SpellClass::HighSummon;

        // Low-Tier Summons
        case 124: // raise ghost
        case 125: // raise skeletons
        case 155: // summon elf
        case 156: // summon tiger
        case 159: // summon cerberus
        case 168: // summon imps
        case 169: // summon leprechaun
        case 172: // summon satyr
        case 173: // summon sprite
        case 177: // summon wolf
            return SpellClass::LowSummon;

        // Situational / Low-Value Combat Spells
        case 7:   // bind flyer
        case 20:  // cold resistance
        case 28:  // displacement
        case 40:  // fire resistance
        case 91:  // mass protection from chaos
        case 92:  // mass protection from death
        case 93:  // mass protection from nature
        case 94:  // mass protection from order
        case 101: // mire
        case 108: // pathfinding
        case 117: // protection from chaos
        case 118: // protection from death
        case 119: // protection from life
        case 120: // protection from nature
        case 121: // protection from order
        case 123: // quicksand
        case 142: // smoke
        case 179: // terrain walk
            return SpellClass::LowUtility;

        default:
            return SpellClass::Unknown;
    }
}

static bool IsMopUpBattle(const BattlefieldSummary& sum) {
    return (sum.enemyTotalPower > 1.0 &&
            sum.allyTotalPower >= sum.enemyTotalPower * 3.0 &&
            !sum.enemyHasHero);
}

// ============================================================================
// C++ Hook Handlers (called by tiny assembly trampolines)
// ============================================================================

static uint32_t g_evalLogCount = 0;

extern "C" void __cdecl OnCombatAiMeleeEval(void* action, double* pScore, uint32_t attackerKey) {
    if (!g_cfg.betterCombatAi) return;
    if (!IsValidPtr(action) || !pScore || !std::isfinite(*pScore) || *pScore <= 0.0) return;
    void* bf = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x08);
    void* targetUnit = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x44);
    if (!IsValidPtr(bf) || !IsValidPtr(targetUnit)) return;

    int targetSide = GetUnitSide(targetUnit);
    if (targetSide != 0 && targetSide != 1) return;
    int mySide = 1 - targetSide;
    if (!IsAiControlledSide(bf, mySide)) return;

    BattlefieldSummary sum = AnalyzeBattlefield(bf, mySide, attackerKey);
    double mult = ComputeTargetThreatMultiplier(sum, targetUnit, false);

    // Protect fragile AI Mage Heroes from rushing into melee while frontline creatures are alive!
    if (sum.unitByKey && IsFragileMageHero(sum.unitByKey) && sum.allyAliveCreatures >= 1) {
        mult *= 0.25;
    }

    *pScore *= mult;
}

extern "C" void __cdecl OnCombatAiRangedSingleEval(void* action, double* pScore, uint32_t attackerKey) {
    if (!g_cfg.betterCombatAi) return;
    if (!IsValidPtr(action) || !pScore || !std::isfinite(*pScore) || *pScore <= 0.0) return;
    void* bf = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x08);
    void* targetUnit = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x20);
    if (!IsValidPtr(bf) || !IsValidPtr(targetUnit)) return;

    int targetSide = GetUnitSide(targetUnit);
    if (targetSide != 0 && targetSide != 1) return;
    int mySide = 1 - targetSide;
    if (!IsAiControlledSide(bf, mySide)) return;

    BattlefieldSummary sum = AnalyzeBattlefield(bf, mySide, attackerKey);
    double mult = ComputeTargetThreatMultiplier(sum, targetUnit, true);
    *pScore *= mult;
}

extern "C" void __cdecl OnCombatAiMoveEval(void* action, double* pScore, uint32_t moverKey) {
    if (!g_cfg.betterCombatAi) return;
    if (!IsValidPtr(action) || !pScore || !std::isfinite(*pScore) || *pScore <= 0.0) return;
    void* bf = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x08);
    if (!IsValidPtr(bf)) return;

    // Look up mover in battlefield list ([bf + 0xD4] = _Head sentinel)
    void* head = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(bf) + 0xD4);
    if (!IsValidPtr(head)) return;
    void* mover = nullptr;
    void* node = *reinterpret_cast<void**>(head);
    int safety = 0;
    while (IsValidPtr(node) && node != head && safety < 96) {
        ++safety;
        void* u = reinterpret_cast<void**>(node)[2];
        node = reinterpret_cast<void**>(node)[0];
        if (IsValidPtr(u) && GetUnitKey(u) == moverKey) { mover = u; break; }
    }
    if (!mover || !IsFragileMageHero(mover)) return;

    int mySide = GetUnitSide(mover);
    if (!IsAiControlledSide(bf, mySide)) return;

    BattlefieldSummary sum = AnalyzeBattlefield(bf, mySide);
    if (sum.allyAliveCreatures >= 1) {
        // Discourage fragile AI casters with mana from walking toward melee instead of casting/holding back
        *pScore *= 0.50;
    }
}

extern "C" void __cdecl OnCombatAiSpellSingleEval(void* action, double* pScore) {
    if (!g_cfg.betterCombatAi) return;
    if (!IsValidPtr(action) || !pScore || !std::isfinite(*pScore) || *pScore <= 0.0) return;
    void* bf         = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x08);
    void* spell      = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x30);
    void* targetUnit = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(action) + 0x34);
    if (!IsValidPtr(bf) || !IsValidPtr(spell) || !IsValidPtr(targetUnit)) return;

    void* casterUnit = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(spell) + 0x2C);
    int spellId      = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(spell) + 0x34);
    if (!IsValidPtr(casterUnit)) return;

    int mySide = GetUnitSide(casterUnit);
    if (!IsAiControlledSide(bf, mySide)) return;

    int targetSide = GetUnitSide(targetUnit);
    bool isFriendly = (targetSide == mySide);

    BattlefieldSummary sum = AnalyzeBattlefield(bf, mySide);
    double targetPower = EstimateUnitPower(targetUnit);
    double sidePool = isFriendly ? sum.allyTotalPower : sum.enemyTotalPower;
    double share = (sidePool > 1.0) ? (targetPower / sidePool) : 0.5;
    void* targetHero = GetUnitHero(targetUnit);
    bool targetRanged = UnitHasAbility(targetUnit, 0x33);
    int manaCost = GetSpellManaCost(spellId);

    SpellClass sc = ClassifySpell(spellId);
    double mult = 1.0;

    switch (sc) {
        case SpellClass::SingleHardCC:
            if (!isFriendly) {
                if (targetHero) {
                    mult = ComputeTargetThreatMultiplier(sum, targetUnit, true) * 1.12;
                } else if (share >= 0.25) {
                    mult = 1.50;
                } else if (share >= 0.14) {
                    mult = 1.22;
                } else if (share < 0.08 && sum.enemyAliveStacks >= 3) {
                    mult = 0.18; // Stop casting Blind/Hypnotize/Song of Peace on 1-unit fodder!
                }
            }
            break;

        case SpellClass::SingleAntiRanged: // Forgetfulness
            if (!isFriendly) {
                if (targetRanged && share >= 0.15) mult = 1.55;
                else if (!targetRanged) mult = 0.10;
                else if (share < 0.08) mult = 0.22;
            }
            break;

        case SpellClass::SingleAntiMage: // Spell Shackle, Power Drain, Magic Leech
            if (!isFriendly) {
                if (targetHero && GetHeroBestMagicSkill(targetHero) >= 1 && GetHeroMana(targetHero) >= 4) {
                    mult = 1.85;
                } else {
                    mult = 0.12; // Useless on non-casters or 0-mana heroes!
                }
            }
            break;

        case SpellClass::SingleTopBuff:
            if (isFriendly) {
                if (share >= 0.28 || (targetHero && GetHeroSkill(targetHero, 0x01) >= 2)) {
                    mult = (spellId == 33 || spellId == 130 || spellId == 182) ? 1.52 : 1.32;
                } else if (share < 0.08 && sum.allyAliveStacks >= 3) {
                    mult = 0.15; // Never waste Dragon Strength / Bless / Haste on 2 sprites!
                }
                // Immortality / Sanctuary / Guardian Angel on high-value hero!
                if ((spellId == 116 || spellId == 137 || spellId == 53) && targetHero) {
                    mult = 1.48;
                }
            }
            break;

        case SpellClass::SingleMeleeBuff:
            if (isFriendly) {
                if (IsFragileMageHero(targetUnit) || targetRanged) {
                    mult = 0.18; // Don't put Bloodlust/First Strike/Fire Shield on a back-row mage or pure archer!
                } else if (share >= 0.25) {
                    mult = 1.30;
                } else if (share < 0.08 && sum.allyAliveStacks >= 3) {
                    mult = 0.16;
                }
            }
            break;

        case SpellClass::SingleRangedBuff:
            if (isFriendly) {
                if (spellId == 115) { // Precision
                    mult = (targetRanged && share >= 0.15) ? 1.48 : 0.15;
                } else { // Blur
                    if (sum.enemyRangedStacks == 0) mult = 0.20;
                    else if (share >= 0.22 || targetHero) mult = 1.28;
                    else if (share < 0.08) mult = 0.18;
                }
            }
            break;

        case SpellClass::SingleDebuff:
            if (!isFriendly) {
                if (share >= 0.25 || targetHero) {
                    mult = (spellId == 141 || spellId == 105 || spellId == 23 || spellId == 185) ? 1.35 : 1.18;
                } else if (share < 0.08 && sum.enemyAliveStacks >= 3) {
                    mult = 0.18; // Don't waste Slow/Curse/Weakness on tiny decoys!
                }
            }
            break;

        case SpellClass::DirectDamage:
            if (!isFriendly) {
                mult = ComputeTargetThreatMultiplier(sum, targetUnit, true);
            }
            break;

        case SpellClass::LowUtility:
            if ((spellId == 20 || spellId == 40 || (spellId >= 117 && spellId <= 121)) && !sum.enemyHasMageWithMana) {
                mult = 0.18; // Don't cast Magic Ward when enemy has no mage!
            } else {
                mult = 0.35;
            }
            break;

        default:
            break;
    }

    // Mop-up mana conservation: save expensive spells when battle is already won!
    if (IsMopUpBattle(sum) && manaCost >= 5) {
        mult *= 0.38;
    }

    if (g_cfg.debugLog && g_evalLogCount < 25 && (mult > 1.35 || mult < 0.40)) {
        ++g_evalLogCount;
        Log("CombatAI SingleSpell id=%d cost=%d share=%.2f mult=%.2f (%.1f -> %.1f)",
            spellId, manaCost, share, mult, *pScore, (*pScore) * mult);
    }

    *pScore *= mult;
}

extern "C" void __cdecl OnCombatAiMassSpellEval(void* bf, void* spell, double* pScore) {
    if (!g_cfg.betterCombatAi) return;
    if (!IsValidPtr(bf) || !IsValidPtr(spell) || !pScore || !std::isfinite(*pScore) || *pScore <= 0.0) return;

    void* casterUnit = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(spell) + 0x2C);
    int spellId      = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(spell) + 0x34);
    if (!IsValidPtr(casterUnit)) return;

    int mySide = GetUnitSide(casterUnit);
    if (!IsAiControlledSide(bf, mySide)) return;

    BattlefieldSummary sum = AnalyzeBattlefield(bf, mySide);
    int manaCost = GetSpellManaCost(spellId);
    SpellClass sc = ClassifySpell(spellId);
    double mult = 1.0;

    switch (sc) {
        case SpellClass::MassBuff:
            // Mass Haste (87), Mass Bless (80), Bloodfrenzy (12), Prayer (114), Celestial Armor (29), etc.
            if (sum.allyAliveStacks >= 4) mult = 1.72;
            else if (sum.allyAliveStacks == 3) mult = 1.48;
            else if (sum.allyAliveStacks == 2) mult = 1.22;
            else mult = 0.72; // Don't waste Mass Buff on 1 lonely unit
            // Extra weight on top-tier game-changers
            if (spellId == 87 || spellId == 80 || spellId == 114 || spellId == 29 || spellId == 12) {
                mult *= 1.12;
            }
            break;

        case SpellClass::MassDebuff:
            // Mass Slow (96), Mass Curse (82), Mass Weakness (100), Cloud of Confusion (19), Unholy Song (34)
            if (sum.enemyAliveStacks >= 4) mult = 1.75;
            else if (sum.enemyAliveStacks == 3) mult = 1.50;
            else if (sum.enemyAliveStacks == 2) mult = 1.22;
            else mult = 0.68;
            if (spellId == 96 || spellId == 82 || spellId == 100 || spellId == 19) {
                mult *= 1.14;
            }
            break;

        case SpellClass::MassRangedBuff:
            if (spellId == 90) { // Mass Precision
                if (sum.allyRangedStacks >= 2) mult = 1.55;
                else if (sum.allyRangedStacks == 1) mult = 1.05;
                else mult = 0.15; // Zero ranged allies -> never cast Mass Precision!
            } else { // Mass Blur (127)
                if (sum.enemyRangedStacks >= 2 && sum.allyAliveStacks >= 3) mult = 1.50;
                else if (sum.enemyRangedStacks == 0) mult = 0.15;
            }
            break;

        case SpellClass::MassAntiRanged: // Mass Forgetfulness (52)
            if (sum.enemyRangedStacks >= 2) mult = 1.75;
            else if (sum.enemyRangedStacks == 1) mult = 1.10;
            else mult = 0.12;
            break;

        case SpellClass::MassHealOrDispel:
            if (sum.allyAliveStacks >= 3 && (spellId == 30 || spellId == 88)) {
                mult = 1.30;
            }
            break;

        case SpellClass::HighSummon:
            mult = 1.32;
            if (spellId == 171 || spellId == 170 || spellId == 164 || spellId == 176 || spellId == 18 || spellId == 126) {
                mult = 1.45; // Phoenix, Mantis, Faerie Dragon, Water Elemental, Phantom Image, Raise Vampires
            }
            break;

        case SpellClass::LowSummon:
            // Only valuable early or when army is small; don't spam sprites when huge stacks are fighting!
            if (sum.allyTotalPower > 4500.0 && sum.enemyTotalPower > 4500.0) mult = 0.62;
            else mult = 1.08;
            break;

        case SpellClass::AoEDamage:
            if (sum.enemyAliveStacks >= 3 || sum.enemyHasHero) {
                mult = 1.24;
            }
            break;

        case SpellClass::LowUtility:
            if ((spellId >= 91 && spellId <= 94) && !sum.enemyHasMageWithMana) {
                mult = 0.18;
            } else {
                mult = 0.35;
            }
            break;

        default:
            break;
    }

    if (IsMopUpBattle(sum) && manaCost >= 5) {
        mult *= 0.42;
    }

    if (g_cfg.debugLog && g_evalLogCount < 25 && (mult > 1.35 || mult < 0.40)) {
        ++g_evalLogCount;
        Log("CombatAI MassSpell id=%d cost=%d ally=%d enemy=%d mult=%.2f (%.1f -> %.1f)",
            spellId, manaCost, sum.allyAliveStacks, sum.enemyAliveStacks, mult, *pScore, (*pScore) * mult);
    }

    *pScore *= mult;
}

// ============================================================================
// Minimal Naked Assembly Trampolines (preserving ALL registers & FPU state)
// ============================================================================

// At call 0x005DFBC0 (stdcall/thiscall: ecx=action, [esp+4]=double score, [esp+12]=key1, [esp+16]=key2, [esp+20]=type)
__attribute__((naked)) void Hook_CombatAiMeleeAdd() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        // Stack layout after pushal(32) + pushfl(4) = +36 bytes:
        // [esp+36] = retAddr
        // [esp+40] = double rawScore (8 bytes)
        // [esp+48] = targetKey
        // [esp+52] = attackerKey
        "movl 52(%%esp), %%eax\n\t"
        "lea 40(%%esp), %%edx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiMeleeEval\n\t"
        "addl $12, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $0x005DFBC0\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void Hook_CombatAiRangedSingleAdd() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        "movl 52(%%esp), %%eax\n\t"
        "lea 40(%%esp), %%edx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiRangedSingleEval\n\t"
        "addl $12, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $0x005DFBC0\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void Hook_CombatAiSpellSingleAdd() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        "lea 40(%%esp), %%edx\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiSpellSingleEval\n\t"
        "addl $8, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $0x005DFBC0\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) void Hook_CombatAiMoveAdd() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        "movl 52(%%esp), %%eax\n\t"
        "lea 40(%%esp), %%edx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiMoveEval\n\t"
        "addl $12, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $0x005DFBC0\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// Entry of 0x005DFC30: original 7 bytes are `6A FF 68 E0 6A 92 00`
// Stack on entry: [esp+0]=retAddr, [esp+4]=bf, [esp+8]=t_spell*, [esp+12]=flag, [esp+16]=double rawScore
__attribute__((naked)) void Hook_SpellActionCtor1() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        // After pushal(32)+pushfl(4) = +36:
        // bf       = [esp+40]
        // spell    = [esp+44]
        // &score   = esp+52
        "lea 52(%%esp), %%eax\n\t"
        "movl 44(%%esp), %%edx\n\t"
        "movl 40(%%esp), %%ecx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiMassSpellEval\n\t"
        "addl $12, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $-1\n\t"
        "pushl $0x00926AE0\n\t"
        "pushl $0x005DFC37\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// Entry of 0x005DFE00: original 7 bytes are `6A FF 68 30 6B 92 00`
__attribute__((naked)) void Hook_SpellActionCtor2() {
    asm volatile(
        "pushal\n\t"
        "pushfl\n\t"
        "lea 52(%%esp), %%eax\n\t"
        "movl 44(%%esp), %%edx\n\t"
        "movl 40(%%esp), %%ecx\n\t"
        "pushl %%eax\n\t"
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "call _OnCombatAiMassSpellEval\n\t"
        "addl $12, %%esp\n\t"
        "popfl\n\t"
        "popal\n\t"
        "pushl $-1\n\t"
        "pushl $0x00926B30\n\t"
        "pushl $0x005DFE07\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

} // anonymous namespace

bool InstallCombatAiHooks() {
    static const uint8_t expMelee[]  = { 0xE8, 0xA0, 0xBB, 0xFF, 0xFF };
    static const uint8_t expRanged[] = { 0xE8, 0x87, 0x87, 0xFF, 0xFF };
    static const uint8_t expSpell1[] = { 0xE8, 0x09, 0x85, 0xFF, 0xFF };
    static const uint8_t expMove[]   = { 0xE8, 0x24, 0x94, 0xFF, 0xFF };
    static const uint8_t expCtor1[]  = { 0x6A, 0xFF, 0x68, 0xE0, 0x6A, 0x92, 0x00 };
    static const uint8_t expCtor2[]  = { 0x6A, 0xFF, 0x68, 0x30, 0x6B, 0x92, 0x00 };

    if (!CheckBytes(kMeleeAddCall, expMelee, sizeof(expMelee)) ||
        !CheckBytes(kRangedSingleCall, expRanged, sizeof(expRanged)) ||
        !CheckBytes(kSpellSingleCall, expSpell1, sizeof(expSpell1)) ||
        !CheckBytes(kMoveAddCall, expMove, sizeof(expMove)) ||
        !CheckBytes(kSpellActionCtor1, expCtor1, sizeof(expCtor1)) ||
        !CheckBytes(kSpellActionCtor2, expCtor2, sizeof(expCtor2))) {
        Log("ERROR: Combat AI hook byte signatures did not match! Skipping Combat AI overhaul.");
        return false;
    }

    PatchCall(kMeleeAddCall, reinterpret_cast<void*>(&Hook_CombatAiMeleeAdd));
    PatchCall(kRangedSingleCall, reinterpret_cast<void*>(&Hook_CombatAiRangedSingleAdd));
    PatchCall(kSpellSingleCall, reinterpret_cast<void*>(&Hook_CombatAiSpellSingleAdd));
    PatchCall(kMoveAddCall, reinterpret_cast<void*>(&Hook_CombatAiMoveAdd));
    PatchJmp(kSpellActionCtor1, reinterpret_cast<void*>(&Hook_SpellActionCtor1), 7);
    PatchJmp(kSpellActionCtor2, reinterpret_cast<void*>(&Hook_SpellActionCtor2), 7);

    Log("Combat AI Overhaul (ai_combat.cpp) installed (BetterCombatAI=%d, AutoCombat=%d).",
        g_cfg.betterCombatAi ? 1 : 0, g_cfg.applyCombatAiToAutoCombat ? 1 : 0);
    return true;
}

} // namespace h4mod
