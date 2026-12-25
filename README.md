# H4Mod + H4Rus — Heroes of Might and Magic IV Enhancement Mod & Open Russian Localization

[![Release](https://img.shields.io/github/v/release/sniper02z/H4Mod)](https://github.com/sniper02z/H4Mod/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**H4Mod v1.3** is a native x86 C++ quality-of-life, AI overhaul, and Quick Combat mod for **Heroes of Might and Magic IV** — verified byte-for-byte on both **GOG Complete 3.0 (`heroes4.exe`)** and **Equilibris 3.51 (`h4mod.exe`)**, loaded cleanly via a `VERSION.dll` proxy with **zero `.exe` patching** and **100% compatibility with [Heroes4GL](https://github.com/sniper02z/H4RMG-Studio) (OpenGL/FSR wrapper)**.

Bundled with **H4Rus**, a lightweight (~600 KB) open-source Russian localization with compact custom Cyrillic bitmap fonts (`Palatino Linotype`), grammatical-case-aware `%placeholder` templates, canonical HoMM 4 terminology, full Equilibris 3.51 balance preservation, and a **1-click in-game language switcher** (`Mods → H4Mod: Language / Язык`) that never overwrites original game files.

> Looking for a modern Random Map Generator & Heroes4GL FSR wrapper for HoMM 4? Check out our companion project: **[H4RMG-Studio](https://github.com/sniper02z/H4RMG-Studio)**.

---

## Features / Возможности

### Combat & Quick Combat (`combat_hooks.cpp`, `qc_mechanics.cpp`)
- **Retry / Fight Manually `[X]` Button:** Reject Quick Combat losses on the native Combat Results dialog (click red `[X]` or press `Esc`) to replay the battle manually with zero losses or mana spent.
- **Silent Turbo Auto-Combat Simulation (Optional):** Enable `QuickCombatViaAutoCombat=1` (or toggle in `Mods → H4Mod: Quick Combat & UI`) to resolve Quick Combat silently on the **real tactical hex battlefield** with real spells, `BetterCombatAI`, muted combat SFX (music continues undisturbed), a live army-HP progress bar (`QUICK COMBAT 0%..99%`), full portraits, and 1-click `[✓]` Accept / `[X]` Fight Manually.
- **Accurate 1D Quick Combat Formulas:** Fixes 3DO's Tactics Defense inversion bug (vanilla divided your own attack by your own defense!), adds Tactics Speed/Movement and Leadership/Morale bonuses (with Equilibris scaling), and protects fragile Mage heroes in the back row.
- **Guaranteed Per-Hero XP Display:** Always shows exact per-hero XP (`Hero1 - X`, `Hero2 - Y`) in Quick Combat and after retreats/surrenders in Equilibris.

### Separate AI Overhaul Modules (`ai_combat.cpp`, `ai_adventure.cpp`)
- **Better Combat AI (`ai_combat.cpp`):** Fast `<0.1 ms` 1-ply tactical evaluator — focuses enemy Tacticians, Mages with mana, and dangerous shooters; boosts Mass Buffs/Debuffs & hard CC/high-tier summons; suppresses wasteful spells on 1-unit fodder; conserves mana during mop-up; protects fragile AI Mages behind allied frontline stacks. Optional toggle to apply to Human Auto-Combat as well.
- **Better Adventure AI (`ai_adventure.cpp`):** Fixes 3DO's vanilla Leadership bug in `ArmyHeroMult`, adds Mage & Tactician+Mage combo synergy, adds Lanchester concentration scoring to prevent weird army splitting, and lets you configure `MaxAiHeroesPerArmy` (`2`, `3`, or `4`).

### UI, Audio & Localization (`panel_menu.cpp`, `equi_ui.cpp`, `H4Rus`)
- **Live Heroes4GL `Mods` Menu Integration:** Every toggle is injected directly into Heroes4GL's top menu bar (`Mods`), takes effect **immediately without restarting**, and persists to `H4Mod.ini`.
- **Exact Creature Quantity Ranges (`EN` & `RU`):** Appends exact HoMM 4 engine thresholds to vague stack sizes: `Few (1-4)`, `Several (5-9)`, `Band (10-19)`, `Dozens (20-49)`, `Scores (50-99)`, `Company (100-249)`, `Hundreds (250-499)`, `Host (500-999)`, `Legion (1000-2499)`, `Thousands (2500+)` (and Russian equivalents `Мало (1-4)`..`Тысячи (2500+)`).
- **Simultaneous SFX Overlap Fix:** Deduplicates identical sound effects triggered within `120 ms` (e.g., High Morale on 7 stacks at battle start), eliminating ear-splitting audio clipping while keeping music and ambient loops intact.
- **Equilibris 3.51 Game Menu Buttons:** Adds clickable **Necromancy** and **Summoning** (`Alt+E`) menus directly into the native Adventure Screen `Game Menu` for mouse-only play.
- **1-Click Language Switcher (`English` / `Русский H4Rus`):** Non-destructive in-memory redirect to `data\h4rus.h4r` (Complete 3.0) or `data\h4rus_eq.h4r` (Equilibris 3.51) — works seamlessly alongside **Heroes4GL FSR** without touching `heroes4.exe` or original `.h4r` files.

---

## Installation / Установка

1. Download **`H4Mod_v1.3_with_H4Rus.zip`** from [Releases](https://github.com/sniper02z/H4Mod/releases).
2. Extract into your HoMM 4 folder (next to `heroes4.exe` for GOG Complete 3.0 or `h4mod.exe` for Equilibris 3.51):
   - `VERSION.dll`
   - `H4Mod.dll`
   - `H4Mod.ini`
   - `data/h4rus.h4r` *(Complete 3.0)* and `data/h4rus_eq.h4r` *(Equilibris 3.51)*
3. Launch the game as usual! Configure all options live from the top bar **`Mods`** menu (with Heroes4GL) or by editing `H4Mod.ini`.
   - To switch to Russian: **`Mods → H4Mod: Language / Язык → Русский (H4Rus)`** (or set `Language=ru` in `H4Mod.ini`).

*(If you only want the standalone Russian localization without H4Mod, download **`H4Rus_Standalone_v1.0.zip`** from Releases and copy `data/new.h4r` for Complete 3.0 or `data/new_mod.h4r` for Equilibris 3.51.)*

### Optional Companion: Heroes4GL 1.51 — AMD FSR & NVIDIA NIS Shader Mod
- **`Heroes4GL_1.51_FSR_NIS_Mod.zip`** is also attached to [Releases](https://github.com/sniper02z/H4Mod/releases) as an optional companion package (required to get the top-bar **`Mods`** menu for live `H4Mod` settings!).
- **Credits:** Based on the original **Heroes4GL 1.51** OpenGL wrapper by **Verok (Verokster)** — all credit for the wrapper itself belongs to Verokster. This community shader mod adds **AMD FSR 1.0 (EASU + RCAS)** and **NVIDIA NIS** upscaling/interpolation shaders on top of Heroes4GL 1.51.
- **Recommended preset:** `Image → Upscaling → None` (or `AMD FSR x2`) + `Image → Interpolation → AMD FSR + RCAS`, `Display → Renderer → Auto / OpenGL 3`, `Options → Cold CPU (ON)`.
- **Note for Equilibris 3.51 users:** Do not switch editions inside `Mods → Versions Mod` (or remove `mods/versions.mod`).

---

## Building from Source

### H4Mod (`src/H4Mod`)
Requires [Zig 0.14+](https://ziglang.org/) (used as a zero-setup 32-bit x86 Windows C++17 cross-compiler):

```powershell
# Clean Release build (DebugLog=0 by default)
powershell -ExecutionPolicy Bypass -File src\H4Mod\build.ps1 -ZigExe path\to\zig.exe

# Debug build (DebugLog=1 by default, writes H4Mod.log)
powershell -ExecutionPolicy Bypass -File src\H4Mod\build.ps1 -DebugLog -ZigExe path\to\zig.exe
```

### H4Rus (`src/H4Rus`)
Requires Python 3.10+:

```powershell
# Repack Complete 3.0 & Equilibris 3.51 archives from cached translations + polish overrides
python src\H4Rus\translate_h4.py --pack-only
```

---

## Compatibility
- **Heroes of Might and Magic IV: Complete 3.0** (GOG / retail `heroes4.exe`) — **Verified**
- **Equilibris 3.51** (`h4mod.exe`) — **Verified**
- **Heroes4GL 1.51+ / FSR Wrapper** (`DDRAW.dll`) — **Fully compatible**
- Every binary hook verifies exact byte signatures before patching and aborts safely on unsupported executables.

## License
MIT License. See [LICENSE](LICENSE).
