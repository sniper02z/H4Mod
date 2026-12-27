# H4Mod + H4Rus — Heroes of Might and Magic IV Enhancement Mod & Open Russian Localization

[![Release](https://img.shields.io/github/v/release/sniper02z/H4Mod)](https://github.com/sniper02z/H4Mod/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

> **🇷🇺 [Читать описание и инструкцию по установке на русском](#-русская-версия--установка-и-описание)**

**H4Mod v1.4** is a native x86 C++ quality-of-life, AI overhaul, level-up skill choice, and Quick Combat mod for **Heroes of Might and Magic IV** — verified byte-for-byte on both **GOG Complete 3.0 (`heroes4.exe`)** and **Equilibris 3.51 (`h4mod.exe`)**, loaded cleanly via a `VERSION.dll` proxy with **zero `.exe` patching** and **100% compatibility with Heroes4GL (OpenGL/FSR wrapper)**.

Bundled with **H4Rus**, a lightweight (~600 KB) open-source Russian localization with compact custom Cyrillic bitmap fonts (`Palatino Linotype`), grammatical-case-aware `%placeholder` templates, canonical HoMM 4 terminology, full Equilibris 3.51 balance preservation, and a **1-click in-game language switcher** (`Mods → H4Mod: Language / Язык`) that never overwrites original game files.

> Companion project (Random Map Generator for HoMM 4): **[H4RMG-Studio](https://github.com/sniper02z/H4RMG-Studio)**.

---

## Features (EN)

### Combat & Quick Combat (`combat_hooks.cpp`, `qc_mechanics.cpp`)
- **Retry / Fight Manually `[X]` Button:** Reject Quick Combat losses on the native Combat Results dialog (click red `[X]` or press `Esc`) to replay the battle manually with zero losses or mana spent.
- **Silent Turbo Auto-Combat Simulation (Optional):** Enable `QuickCombatViaAutoCombat=1` (or toggle in `Mods → H4Mod: Quick Combat & UI`) to resolve Quick Combat silently on the **real tactical hex battlefield** with real spells, `BetterCombatAI`, muted combat SFX (music continues undisturbed), a live army-HP progress bar (`QUICK COMBAT 0%..99%`), full portraits, and 1-click `[✓]` Accept / `[X]` Fight Manually.
- **Accurate 1D Quick Combat Formulas:** Fixes 3DO's Tactics Defense inversion bug (vanilla divided your own attack by your own defense!), adds Tactics Speed/Movement and Leadership/Morale bonuses (with Equilibris scaling), and protects fragile Mage heroes in the back row.
- **Guaranteed Per-Hero XP Display:** Always shows exact per-hero XP (`Hero1 - X`, `Hero2 - Y`) in Quick Combat and after retreats/surrenders in Equilibris.

### Separate AI Overhaul Modules (`ai_combat.cpp`, `ai_adventure.cpp`)
- **Better Combat AI (`ai_combat.cpp`):** Fast `<0.1 ms` 1-ply tactical evaluator — focuses enemy Tacticians, Mages with mana, and dangerous shooters; boosts Mass Buffs/Debuffs & hard CC/high-tier summons; suppresses wasteful spells on 1-unit fodder; conserves mana during mop-up; protects fragile AI Mages behind allied frontline stacks. Optional toggle to apply to Human Auto-Combat as well.
- **Better Adventure AI (`ai_adventure.cpp`):** Fixes 3DO's vanilla Leadership bug in `ArmyHeroMult`, adds Mage & Tactician+Mage combo synergy, adds Lanchester concentration scoring to prevent weird army splitting, and lets you configure `MaxAiHeroesPerArmy` (`2`, `3`, or `4`).

### UI, Level-Up, Audio & Localization (`skill_tree.cpp`, `panel_menu.cpp`, `equi_ui.cpp`, `H4Rus`)
- **Level-Up Skill Choice Modes (`skill_tree.cpp`):** Switch live in `Mods → H4Mod: Level-Up Skill Choice` (`[LevelUp] SkillChoiceMode=0|1|2`) between:
  - **Standard (3):** Untouched vanilla HoMM 4 level-up dialog.
  - **Extended (6):** Up to 6 eligible skills simultaneously in a clean `2×3` native grid (keeping vanilla class weights for slots 1–3, the left Current Skills panel, native golden selection frame, live Advanced Class preview, and native RMB skill descriptions).
  - **All Skills:** Full `9×4` grid of all 36 skills inside the native level-up window with 5 rank pips (`I–V`), emerald/cyan eligible highlights, native ornate golden selection frame, live class/HP/damage preview, 2×LMB quick confirm, and native RMB descriptions — strictly respecting **map-disabled skills** (marked dimmed with a red `×`), the 5-branch cap, and engine prerequisites.
- **Live Heroes4GL `Mods` Menu Integration:** Every toggle is injected directly into Heroes4GL's top menu bar (`Mods`), takes effect **immediately without restarting**, and persists to `H4Mod.ini`.
- **Exact Creature Quantity Ranges (`EN` & `RU`):** Appends exact HoMM 4 engine thresholds to vague stack sizes: `Few (1-4)`, `Several (5-9)`, `Band (10-19)`, `Dozens (20-49)`, `Scores (50-99)`, `Company (100-249)`, `Hundreds (250-499)`, `Host (500-999)`, `Legion (1000-2499)`, `Thousands (2500+)` (and Russian `Мало (1-4)`..`Тысячи (2500+)`).
- **Simultaneous SFX Overlap Fix:** Deduplicates identical sound effects triggered within `120 ms` (e.g., High Morale on 7 stacks at battle start), eliminating ear-splitting audio clipping while keeping music and ambient loops intact.
- **Equilibris 3.51 Game Menu Buttons:** Adds clickable **Necromancy** and **Summoning** (`Alt+E`) menus directly into the native Adventure Screen `Game Menu` for mouse-only play.
- **1-Click Language Switcher (`English` / `Русский H4Rus`):** Non-destructive in-memory redirect to `data\h4rus.h4r` (Complete 3.0) or `data\h4rus_eq.h4r` (Equilibris 3.51) — works seamlessly alongside **Heroes4GL FSR** without touching `heroes4.exe` or original `.h4r` files.

---

## Installation (EN)

1. Download **`H4Mod_v1.4_with_H4Rus.zip`** (and optionally **`Heroes4GL_1.51_FSR_NIS_Mod.zip`** for modern OpenGL/FSR graphics + top `Mods` menu) from [Releases](https://github.com/sniper02z/H4Mod/releases).
2. Extract into your HoMM 4 root folder (next to `heroes4.exe` for GOG Complete 3.0 or `h4mod.exe` for Equilibris 3.51). Do **not** replace `heroes4.exe` / `h4mod.exe`.
3. Launch the game! Toggle any feature live via **`Mods`** in the top bar (or edit `H4Mod.ini`).
   - Switch language via **`Mods → H4Mod: Language / Язык → Русский (H4Rus)`** (or set `Language=ru` in `H4Mod.ini`).

### Optional Companion: Heroes4GL 1.51 — AMD FSR & NVIDIA NIS Shader Mod
- **Credits:** Based on the original **Heroes4GL 1.51** OpenGL wrapper by **Verok (Verokster)** — all credit for the wrapper itself belongs to Verokster. Adds **AMD FSR 1.0 (EASU + RCAS)** and **NVIDIA NIS** upscaling/interpolation shaders.
- **Recommended preset:** `Image → Upscaling → None` (or `AMD FSR x2`) + `Image → Interpolation → AMD FSR EASU or RCAS`, `Display → Renderer → Auto / OpenGL 3`, `Options → Cold CPU (ON)`.
- **Equilibris 3.51 note:** Do not switch editions inside `Mods → Versions Mod` (or delete `mods/versions.mod`).

---

## 🇷🇺 Русская версия — Установка и описание

**H4Mod v1.4 + H4Rus** — мод улучшений геймплея, расширенной прокачки, умного ИИ и открытый русский перевод для **Героев Меча и Магии IV**. Работает и на **GOG Complete 3.0 (`heroes4.exe`)**, и на **Equilibris 3.51 (`h4mod.exe`)**, не патча `.exe` и полностью совместим с графическим враппером **Heroes4GL (FSR)**.

### Простая установка (шаг за шагом)

1. Перейдите на страницу **[Релизы (Releases)](https://github.com/sniper02z/H4Mod/releases)** и скачайте:
   - **`H4Mod_v1.4_with_H4Rus.zip`** — сам мод + открытый русификатор `H4Rus` (обязательно).
   - **`Heroes4GL_1.51_FSR_NIS_Mod.zip`** — враппер для современной чёткой графики (AMD FSR / NVIDIA NIS) и верхней панели **`Mods`** (настоятельно рекомендуется!).
2. Распакуйте оба архива прямо в **корневую папку игры** (туда, где лежит `heroes4.exe` для GOG Complete или `h4mod.exe` для Equilibris 3.51), подтвердив слияние папок `data` и `mods`.
   - ⚠️ **Не заменяйте** оригинальный `heroes4.exe` / `h4mod.exe` никакими старыми русификаторами — иначе перестанут работать и `Heroes4GL`, и `H4Mod`!
   - *(Для Equilibris 3.51: не переключайте версии в `Mods → Versions Mod`, либо просто удалите файл `mods\versions.mod`.)*
3. Запустите игру как обычно!
4. **Как включить русский язык:**
   - В верхнем меню окна откройте **`Mods` → `H4Mod: Language / Язык` → `Русский (H4Rus)`** и подтвердите перезапуск игры.
   - *(Если вы ставите без `Heroes4GL` — просто откройте файл `H4Mod.ini` Блокнотом и поменяйте `Language=en` на `Language=ru`.)*
5. **Рекомендуемые настройки графики в `Heroes4GL` (верхнее меню):**
   - `Display → Renderer → Auto` (или `OpenGL 3`)
   - `Image → Upscaling → None` (максимум FPS) или `AMD FSR x2` (красивее картинка)
   - `Image → Interpolation → AMD FSR (EASU)` (мягкое слгаживание) или AMD FSR + (RCAS) (максимальная четкость)
   - `Options → Cold CPU` — включить (снижает нагрузку на процессор)

*(Если нужен **только русификатор** без `H4Mod` — скачайте `H4Rus_Standalone_v1.0.zip` и скопируйте `Complete_3.0\data\new.h4r` для GOG Complete 3.0 или `Equilibris_3.51\data\new_mod.h4r` для Equilibris 3.51 в папку `data\` игры.)*

### Что добавляет мод (все опции переключаются на лету в меню `Mods`)

- **Расширенный выбор навыков при повышении уровня (`Mods → H4Mod: Выбор навыков при повышении`):** 3 режима, переключаемых на лету без перезапуска игры — **Стандарт (3)**, **Расширенный (6 навыков сеткой `2×3`)** и **Все навыки (полная сетка `9×4` всех 36 навыков)** прямо внутри родного окна повышения уровня с родной золотой рамкой, 5 индикаторами ступеней, живым превью нового класса, описанием по ПКМ и подтверждением по двойному ЛКМ. Строго соблюдаются **ограничения самой карты** (запрещённые картой навыки затемнены и помечены красным `×`), лимит 5 основных ветвей и требования ступеней.
- **Быстрый бой с переигровкой `[X]`:** на экране итогов быстрого боя появляется красная кнопка **`[X]`** (или `Esc`) — если потери не устраивают, жмите `[X]` и переигрывайте бой вручную без потерь и траты маны.
- **Тихий турбо-автобой (`Mods → H4Mod: Быстрый бой и интерфейс → Симулировать быстрый бой через Автобой`):** быстрый бой честно просчитывается на реальной тактической арене с умным ИИ, без звуков боя (музыка играет дальше), с живой полоской прогресса по оставшемуся здоровью армий (`QUICK COMBAT 0%..99%`), родными портретами, точным опытом по каждому герою и выбором `[✓]` Принять / `[X]` Сразиться вручную.
- **Умный боевой ИИ (`BetterCombatAI`):** фокусит вражеских тактиков, магов и стрелков, грамотно использует массовые баффы/дебаффы и контроль, бережёт ману на добивании и прикрывает своих хрупких магов за спинами воинов. Можно отдельно включить и для автобоя игрока.
- **Умный ИИ на карте приключений (`BetterAdventureAI`):** исправляет баг оригинального Лидерства, учит ИИ ценить связки Тактик + Маг, убирает глупое дробление армий и позволяет задать лимит героев ИИ в одной армии (`2`, `3` или `4`).
- **Точные диапазоны численности (`1-4`, `5-9`...):** прямо к надписям численности добавляются точные пороги из движка игры: `Мало (1-4)`, `Немного (5-9)`, `Группа (10-19)`, `Дюжины (20-49)`, `Десятки (50-99)`, `Свора (100-249)`, `Сотни (250-499)`, `Много (500-999)`, `Полчища (1000-2499)`, `Тысячи (2500+)`.
- **Фикс громкого наложения звуков:** убирает оглушительный перегруз и хрип, когда одинаковый звук срабатывает сразу на нескольких стеках одновременно (например, высокая мораль в начале боя).
- **Точный опыт по героям:** всегда показывает заработанный опыт (включая делёжку на каждого героя в быстром бою и после отступлений в Equilibris).
- **Кнопки Некромантии и Призыва Equilibris в `Game Menu`:** удобно вызывать мышкой без `Alt+E`.
- **Открытый русификатор `H4Rus`:** ~600 КБ, аккуратные кириллические шрифты `Palatino Linotype`, привычная терминология HoMM 4, правильные падежи в игровых шаблонах и 100% сохранение баланса Equilibris 3.51.

> **Благодарность:** опциональный графический враппер `Heroes4GL_1.51_FSR_NIS_Mod.zip` основан на оригинальном **Heroes4GL 1.51** от **Verok (Verokster)** — все права и благодарность за сам OpenGL-враппер принадлежат ему; в нашу сборку добавлены только шейдеры AMD FSR 1.0 (EASU + RCAS) и NVIDIA NIS.

---

## Building from Source

### H4Mod (`src/H4Mod`)
Requires [Zig 0.14+](https://ziglang.org/):

```powershell
# Clean Release build (DebugLog=0 by default)
powershell -ExecutionPolicy Bypass -File src\H4Mod\build.ps1 -ZigExe path\to\zig.exe

# Debug build (DebugLog=1 by default, writes H4Mod.log)
powershell -ExecutionPolicy Bypass -File src\H4Mod\build.ps1 -DebugLog -ZigExe path\to\zig.exe
```

### H4Rus (`src/H4Rus`)
Requires Python 3.10+:

```powershell
python src\H4Rus\translate_h4.py --pack-only
```

## License
MIT License. See [LICENSE](LICENSE).
