#!/usr/bin/env python3
"""
H4Rus UI Length-Budget & Canonical Short-Term Polish Pass (fix_ui_lengths.py)

Fixes every UI label (buttons, menus, tabs, skill names, spell short names,
building names, creature abilities, quantity tiers) that exceeds the narrow
HoMM 4 UI box width, using an explicit per-string character budget AND classic
Russian HoMM 4 terminology.
"""

import concurrent.futures
import json
import os
import re
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Dict, List

sys.path.insert(0, str(Path(__file__).resolve().parent))
import translate_h4 as t

# Compact, crisp HoMM 4 quantity tiers (4-7 chars so they fit cleanly inside the 58px portrait ribbon
# even together with "(1-4)", "(100-249)", etc.!)
QUANTITY_OVERRIDES = {
    "few.creatures":           "мало",
    "few.a.creatures":         "мало",
    "few.the.creatures":       "мало",
    "several.creatures":       "немного",
    "several.a.creatures":     "немного",
    "several.the.creatures":   "немного",
    "band.creatures":          "отряд",
    "band.a.creatures":        "отряд",
    "band.the.creatures":      "отряд",
    "dozens.creatures":        "десятки",
    "dozens.a.creatures":      "десятки",
    "dozens.the.creatures":    "десятки",
    "scores.creatures":        "толпа",
    "scores.a.creatures":      "толпа",
    "scores.the.creatures":    "толпа",
    "company.creatures":       "сотня",
    "company.a.creatures":     "сотня",
    "company.the.creatures":   "сотня",
    "hundreds.creatures":      "сотни",
    "hundreds.a.creatures":    "сотни",
    "hundreds.the.creatures":  "сотни",
    "host.creatures":          "орда",
    "host.a.creatures":        "орда",
    "host.the.creatures":      "орда",
    "legion.creatures":        "легион",
    "legion.a.creatures":      "легион",
    "legion.the.creatures":    "легион",
    "thousands.creatures":     "тьма",
    "thousands.a.creatures":   "тьма",
    "thousands.the.creatures": "тьма",
}

UI_FIT_PROMPT = """Ты опытный локализатор интерфейсов компьютерных игр (эксперт по Heroes of Might and Magic IV).
Проблема: русский текст в кнопках, вкладках, названиях навыков, заклинаний, построек и заголовках HoMM 4 ВЫЛЕЗАЕТ за узкие рамки оригинального UI!

ТВОЯ ЗАДАЧА: сократить и отполировать каждую строку так, чтобы она:
1. СТРОГО укладывалась в заданный лимит `max_chars` (или была максимально близка к длине английского оригинала `en`, не превышая `max_chars`!).
2. Звучала естественно, понятно и по-русски — в привычной классической терминологии HoMM 4 (как привыкли русскоязычные игроки).
3. НЕ теряла смысл, НЕ искажала переменные `%...` и сохраняла горячие клавиши `&` (если есть в `en`).

ПРИМЕРЫ ПРАВИЛЬНОГО СОКРАЩЕНИЯ ПОД УЗКИЙ UI:
- "Multiplayer" (max 14) -> "Сетевая игра" (НЕ «Многопользовательская игра»!)
- "Join" (max 7) -> "Войти" (НЕ «Присоединиться»!)
- "Join Game" (max 12) -> "Войти в игру"
- "Browse LAN" (max 13) -> "Поиск в LAN"
- "Lan" (max 6) -> "LAN" или "Сеть"
- "Lan (IPX)" (max 12) -> "Сеть (IPX)"
- "Retire" (max 9) -> "Сдаться" или "Уйти"
- "Load Saved" (max 13) -> "Загрузить"
- "Army Speed" (max 13) -> "Скор. армий" или "Ход армий"
- "Enemy Speed" (max 14) -> "Скор. врагов" или "Ход врагов"
- "Pyre" (max 7) -> "Костёр" (НЕ «Погребальный костёр»!)
- "Volcanic, Hot" (max 16) -> "Вулкан, горяч."
- "Volcanic, Cool" (max 17) -> "Вулкан, остывш."
- "Normal Melee" (max 15) -> "Обычный удар"
- "Ranged Attack" (max 16) -> "Дальняя атака"
- "Move Army Up" (max 15) -> "Армию вверх"
- "Computer Only Teams" (max 23) -> "Команды только ИИ"
- "Computer Only Players" (max 26) -> "Игроки только ИИ"
- "Cast %spell_name here." (max 27) -> "Колдовать %spell_name."
- "Move %the_creatures here." (max 31) -> "Переместить сюда: %the_creatures"
- Навыки (`table.skills.h4d` Name): используй короткое классическое `Бой` (вместо «Ратное дело»), `Ближ. бой` (вместо «Рукопашный бой»), `Сопр. магии`, `Навигация`, `Казначейство`, и короткие уровни `Основы`, `Продв.`, `Эксперт`, `Мастер`, `Грандмастер` / `Гранд.` — например:
  * "Basic Melee" (max 14) -> "Основы рукоп." или "Баз. ближ. бой"
  * "Expert Melee" (max 15) -> "Эксп. ближ. боя"
  * "Grandmaster Magic Resistance" -> "Гранд. сопр. магии"
- Заклинания (`spell_short`, col 2): максимально кратко, чтобы влезло на узкую строку в книге заклинаний (`Mass Slow` -> `Общ. замедл.`, `Dragon Strength` -> `Сила дракона`, `Terrain Walk` -> `Проходимость`).

СТРОГО:
- Сохраняй ВСЕ `%...` переменные буква-в-букву!
- Верни ТОЛЬКО валидный JSON вида {"translations": {"0": "...", "1": "...", ...}} для всех ключей.
"""


def collect_overflow_targets(complete_entries, equi_entries, cache, overrides):
    seen = set()
    items = []

    def scan(entries):
        for name, _dp, dec, _fl, _ex in entries:
            fl = name.lower()
            if fl not in t.TABLE_SCHEMA:
                continue
            sr, col_specs, kc = t.TABLE_SCHEMA[fl]
            rows, _tail = t.parse_h4d_table(dec)
            for r in range(sr, len(rows)):
                row = rows[r]
                rk = row[kc].decode("cp1252", errors="replace").strip() if kc < len(row) else ""
                if not rk:
                    continue
                for c, tag in col_specs:
                    if tag in ("desc", "story"):
                        continue
                    if c >= len(row):
                        continue
                    en = row[c].decode("cp1252", errors="replace")
                    if not t.needs_translation(en) or "\n" in en:
                        continue
                    if not (2 <= len(en) <= 30):
                        continue
                    # Skip quantity rows (handled explicitly via QUANTITY_OVERRIDES)
                    if fl == "strings.text.h4d" and rk in QUANTITY_OVERRIDES:
                        continue

                    ov_key = t.make_override_key(fl, rk, c, en)
                    if ov_key in seen:
                        continue
                    seen.add(ov_key)
                    cur_ru = overrides.get(ov_key) or cache.get(t.make_cache_key(tag, en), en)

                    # Strict UI budget:
                    # - Very short labels (<= 8 chars): allow +3 chars (e.g. Join(4)->7, Pyre(4)->7, Few(3)->6)
                    # - Medium UI labels (9..30 chars): allow max(len+3, len*1.25)
                    budget = max(len(en) + 3, int(len(en) * 1.25))
                    # For spell_short (col 2 in table.spells.h4d), cap tightly at max(len+2, 16)
                    if tag == "spell_short":
                        budget = min(budget, max(len(en) + 2, 15))
                    # Also include skill names that still use verbose "Ратное дело" / "Рукопашный бой"
                    verbose_skill = (fl == "table.skills.h4d" and c == 1 and ("ратн" in cur_ru.lower() or "рукопашн" in cur_ru.lower() or "сопротивлен" in cur_ru.lower() or len(cur_ru) > budget))
                    if len(cur_ru) > budget or verbose_skill:
                        items.append((ov_key, name, rk[:40], tag, en, cur_ru, budget))

    scan(complete_entries)
    scan(equi_entries)
    return items


def main():
    api_key = os.environ.get("OPENROUTER_API_KEY", "").strip()
    if not api_key:
        print("ERROR: OPENROUTER_API_KEY not set!", file=sys.stderr)
        sys.exit(1)

    complete_entries = t.read_h4r(t.COMPLETE_TEXT_H4R)
    equi_entries = [e for e in t.read_h4r(t.EQUI_H4R) if e[0].lower() in t.TABLE_SCHEMA]
    cache = json.loads(t.CACHE_PATH.read_text(encoding="utf-8"))
    overrides = json.loads(t.OVERRIDES_PATH.read_text(encoding="utf-8")) if t.OVERRIDES_PATH.exists() else {}

    # 1. Apply crisp compact quantity overrides immediately for both Complete & Equilibris
    qty_applied = 0
    for entries in (complete_entries, equi_entries):
        for name, _dp, dec, _fl, _ex in entries:
            if name.lower() != "strings.text.h4d":
                continue
            rows, _ = t.parse_h4d_table(dec)
            for row in rows:
                if len(row) >= 2:
                    rk = row[0].decode("cp1252", errors="replace").strip()
                    if rk in QUANTITY_OVERRIDES:
                        en = row[1].decode("cp1252", errors="replace")
                        ov_k = t.make_override_key("strings.text.h4d", rk, 1, en)
                        overrides[ov_k] = QUANTITY_OVERRIDES[rk]
                        qty_applied += 1
    print(f"Applied {qty_applied} compact quantity tier overrides (мало/немного/отряд/десятки/толпа/сотня/сотни/орда/легион/тьма).")

    targets = collect_overflow_targets(complete_entries, equi_entries, cache, overrides)
    print(f"Found {len(targets)} over-length UI labels to tighten.")

    # Batch into ~35 items per batch
    batches = [targets[i:i + 35] for i in range(0, len(targets), 35)]
    lock = threading.Lock()
    stats = {"in": 0, "out": 0, "cost": 0.0, "improved": 0, "fit": 0}
    model = "google/gemini-3.1-pro-preview"

    def run_batch(batch):
        payload = {}
        for i, (_ov, fn, rk, tag, en, cur, budget) in enumerate(batch):
            payload[str(i)] = {
                "file": fn,
                "key": rk,
                "tag": tag,
                "en": en,
                "cur_ru": cur,
                "max_chars": budget,
            }
        body = {
            "model": model,
            "temperature": 0.15,
            "max_tokens": 5000,
            "reasoning": {"effort": "low"},
            "response_format": {"type": "json_object"},
            "messages": [
                {"role": "system", "content": UI_FIT_PROMPT},
                {"role": "user", "content": "Сократи эти UI-строки до <= max_chars с классической терминологией HoMM 4. Верни ТОЛЬКО JSON {\"translations\": {\"0\": \"...\", ...}}:\n\n" + json.dumps(payload, ensure_ascii=False)},
            ],
        }
        data = json.dumps(body).encode("utf-8")
        for attempt in range(4):
            try:
                req = urllib.request.Request(
                    "https://openrouter.ai/api/v1/chat/completions",
                    data=data,
                    headers={
                        "Authorization": f"Bearer {api_key}",
                        "Content-Type": "application/json",
                        "HTTP-Referer": "https://github.com/sniper02z/H4Mod",
                        "X-Title": "H4Rus UI Fit Pass",
                    },
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=90) as resp:
                    rj = json.loads(resp.read().decode("utf-8"))
                u = rj.get("usage", {})
                c = rj["choices"][0]["message"]["content"].strip()
                if c.startswith("```"):
                    c = re.sub(r"^```[a-zA-Z]*\s*", "", c)
                    c = re.sub(r"\s*```$", "", c)
                tm = json.loads(c)
                tm = tm.get("translations", tm)
                with lock:
                    stats["in"] += int(u.get("prompt_tokens", 0))
                    stats["out"] += int(u.get("completion_tokens", 0))
                    stats["cost"] += float(u.get("cost", 0.0) or 0.0)
                    for i, (ov_k, _fn, _rk, tag, en, cur, budget) in enumerate(batch):
                        val = tm.get(str(i))
                        if not isinstance(val, str) or not val.strip():
                            continue
                        ru = t.sanitize_cp1251(val.strip())
                        if t.extract_placeholders(en) != t.extract_placeholders(ru):
                            continue
                        if tag in ("cr_sg", "cr_pl") and en and en[0].islower() and ru:
                            ru = ru[0].lower() + ru[1:]
                        ru.encode("cp1251")
                        # Accept if shorter or changed meaningfully without growing longer
                        if len(ru) <= len(cur) or ru != cur:
                            overrides[ov_k] = ru
                            if ru != cur:
                                stats["improved"] += 1
                            if len(ru) <= budget:
                                stats["fit"] += 1
                return True
            except Exception as e:
                time.sleep(2.5 * (attempt + 1))
                if attempt == 3:
                    print(f"  [WARN] batch failed: {e}", flush=True)
        return False

    t0 = time.time()
    done = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as ex:
        futs = [ex.submit(run_batch, b) for b in batches]
        for fut in concurrent.futures.as_completed(futs):
            done += 1
            fut.result()
            if done % 3 == 0 or done == len(batches):
                print(f"  UI-Fit: {done}/{len(batches)} batches | improved={stats['improved']} fit_budget={stats['fit']}/{len(targets)} | cost=${stats['cost']:.3f} | {time.time()-t0:.0f}s", flush=True)

    tmp = t.OVERRIDES_PATH.with_suffix(".tmp")
    tmp.write_text(json.dumps(overrides, ensure_ascii=False, indent=0), encoding="utf-8")
    os.replace(tmp, t.OVERRIDES_PATH)
    print(f"Saved {len(overrides):,} overrides -> repacking H4R archives with condensed fonts!")

    sys.argv = ["translate_h4.py", "--pack-only"]
    t.main()


if __name__ == "__main__":
    main()
