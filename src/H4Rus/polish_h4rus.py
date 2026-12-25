#!/usr/bin/env python3
"""
H4Rus Literary & Grammatical-Case Polish Pass (polish_h4rus.py)

Fixes the two classic pitfalls of HoMM 4 localization:
1. Context-aware homonyms (e.g. Hero Class 'General' -> 'Генерал', NOT 'Общие';
   UI buttons, tabs, terrain, combat verbs translated strictly according to file + section + keyword).
2. Russian grammatical case agreement for ALL engine %placeholder substitutions!
   HoMM 4 ALWAYS substitutes %creatures, %creature_name, %the_creatures, %the_guards,
   %object_name, %artifact_name, %building_name, %spell_name, %material, %hero_class,
   %town_name strictly in NOMINATIVE CASE (именительный падеж, e.g. 'минотавры', 'разбойник').
   Every template string is carefully rephrased so the nominative substitution reads
   100% grammatically natural in Russian (passive voice, colon constructions, gender-neutral %hero_name).

Writes exact context-keyed overrides to src/H4Rus/polish_overrides.json and repacks both H4R archives.
"""

import argparse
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
from typing import Dict, List, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parent))
import translate_h4 as t

POLISH_PROMPT = """Ты ведущий редактор и локализатор классических стратегий, доводящий русский перевод Heroes of Might and Magic IV до уровня идеального студийного издания.

Тебе дан JSON-список строк с их точным КОНТЕКСТОМ (`file`, `section`, `key`), английским оригиналом (`en`) и черновым русским переводом (`draft`).

ДВЕ ГЛАВНЫЕ ЗАДАЧИ РЕДАКТУРЫ:

1. ГРАММАТИЧЕСКИЕ ПАДЕЖИ ПОДСТАНОВОК `%...` (САМОЕ ВАЖНОЕ!):
   Движок HoMM 4 подставляет значения вместо `%creatures`, `%Creatures`, `%creature_name`, `%Creature_name`, `%the_creatures`, `%the_guards`, `%object_name`, `%artifact_name`, `%building_name`, `%spell_name`, `%Spell_name`, `%Spell_Name`, `%material`, `%hero_class`, `%town_name`, `%reward_list` ВСЕГДА В ИМЕНИТЕЛЬНОМ ПАДЕЖЕ!
   Примеры реальных подстановок движка:
   - `%creatures` = «минотавры», «разбойники», «чёрные драконы», «отряд кентавры»
   - `%creature_name` = «минотавр», «разбойник», «минотавры»
   - `%object_name` = «Заброшенная шахта», «Лагерь разбойников», «Алтарь Силы»
   - `%artifact_name` = «Огнеупорные сапоги», «Флакон связующей жидкости»
   - `%material` = «Золото», «Дерево», «Самоцветы»
   - `%hero_name` = имя героя (МОЖЕТ БЫТЬ КАК МУЖЧИНОЙ, ТАК И ЖЕНЩИНОЙ!)

   ПОЭТОМУ ЗАПРЕЩЕНО оставлять конструкции, требующие винительного/родительного/творительного падежа прямо перед `%...`!
   Переформулируй предложения грамотно, естественно и по-русски — с помощью пассивного залога, активного подлежащего, двоеточия или родового слова:
   - ПЛОХО: «Здесь можно нанять %creatures.» (в игре выйдет: «Здесь можно нанять минотавры»)
   - ХОРОШО: «Здесь могут быть наняты %creatures.» или «Здесь доступны для найма: %creatures.»
   - ПЛОХО: «Эта %object_name охраняется %creatures.»
   - ХОРОШО: «Этот объект (%object_name) охраняют %creatures.»
   - ПЛОХО: «Здесь не осталось %creature_name.»
   - ХОРОШО: «Здесь больше нет желающих присоединиться (%creature_name). Зайдите через неделю.»
   - ПЛОХО: «Атаковать %creature_name\nна %damage урона»
   - ХОРОШО: «Атака: %creature_name\nУрон: %damage»
   - ПЛОХО: «У вас недостаточно %material, чтобы нанять...»
   - ХОРОШО: «Недостаточно ресурса (%material), чтобы нанять...»
   - ПЛОХО: «%hero_name стал %hero_class %level уровня.» (плохо для женщин-героев + творительный падеж!)
   - ХОРОШО: «%hero_name получает класс «%hero_class» (%level-й уровень).»
   - ПЛОХО: «Вы нашли %artifact_name.» (часто норм для неодушевлённых, но для «Кольчуга» выйдет «Вы нашли Кольчуга»!)
   - ХОРОШО: «Вы находите артефакт «%artifact_name».» или «Находка: %artifact_name.»
   - ПЛОХО: «Плата за проход — %creature_name» -> ХОРОШО! (именительный падеж!)
   - ПЛОХО: «Ваш союзник может нанять здесь %creature_name.» -> ХОРОШО: «Для вашего союзника здесь доступны: %creature_name.»
   - ПЛОХО: «%hero_name может воскресить %creatures.» -> ХОРОШО: «%hero_name может поднять отряд: %creatures.»
   - ПЛОХО: «Свойства %type_name» -> ХОРОШО: «Свойства: %type_name»

2. ТОЧНЫЙ КОНТЕКСТ КОРОТКИХ СЛОВ И ОМОНИМОВ:
   Смотри на `file`, `section` и `key`!
   - `section="Hero Class names"`, `key="general"`, `en="General"` -> СТРОГО `"Генерал"` (никогда не «Общие»!)
   - `key="few.the.creatures"`, `en="the few"` -> `"несколько"` (убирай уродливые кальки вроде «эти несколько», «эти немного», «этот отряд» — в русском «эти несколько» звучит неестественно, просто «несколько» / «немного» / «группа» / «отряд» / «сотни» / «легион»!).
   - Короткие кнопки и метки в редакторе (`&Player:` -> `&Игрок:`, НЕ `&Игроком:`!).
   - Сохраняй `&` перед буквой горячей клавиши в диалогах редактора, если `&` есть в оригинале.
   - Если черновик `draft` УЖЕ идеальный и не имеет проблем с падежами/контекстом — оставь его без изменений!

СТРОГИЕ ПРАВИЛА ФОРМАТА:
1. ВСЕ переменные `%...` должны остаться АБСОЛЮТНО без изменения букв, регистра и количества!
2. Сохраняй `\\n` в начале/конце/середине строки, если они есть в `en`.
3. Верни ТОЛЬКО валидный JSON вида:
   {"translations": {"0": "...", "1": "...", ...}}
   для ВСЕХ ключей входного объекта.
"""

PH_RE = re.compile(r"%[A-Za-z_][A-Za-z0-9_]*")


def collect_polish_targets(complete_entries, equi_entries, cache: Dict[str, str]):
    """
    Collects every cell that needs grammatical-case / context-homonym review:
    1. ALL cells containing any %placeholder across all tables.
    2. ALL cells in strings.Text.h4d (short UI/classes/combat/quantities <= 60 chars) &
       table.Interface.h4d (col 2 balloon text <= 40 chars) &
       strings.campaign_editor.dialogs.h4d (short labels <= 35 chars that have homonyms or bad cases).
    """
    seen_ov = set()
    targets = []  # (ov_key, file_name, section, row_key, col, tag, en, draft)

    def scan(entries):
        for name, _dpath, dec, _flags, _extra in entries:
            fl = name.lower()
            if fl not in t.TABLE_SCHEMA:
                continue
            start_row, col_specs, key_col = t.TABLE_SCHEMA[fl]
            rows, _tail = t.parse_h4d_table(dec)
            sec = ""
            for r in range(start_row, len(rows)):
                row = rows[r]
                rk = row[key_col].decode("cp1252", errors="replace").strip() if key_col < len(row) else ""
                if not rk:
                    # Track section header comment (column 1 or column 0/1 in Adventure Object)
                    for ci in (1, 0):
                        if ci < len(row):
                            s = row[ci].decode("cp1252", errors="replace").strip()
                            if s:
                                sec = s
                                break
                    continue
                # For Adventure Object, column 0 is Major Type (e.g. abandoned_mine, dragon_city)
                row_sec = sec
                if fl == "table.adventure object.h4d" and len(row) > 0:
                    mtype = row[0].decode("cp1252", errors="replace").strip()
                    if mtype:
                        row_sec = mtype

                for c, tag in col_specs:
                    if c >= len(row):
                        continue
                    en = row[c].decode("cp1252", errors="replace")
                    if not t.needs_translation(en):
                        continue
                    has_ph = bool(PH_RE.search(en))
                    is_short_ui = (
                        (fl == "strings.text.h4d" and len(en) <= 75)
                        or (fl == "table.interface.h4d" and c == 2 and len(en) <= 45)
                        or (fl == "strings.campaign_editor.dialogs.h4d" and len(en) <= 35)
                    )
                    if not (has_ph or is_short_ui):
                        continue

                    ov_key = t.make_override_key(fl, rk, c, en)
                    if ov_key in seen_ov:
                        continue
                    seen_ov.add(ov_key)
                    ck = t.make_cache_key(tag, en)
                    draft = cache.get(ck, en)
                    targets.append((ov_key, name, row_sec[:32], rk[:42], c, tag, en, draft, has_ph))

    scan(complete_entries)
    scan(equi_entries)
    return targets


def build_polish_batches(items, max_items=32, max_chars=4500):
    batches = []
    cur = []
    cur_chars = 0
    for it in items:
        ln = len(it[6]) + len(it[7]) + 40
        if cur and (len(cur) >= max_items or cur_chars + ln > max_chars):
            batches.append(cur)
            cur = []
            cur_chars = 0
        cur.append(it)
        cur_chars += ln
    if cur:
        batches.append(cur)
    return batches


class PolishClient:
    def __init__(self, api_key: str, model: str):
        self.api_key = api_key
        self.model = model
        self.lock = threading.Lock()
        self.prompt_tokens = 0
        self.completion_tokens = 0
        self.cost_usd = 0.0

    def polish_batch(self, batch) -> Dict[int, str]:
        payload = {}
        for i, (_ov, fn, sec, rk, _c, tag, en, draft, _hp) in enumerate(batch):
            payload[str(i)] = {
                "file": fn,
                "section": sec,
                "key": rk,
                "tag": tag,
                "en": en,
                "draft": draft,
            }

        user_msg = (
            "Отредактируй и улучши русские переводы (особенно падежи перед %переменными и точный контекст коротких слов). "
            "Верни ТОЛЬКО JSON {\"translations\": {\"0\": \"...\", ...}} для всех элементов:\n\n"
            + json.dumps(payload, ensure_ascii=False)
        )

        body = {
            "model": self.model,
            "temperature": 0.15,
            "max_tokens": 6000,
            "reasoning": {"effort": "low"},
            "response_format": {"type": "json_object"},
            "messages": [
                {"role": "system", "content": POLISH_PROMPT},
                {"role": "user", "content": user_msg},
            ],
        }
        data = json.dumps(body).encode("utf-8")

        last_err = None
        for attempt in range(4):
            try:
                req = urllib.request.Request(
                    "https://openrouter.ai/api/v1/chat/completions",
                    data=data,
                    headers={
                        "Authorization": f"Bearer {self.api_key}",
                        "Content-Type": "application/json",
                        "HTTP-Referer": "https://github.com/sniper02z/H4Mod",
                        "X-Title": "H4Rus Studio Polish",
                    },
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=90) as resp:
                    rj = json.loads(resp.read().decode("utf-8"))

                usage = rj.get("usage", {})
                with self.lock:
                    self.prompt_tokens += int(usage.get("prompt_tokens", 0))
                    self.completion_tokens += int(usage.get("completion_tokens", 0))
                    self.cost_usd += float(usage.get("cost", 0.0) or 0.0)

                content = rj["choices"][0]["message"]["content"].strip()
                if content.startswith("```"):
                    content = re.sub(r"^```[a-zA-Z]*\s*", "", content)
                    content = re.sub(r"\s*```$", "", content)
                parsed = json.loads(content)
                tm = parsed.get("translations", parsed)
                if not isinstance(tm, dict):
                    raise ValueError("Missing translations dict")

                out: Dict[int, str] = {}
                for i, (_ov, _fn, _sec, _rk, _c, tag, en, _draft, _hp) in enumerate(batch):
                    val = tm.get(str(i))
                    if not isinstance(val, str) or not val.strip():
                        continue
                    ru = t.sanitize_cp1251(val)
                    if t.extract_placeholders(en) != t.extract_placeholders(ru):
                        continue
                    if tag in ("cr_sg", "cr_pl") and en and en[0].islower() and ru:
                        ru = ru[0].lower() + ru[1:]
                    lead_nl = len(en) - len(en.lstrip("\n"))
                    trail_nl = len(en) - len(en.rstrip("\n"))
                    if lead_nl > 0 and not ru.startswith("\n" * lead_nl):
                        ru = ("\n" * lead_nl) + ru.lstrip("\n")
                    if trail_nl > 0 and not ru.endswith("\n" * trail_nl):
                        ru = ru.rstrip("\n") + ("\n" * trail_nl)
                    ru.encode("cp1251")
                    out[i] = ru

                if out:
                    return out
                raise ValueError("0 items validated")

            except Exception as e:
                detail = ""
                if isinstance(e, urllib.error.HTTPError):
                    try:
                        detail = " | " + e.read().decode("utf-8", errors="replace")[:250]
                    except Exception:
                        pass
                last_err = f"{e}{detail}"
                time.sleep(2.5 * (attempt + 1))

        raise RuntimeError(f"Polish batch failed: {last_err}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ph-model", default="google/gemini-3.1-pro-preview", help="Flagship model for %placeholder grammar polish")
    ap.add_argument("--ui-model", default="google/gemini-3-flash-preview", help="Fast model for short UI/homonym polish")
    ap.add_argument("--workers", type=int, default=6)
    args = ap.parse_args()

    api_key = os.environ.get("OPENROUTER_API_KEY", "").strip()
    if not api_key:
        print("ERROR: OPENROUTER_API_KEY not set!", file=sys.stderr)
        sys.exit(1)

    complete_entries = t.read_h4r(t.COMPLETE_TEXT_H4R)
    equi_entries = [e for e in t.read_h4r(t.EQUI_H4R) if e[0].lower() in t.TABLE_SCHEMA]
    cache = json.loads(t.CACHE_PATH.read_text(encoding="utf-8"))

    overrides: Dict[str, str] = {}
    if t.OVERRIDES_PATH.exists():
        overrides = json.loads(t.OVERRIDES_PATH.read_text(encoding="utf-8"))
        print(f"Loaded existing polish_overrides.json: {len(overrides):,} entries")

    targets = collect_polish_targets(complete_entries, equi_entries, cache)
    ph_targets = [x for x in targets if x[8]]
    ui_targets = [x for x in targets if not x[8]]
    print(f"Total polish targets: {len(targets):,} ({len(ph_targets):,} with %placeholders, {len(ui_targets):,} short UI/classes/homonyms)")

    lock = threading.Lock()
    def save_overrides():
        tmp = t.OVERRIDES_PATH.with_suffix(".tmp")
        tmp.write_text(json.dumps(overrides, ensure_ascii=False, indent=0), encoding="utf-8")
        os.replace(tmp, t.OVERRIDES_PATH)

    def run_group(label, group_items, model_name, max_items, max_chars):
        client = PolishClient(api_key, model_name)
        changed_total = 0
        for pass_num in (1, 2):
            todo = [x for x in group_items if x[0] not in overrides]
            if not todo:
                break
            mi = max_items if pass_num == 1 else 10
            mc = max_chars if pass_num == 1 else 1600
            batches = build_polish_batches(todo, max_items=mi, max_chars=mc)
            print(f"\n=== [{label}] Pass {pass_num}: {len(todo)} items in {len(batches)} batches (model={model_name}) ===", flush=True)
            t0 = time.time()
            done_b = 0

            def work(b):
                res = client.polish_batch(b)
                ch = 0
                with lock:
                    for idx, ru in res.items():
                        ov_k = b[idx][0]
                        draft = b[idx][7]
                        overrides[ov_k] = ru
                        if ru != draft:
                            ch += 1
                    save_overrides()
                return len(res), ch

            with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
                futs = [ex.submit(work, b) for b in batches]
                for fut in concurrent.futures.as_completed(futs):
                    done_b += 1
                    try:
                        _n, ch = fut.result()
                        changed_total += ch
                    except Exception as e:
                        print(f"  [WARN] batch {done_b}/{len(batches)}: {e}", flush=True)
                    if done_b % 4 == 0 or done_b == len(batches):
                        print(
                            f"  [{label}] {done_b}/{len(batches)} batches | improved={changed_total} | "
                            f"tokens={client.prompt_tokens:,}in/{client.completion_tokens:,}out | "
                            f"cost=${client.cost_usd:.3f} | {time.time()-t0:.0f}s",
                            flush=True,
                        )
        return changed_total, client.cost_usd

    ch1, cost1 = run_group("PLACEHOLDERS", ph_targets, args.ph_model, max_items=30, max_chars=4500)
    ch2, cost2 = run_group("UI_HOMONYMS",  ui_targets, args.ui_model, max_items=55, max_chars=4500)
    print(f"\nPolish complete! Improved {ch1} placeholder strings (${cost1:.3f}) + {ch2} UI/class strings (${cost2:.3f}).")

    # Immediately repack both Complete 3.0 and Equilibris 3.51 H4R archives!
    print("\nRepacking Complete 3.0 & Equilibris 3.51 H4R archives...")
    sys.argv = ["translate_h4.py", "--pack-only"]
    t.main()


if __name__ == "__main__":
    main()
