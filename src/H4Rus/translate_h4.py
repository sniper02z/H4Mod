#!/usr/bin/env python3
"""
H4Rus - Clean, open-source Russian localization builder for Heroes of Might and Magic IV
(GOG Complete 3.0 + Equilibris 3.51) via OpenRouter.

- Parses binary HoMM 4 .h4d string/data tables preserving EVERY keyword, numeric balance
  column, flag, and binary-search tail byte-for-byte.
- Translates ONLY human-readable text columns with a consistent HoMM 4 glossary,
  strict placeholder (%s, %d, %creature_name, etc.) verification, and CP1251 validation.
- Resumable persistent JSON cache (translation_cache.json) + parallel worker pool.
- Packs ready-to-drop .h4r archives combining clean Cyrillic bitmap fonts + translated tables:
    * dist/H4Rus/Complete_3.0/data/new.h4r
    * dist/H4Rus/Equilibris_3.51/data/new_mod.h4r

Usage:
    set OPENROUTER_API_KEY=YOUR_OPENROUTER_API_KEY
    python translate_h4.py [--model google/gemini-2.5-pro] [--workers 6] [--pack-only]
"""

import argparse
import collections
import concurrent.futures
import gzip
import json
import os
import re
import struct
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Dict, List, Tuple, Optional

# ============================================================================
# Paths & Schema
# ============================================================================
COMPLETE_TEXT_H4R = Path(r"D:\games\HoMM 4 Complete\data\text.h4r")
EQUI_H4R          = Path(r"D:\games\HoMM 4+equilibris\data\equi.h4r")
CYR_FONTS_H4R     = Path(r"D:\Downloads\h4project\dist\Cyrillic_Font_Patch\new.h4r")

PROJECT_ROOT      = Path(r"D:\Downloads\h4project")
WORK_DIR          = PROJECT_ROOT / "src" / "H4Rus"
CACHE_PATH        = WORK_DIR / "translation_cache.json"
OVERRIDES_PATH    = WORK_DIR / "polish_overrides.json"
DIST_ROOT         = PROJECT_ROOT / "dist" / "H4Rus"

# filename_lower -> (start_row, [(col_index, context_tag), ...], key_col_index)
# Only rows where row[key_col_index].strip() != "" are translated.
TABLE_SCHEMA: Dict[str, Tuple[int, List[Tuple[int, str]], int]] = {
    "strings.text.h4d":                    (0, [(1, "ui")], 0),
    "strings.campaign_editor.dialogs.h4d": (0, [(1, "editor")], 0),
    "strings.campaign_editor.text.h4d":    (0, [(1, "editor")], 0),
    "strings.intro voice over text.h4d":   (1, [(1, "story")], 0),
    "table.adventure object.h4d":          (1, [(4, "adv_obj")], 3),
    "table.artifacts.h4d":                 (2, [(2, "art_name"), (3, "art_article"), (7, "desc"), (8, "story"), (9, "story")], 0),
    "table.buildings.h4d":                 (1, [(1, "bldg_name"), (9, "desc")], 0),
    "table.creature_abilities.h4d":        (1, [(1, "abil_name"), (2, "desc")], 0),
    "table.creatures.h4d":                 (2, [(1, "cr_sg"), (2, "cr_sg"), (3, "cr_pl"), (4, "cr_pl"), (26, "desc"), (27, "desc")], 0),
    "table.heroes.h4d":                    (1, [(1, "hero_name"), (4, "story")], 0),
    "table.interface.h4d":                 (1, [(2, "ui"), (3, "desc")], 0),
    "table.random_names.h4d":              (1, [(1, "place_name")], 0),
    "table.skills.h4d":                    (1, [(1, "skill_name"), (2, "desc")], 0),
    "table.spells.h4d":                    (2, [(1, "spell_name"), (2, "spell_short"), (33, "desc"), (34, "story"), (35, "ui"), (36, "ui")], 0),
}

# Pure-placeholder regex (matches HoMM 4 variables like %creature_name, %damage_low, %s, %d, %1, %% etc.)
PLACEHOLDER_RE = re.compile(r"%%|%[A-Za-z_][A-Za-z0-9_]*|%[0-9]*\.?[0-9]*[sdifuoxX]")

SYSTEM_PROMPT = """Ты профессиональный литературный переводчик классических фэнтези-RPG и эксперт по Heroes of Might and Magic IV (Герои Меча и Магии IV).
Переводишь оригинальные английские тексты игры на естественный, живой, грамотный русский язык (с буквой «ё» там, где она нужна, в духе классических фэнтези-стратегий).

СТРОГИЕ ПРАВИЛА ФОРМАТА (КРИТИЧНО!):
1. ВСЕ переменные/плейсхолдеры вида %creature_name, %hero_name, %damage, %damage_low, %damage_high, %Spell_Name, %spell_name, %amount, %object_name, %s, %d, %% и любые слова на % ОСТАВЛЯЙ АБСОЛЮТНО БЕЗ ИЗМЕНЕНИЙ (ни одной буквы и регистра менять нельзя!).
2. Сохраняй все переносы строк \\n ровно в том же стиле. Если строка начинается или заканчивается на \\n — сохрани это.
3. НЕ добавляй лишних кавычек или пояснений. Возвращай ТОЛЬКО валидный JSON вида:
   {"translations": {"0": "...", "1": "...", ...}}
   где каждый строковый ключ совпадает с индексом входного элемента.
4. Особые теги контекста:
   - [cr_sg]: название существа в ЕДИНСТВЕННОМ числе, со СТРОЧНОЙ буквы (без английских артиклей a/the!), например: "bandit" / "the bandit" -> "разбойник", "black dragon" -> "чёрный дракон".
   - [cr_pl]: название существа во МНОЖЕСТВЕННОМ числе, со СТРОЧНОЙ буквы (без артиклей!), например: "bandits" / "the bandits" -> "разбойники", "black dragons" -> "чёрные драконы".
   - [art_article]: название артефакта (убирай английские артикли a/an/the!), например: "a Vial of Binding Liquid" -> "Флакон связующей жидкости".
   - [spell_short]: максимально краткое название заклинания для узких кнопок/списков.
   - [hero_name]: красивая фэнтезийная транслитерация имени героя на русский.
   - [editor]: аккуратная техническая терминология редактора карт/кампаний HoMM 4.

ЕДИНЫЙ ГЛОССАРИЙ HoMM 4 (ПРИДЕРЖИВАЙСЯ СТРОГО):
- Мировоззрения / Фракции: Might = Сила, Life = Жизнь, Order = Порядок, Death = Смерть, Chaos = Хаос, Nature = Природа.
- Школы магии: Life Magic = Магия Жизни, Order Magic = Магия Порядка, Death Magic = Магия Смерти, Chaos Magic = Магия Хаоса, Nature Magic = Магия Природы.
- Навыки:
  * Tactics = Тактика, Offense = Нападение, Defense = Защита, Leadership = Лидерство
  * Combat = Ратное дело, Melee = Рукопашный бой, Archery = Стрельба, Magic Resistance = Сопротивление магии
  * Scouting = Разведка, Pathfinding = Поиск пути, Seamanship = Мореходство, Stealth = Скрытность
  * Nobility = Благородство, Estates = Имущество, Mining = Горное дело, Diplomacy = Дипломатия
  * Healing = Целительство, Spirituality = Духовность, Resurrection = Воскрешение
  * Enchantment = Чародейство, Wizardry = Волшебство, Charm = Очарование
  * Occultism = Оккультизм, Demonology = Демонология, Necromancy = Некромантия
  * Conjuration = Колдовство, Pyromancy = Пиромантия, Sorcery = Чары
  * Herbalism = Травничество, Meditation = Медитация, Summoning = Призыв
- Ступени навыков: Basic = Основы (или Базовый в прилагательных), Advanced = Продвинутый, Expert = Эксперт, Master = Мастер, Grandmaster = Грандмастер.
- Ресурсы: Gold = Золото, Wood = Дерево, Ore = Руда, Crystal = Кристаллы, Sulfur = Сера, Mercury = Ртуть, Gems = Самоцветы.
- Характеристики: Hit Points = Здоровье (Очки здоровья), Spell Points = Мана (Очки маны), Attack = Атака, Defense = Защита, Damage = Урон, Movement = Передвижение, Speed = Скорость, Morale = Боевой дух, Luck = Удача, Experience = Опыт.
- Существа:
  * Жизнь: Squire = оруженосец, Crossbowman = арбалетчик, Pikeman = пикинёр, Ballista = баллиста, Crusader = крестоносец, Monk = монах, Champion = чемпион, Angel = ангел, Catapult = катапульта
  * Порядок: Halfling = полурослик, Dwarf = гном, Mage = маг, Gold Golem = золотой голем, Genie = джинн, Naga = нага, Dragon Golem = драконовый голем, Titan = титан
  * Смерть: Skeleton = скелет, Imp = бес, Ghost = призрак, Cerberus = цербер, Venom Spawn = ядовитая тварь, Vampire = вампир, Devil = дьявол, Bone Dragon = костяной дракон, Dark Champion = тёмный чемпион, Gargoyle = горгулья
  * Хаос: Bandit = разбойник, Orc = орк, Medusa = медуза, Minotaur = минотавр, Efreet = ифрит, Nightmare = кошмар, Hydra = гидра, Black Dragon = чёрный дракон, Pirate = пират, Troglodyte = троглодит, Beholder = злобоглаз, Evil Eye = злой глаз, Evil Sorceress = злая чародейка, Goblin Knight = рыцарь-гоблин, Megadragon = мегадракон
  * Природа: Sprite = фея, Wolf = волк, Elf = эльф, White Tiger = белый тигр, Unicorn = единорог, Griffin = грифон, Phoenix = феникс, Faerie Dragon = волшебный дракон, Mantis = богомол, Leprechaun = лепрекон, Satyr = сатир, Water Elemental = элементаль воды, Air Elemental = элементаль воздуха, Earth Elemental = элементаль земли, Fire Elemental = элементаль огня, Waspwort = осоцвет
  * Сила: Berserker = берсерк, Centaur = кентавр, Nomad = кочевник, Harpy = гарпия, Cyclops = циклоп, Ogre Mage = огр-маг, Thunderbird = птица грома, Behemoth = чудище, Gargantuan = гаргантюа, Frenzied Gnasher = бешеный грызун, Mermaid = русалка, Sea Monster = морское чудовище, Peasant = крестьянин
- Прочее: Caravan = Караван, Garrison = Гарнизон, Artifact = Артефакт, Quest = Задание, Quick Combat = Быстрый бой, Auto Combat = Автобой.
"""

# ============================================================================
# Binary H4R & H4D Table I/O
# ============================================================================
def read_h4r(path: Path) -> List[Tuple[str, str, bytes, int, bytes]]:
    """Returns list of (name, dir_path, decompressed_bytes, flags, extra_bytes)."""
    entries = []
    with open(path, "rb") as f:
        magic = f.read(4)
        if magic != b"H4R\x05":
            raise ValueError(f"Unsupported H4R magic {magic!r} in {path}")
        idx_off = struct.unpack("<I", f.read(4))[0]
        f.seek(idx_off)
        count = struct.unpack("<I", f.read(4))[0]
        meta = []
        for _ in range(count):
            off, csz, usz, ts = struct.unpack("<4I", f.read(16))
            nl = struct.unpack("<H", f.read(2))[0]; name = f.read(nl).decode("ascii")
            pl = struct.unpack("<H", f.read(2))[0]; dpath = f.read(pl).decode("ascii", errors="replace")
            el = struct.unpack("<H", f.read(2))[0]; extra = f.read(el)
            flags = struct.unpack("<I", f.read(4))[0]
            meta.append((off, csz, usz, ts, name, dpath, extra, flags))
        for off, csz, usz, ts, name, dpath, extra, flags in meta:
            f.seek(off)
            raw = f.read(csz)
            if raw[:2] == b"\x1f\x8b":
                dec = gzip.decompress(raw)
            else:
                dec = raw
            entries.append((name, dpath, dec, flags, extra))
    return entries


def write_h4r(path: Path, entries: List[Tuple[str, str, bytes, int, bytes]]) -> None:
    """Packs entries into an official HoMM 4 H4R archive (gzip-compressed with flags=3)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    ts = int(time.time()) & 0xFFFFFFFF
    with open(path, "wb") as f:
        f.write(b"H4R\x05")
        f.write(struct.pack("<I", 0))  # placeholder for index offset
        index_records = []
        for name, dpath, dec, flags, extra in entries:
            off = f.tell()
            comp = gzip.compress(dec, compresslevel=6)
            f.write(comp)
            index_records.append((off, len(comp), len(dec), ts, name, dpath, extra, 3))
        idx_off = f.tell()
        f.write(struct.pack("<I", len(index_records)))
        for off, csz, usz, rts, name, dpath, extra, rflags in index_records:
            nb = name.encode("ascii")
            pb = dpath.encode("ascii", errors="replace")
            f.write(struct.pack("<4I", off, csz, usz, rts))
            f.write(struct.pack("<H", len(nb)) + nb)
            f.write(struct.pack("<H", len(pb)) + pb)
            f.write(struct.pack("<H", len(extra)) + extra)
            f.write(struct.pack("<I", rflags))
        f.seek(4)
        f.write(struct.pack("<I", idx_off))


def parse_h4d_table(data: bytes) -> Tuple[List[List[bytes]], bytes]:
    """Parses binary HoMM 4 table into raw byte-cells + verbatim trailing index bytes."""
    pos = 0
    num_rows = struct.unpack_from("<I", data, pos)[0]; pos += 4
    rows: List[List[bytes]] = []
    for _ in range(num_rows):
        ncols = struct.unpack_from("<H", data, pos)[0]; pos += 2
        row = []
        for _ in range(ncols):
            slen = struct.unpack_from("<H", data, pos)[0]; pos += 2
            row.append(data[pos:pos + slen])
            pos += slen
        rows.append(row)
    tail = data[pos:]
    return rows, tail


def serialize_h4d_table(rows: List[List[bytes]], tail: bytes) -> bytes:
    parts = [struct.pack("<I", len(rows))]
    for row in rows:
        parts.append(struct.pack("<H", len(row)))
        for cell in row:
            if len(cell) > 65535:
                cell = cell[:65535]
            parts.append(struct.pack("<H", len(cell)))
            parts.append(cell)
    parts.append(tail)
    return b"".join(parts)


# ============================================================================
# Normalization, Placeholder Validation & CP1251 Safety
# ============================================================================
UNICODE_NORM = {
    "\u2026": "...",   # ellipsis
    "\u2018": "'",     # left single quote
    "\u2019": "'",     # right single quote
    "\u201C": "\u00AB",# left double quote -> <<
    "\u201D": "\u00BB",# right double quote -> >>
    "\u201E": "\u00AB",# low double quote -> <<
    "\u00A0": " ",     # nbsp -> space
    "\u2011": "-",     # non-breaking hyphen
    "\u2212": "-",     # minus sign
    "\u00AD": "",      # soft hyphen
    "\u200B": "",      # zero-width space
}


def sanitize_cp1251(text: str) -> str:
    for k, v in UNICODE_NORM.items():
        if k in text:
            text = text.replace(k, v)
    # Encode/decode check; strip any stray unencodable char safely
    out_chars = []
    for ch in text:
        try:
            ch.encode("cp1251")
            out_chars.append(ch)
        except UnicodeEncodeError:
            # Replace accented Latin letters or odd punctuation gracefully
            if ch in ("é", "è", "ê", "ë"): out_chars.append("e")
            elif ch in ("á", "à", "â", "ä"): out_chars.append("a")
            elif ch in ("ó", "ò", "ô", "ö"): out_chars.append("o")
            elif ch in ("ú", "ù", "û", "ü"): out_chars.append("u")
            elif ch in ("í", "ì", "î", "ï"): out_chars.append("i")
            elif ch == "ñ": out_chars.append("n")
            elif ch == "ç": out_chars.append("c")
            else: out_chars.append("-")
    return "".join(out_chars)


def extract_placeholders(s: str) -> collections.Counter:
    return collections.Counter(PLACEHOLDER_RE.findall(s))


def needs_translation(text: str) -> bool:
    s = text.strip()
    if not s:
        return False
    # Strip placeholders; if no Latin letters remain, nothing to translate!
    stripped = PLACEHOLDER_RE.sub("", s)
    return any(("A" <= ch <= "Z") or ("a" <= ch <= "z") for ch in stripped)


def make_cache_key(tag: str, text: str) -> str:
    # Keep distinct buckets only where casing/article rules differ
    if tag in ("cr_sg", "cr_pl", "art_article", "spell_short", "hero_name"):
        return f"{tag}||{text}"
    return f"gen||{text}"


# ============================================================================
# OpenRouter Client
# ============================================================================
class OpenRouterTranslator:
    def __init__(self, api_key: str, model: str):
        self.api_key = api_key
        self.model = model
        self.lock = threading.Lock()
        self.prompt_tokens = 0
        self.completion_tokens = 0
        self.cost_usd = 0.0
        self.requests = 0

    def translate_batch(self, items: List[Tuple[str, str, str]]) -> Dict[int, str]:
        """
        items: list of (cache_key, tag, en_text)
        Returns dict[index -> validated_ru_text].
        """
        payload_items = {}
        for i, (_, tag, en_text) in enumerate(items):
            payload_items[str(i)] = {"tag": tag, "text": en_text}

        user_msg = (
            "Переведи на русский язык ВСЕ элементы JSON ниже согласно системным правилам и глоссарию HoMM 4.\n"
            "Верни ТОЛЬКО JSON-объект вида {\"translations\": {\"0\": \"...\", ...}} для всех ключей.\n\n"
            + json.dumps(payload_items, ensure_ascii=False)
        )

        body = {
            "model": self.model,
            "temperature": 0.15,
            "reasoning": {"effort": "low"},
            "response_format": {"type": "json_object"},
            "messages": [
                {"role": "system", "content": SYSTEM_PROMPT},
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
                        "X-Title": "H4Rus Open Localization",
                    },
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=60) as resp:
                    resp_json = json.loads(resp.read().decode("utf-8"))

                usage = resp_json.get("usage", {})
                with self.lock:
                    self.requests += 1
                    self.prompt_tokens += int(usage.get("prompt_tokens", 0))
                    self.completion_tokens += int(usage.get("completion_tokens", 0))
                    self.cost_usd += float(usage.get("cost", 0.0) or 0.0)

                content = resp_json["choices"][0]["message"]["content"]
                # Strip markdown code fences if a provider wraps JSON
                c_strip = content.strip()
                if c_strip.startswith("```"):
                    c_strip = re.sub(r"^```[a-zA-Z]*\s*", "", c_strip)
                    c_strip = re.sub(r"\s*```$", "", c_strip)
                parsed = json.loads(c_strip)
                trans_map = parsed.get("translations", parsed)
                if not isinstance(trans_map, dict):
                    raise ValueError("Response JSON does not contain a translations object")

                results: Dict[int, str] = {}
                for i, (_, tag, en_text) in enumerate(items):
                    val = trans_map.get(str(i))
                    if not isinstance(val, str):
                        continue
                    ru = sanitize_cp1251(val)
                    # Enforce exact placeholder match
                    if extract_placeholders(en_text) != extract_placeholders(ru):
                        continue
                    # Enforce lowercase for creature singular/plural names
                    if tag in ("cr_sg", "cr_pl") and en_text and en_text[0].islower() and ru:
                        ru = ru[0].lower() + ru[1:]
                    # Preserve leading/trailing newlines if source had them
                    lead_nl = len(en_text) - len(en_text.lstrip("\n"))
                    trail_nl = len(en_text) - len(en_text.rstrip("\n"))
                    if lead_nl > 0 and not ru.startswith("\n" * lead_nl):
                        ru = ("\n" * lead_nl) + ru.lstrip("\n")
                    if trail_nl > 0 and not ru.endswith("\n" * trail_nl):
                        ru = ru.rstrip("\n") + ("\n" * trail_nl)
                    # Verify CP1251 encode works
                    ru.encode("cp1251")
                    results[i] = ru

                if len(results) == len(items):
                    return results
                # Partial success: return what passed so caller only retries missing/failed items!
                if results:
                    return results
                raise ValueError(f"0/{len(items)} items passed validation")

            except (urllib.error.HTTPError, urllib.error.URLError, TimeoutError, ValueError, KeyError, json.JSONDecodeError) as e:
                detail = ""
                if isinstance(e, urllib.error.HTTPError):
                    try:
                        detail = " | " + e.read().decode("utf-8", errors="replace")[:300]
                    except Exception:
                        pass
                last_err = f"{e}{detail}"
                sleep_s = 2.0 * (attempt + 1)
                if isinstance(e, urllib.error.HTTPError) and e.code == 429:
                    sleep_s = 8.0 * (attempt + 1)
                time.sleep(sleep_s)

        raise RuntimeError(f"Batch failed after retries: {last_err}")


# ============================================================================
# Main Pipeline
# ============================================================================
def collect_tasks(complete_entries, equi_entries) -> List[Tuple[str, str, str]]:
    """Returns deduplicated ordered list of (cache_key, tag, en_text)."""
    seen = set()
    ordered: List[Tuple[str, str, str]] = []

    def scan(entries):
        for name, _dpath, dec, _flags, _extra in entries:
            key = name.lower()
            if key not in TABLE_SCHEMA:
                continue
            start_row, col_specs, key_col = TABLE_SCHEMA[key]
            rows, _tail = parse_h4d_table(dec)
            for r in range(start_row, len(rows)):
                row = rows[r]
                if key_col < len(row) and row[key_col].decode("cp1252", errors="replace").strip() == "":
                    continue
                for c, tag in col_specs:
                    if c >= len(row):
                        continue
                    en = row[c].decode("cp1252", errors="replace")
                    if not needs_translation(en):
                        continue
                    ck = make_cache_key(tag, en)
                    if ck not in seen:
                        seen.add(ck)
                        ordered.append((ck, tag, en))

    scan(complete_entries)
    scan(equi_entries)
    return ordered


def build_batches(missing: List[Tuple[str, str, str]], max_items: int = 45, max_chars: int = 3800) -> List[List[Tuple[str, str, str]]]:
    batches = []
    cur: List[Tuple[str, str, str]] = []
    cur_chars = 0
    for item in missing:
        ln = len(item[2])
        if cur and (len(cur) >= max_items or cur_chars + ln > max_chars):
            batches.append(cur)
            cur = []
            cur_chars = 0
        cur.append(item)
        cur_chars += ln
    if cur:
        batches.append(cur)
    return batches


def make_override_key(file_lower: str, row_key: str, col: int, en_text: str) -> str:
    return f"{file_lower}||{row_key}||{col}||{en_text}"


# HoMM 4's template formatter (0x0074FB30) passes (signed char) to MSVC isalnum(),
# which indexes negative offsets before _pctype for CP1251 bytes >= 0x80.
# In particular, Russian guillemets « (0xAB) and » (0xBB) return isalnum == TRUE,
# causing «%hero_class» or %skill_name» to be tokenized as a single unknown token
# and left UNSUBSTITUTED in-game! ASCII '"' (0x22), '.' (0x2E), etc. are 100% safe.
_GUILLEMET_PH_BOTH = re.compile(r"«(%[A-Za-z_][A-Za-z0-9_]*)»")
_GUILLEMET_PH_OPEN = re.compile(r"«(%[A-Za-z_][A-Za-z0-9_]*)")
_GUILLEMET_PH_CLOSE_PUNCT = re.compile(r"(%[A-Za-z_][A-Za-z0-9_]*)»([.,!?;:])")
_GUILLEMET_PH_CLOSE = re.compile(r"(%[A-Za-z_][A-Za-z0-9_]*)»")


def sanitize_placeholder_boundaries(text: str) -> str:
    if "%" not in text:
        return text
    text = _GUILLEMET_PH_BOTH.sub(r'"\1"', text)
    text = _GUILLEMET_PH_OPEN.sub(r'"\1', text)
    text = _GUILLEMET_PH_CLOSE_PUNCT.sub(r"\1\2»", text)
    text = _GUILLEMET_PH_CLOSE.sub(r'\1"', text)
    return text


def apply_translations_to_entries(entries, cache: Dict[str, str], overrides: Optional[Dict[str, str]] = None) -> Tuple[List[Tuple[str, str, bytes, int, bytes]], int, int]:
    out_entries = []
    translated_cells = 0
    missed_cells = 0
    overrides = overrides or {}
    for name, dpath, dec, flags, extra in entries:
        key = name.lower()
        if key not in TABLE_SCHEMA:
            continue
        start_row, col_specs, key_col = TABLE_SCHEMA[key]
        rows, tail = parse_h4d_table(dec)
        for r in range(start_row, len(rows)):
            row = rows[r]
            rk = row[key_col].decode("cp1252", errors="replace").strip() if key_col < len(row) else ""
            if key_col < len(row) and rk == "":
                continue
            for c, tag in col_specs:
                if c >= len(row):
                    continue
                en = row[c].decode("cp1252", errors="replace")
                if not needs_translation(en):
                    continue
                ov_key = make_override_key(key, rk, c, en)
                ru = overrides.get(ov_key)
                if ru is None:
                    ck = make_cache_key(tag, en)
                    ru = cache.get(ck)
                if ru is not None:
                    ru = sanitize_placeholder_boundaries(ru)
                    row[c] = ru.encode("cp1251")
                    translated_cells += 1
                else:
                    missed_cells += 1
        new_dec = serialize_h4d_table(rows, tail)
        out_entries.append((name, dpath, new_dec, flags, extra))
    return out_entries, translated_cells, missed_cells


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default="google/gemini-3-flash-preview")
    ap.add_argument("--workers", type=int, default=8)
    ap.add_argument("--pack-only", action="store_true")
    args = ap.parse_args()

    WORK_DIR.mkdir(parents=True, exist_ok=True)

    print("Loading original H4R archives...")
    complete_entries = read_h4r(COMPLETE_TEXT_H4R)
    equi_all = read_h4r(EQUI_H4R)
    equi_entries = [e for e in equi_all if e[0].lower() in TABLE_SCHEMA]
    font_entries = read_h4r(CYR_FONTS_H4R)
    print(f"  Complete text.h4r: {len(complete_entries)} entries")
    print(f"  Equilibris equi.h4r text/tables: {len(equi_entries)} entries")
    print(f"  Cyrillic fonts: {len(font_entries)} entries")

    all_tasks = collect_tasks(complete_entries, equi_entries)
    print(f"Total unique translatable strings: {len(all_tasks):,} ({sum(len(x[2]) for x in all_tasks):,} chars)")

    cache: Dict[str, str] = {}
    if CACHE_PATH.exists():
        cache = json.loads(CACHE_PATH.read_text(encoding="utf-8"))
        print(f"Loaded existing cache: {len(cache):,} entries")

    cache_lock = threading.Lock()
    def save_cache():
        tmp = CACHE_PATH.with_suffix(".tmp")
        tmp.write_text(json.dumps(cache, ensure_ascii=False, indent=0), encoding="utf-8")
        os.replace(tmp, CACHE_PATH)

    if not args.pack_only:
        api_key = os.environ.get("OPENROUTER_API_KEY", "").strip()
        if not api_key:
            print("ERROR: OPENROUTER_API_KEY environment variable is not set!", file=sys.stderr)
            sys.exit(1)

        translator = OpenRouterTranslator(api_key, args.model)

        # Up to 3 passes so any placeholder-mismatch stragglers get retried in small focused batches
        for pass_num in range(1, 4):
            missing = [t for t in all_tasks if t[0] not in cache]
            if not missing:
                break
            max_items = 60 if pass_num == 1 else (12 if pass_num == 2 else 3)
            max_chars = 5000 if pass_num == 1 else (1600 if pass_num == 2 else 800)
            batches = build_batches(missing, max_items=max_items, max_chars=max_chars)
            print(f"\n=== Pass {pass_num}: {len(missing):,} strings in {len(batches)} batches (model={args.model}, workers={args.workers}) ===")
            t0 = time.time()
            done_batches = 0
            done_strings = 0

            def run_one(batch):
                res = translator.translate_batch(batch)
                added = 0
                with cache_lock:
                    for idx, ru in res.items():
                        cache[batch[idx][0]] = ru
                        added += 1
                    save_cache()
                return added, len(batch)

            with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
                futs = [ex.submit(run_one, b) for b in batches]
                for fut in concurrent.futures.as_completed(futs):
                    done_batches += 1
                    try:
                        added, bsz = fut.result()
                        done_strings += added
                    except Exception as e:
                        print(f"  [WARN] batch {done_batches}/{len(batches)} error: {e}", flush=True)
                    if done_batches % 5 == 0 or done_batches == len(batches):
                        elapsed = time.time() - t0
                        print(
                            f"  Progress: {done_batches}/{len(batches)} batches | "
                            f"+{done_strings}/{len(missing)} strings | "
                            f"cache={len(cache)}/{len(all_tasks)} | "
                            f"tokens={translator.prompt_tokens:,}in/{translator.completion_tokens:,}out | "
                            f"cost=${translator.cost_usd:.3f} | {elapsed:.0f}s",
                            flush=True,
                        )

        still_missing = [t for t in all_tasks if t[0] not in cache]
        print(f"\nTranslation finished! Cached: {len(cache):,}/{len(all_tasks):,}, Missing: {len(still_missing)}")
        if still_missing:
            print("Sample missing (first 10):")
            for ck, tag, en in still_missing[:10]:
                print(f"  [{tag}] {en[:80]!r}")

    # ========================================================================
    # Pack Complete 3.0 (data/new.h4r + h4rus.h4r) and Equilibris 3.51 (data/new_mod.h4r + h4rus_eq.h4r)
    # ========================================================================
    overrides: Dict[str, str] = {}
    if OVERRIDES_PATH.exists():
        overrides = json.loads(OVERRIDES_PATH.read_text(encoding="utf-8"))
        print(f"Loaded polish overrides: {len(overrides):,} context-exact entries")

    print("\nPacking H4R archives...")

    # 1. Complete 3.0: Cyrillic fonts + all translated Complete 3.0 tables
    comp_trans, c_ok, c_miss = apply_translations_to_entries(complete_entries, cache, overrides)
    comp_out = DIST_ROOT / "Complete_3.0" / "data" / "new.h4r"
    comp_h4rus = DIST_ROOT / "Complete_3.0" / "data" / "h4rus.h4r"
    write_h4r(comp_out, font_entries + comp_trans)
    write_h4r(comp_h4rus, font_entries + comp_trans)
    print(f"  [Complete 3.0]    {comp_out} ({comp_out.stat().st_size:,} B) | cells={c_ok:,} ok, {c_miss} missed")

    # 2. Equilibris 3.51: Cyrillic fonts + Equilibris-overridden translated tables + remaining Complete tables
    equi_trans, e_ok, e_miss = apply_translations_to_entries(equi_entries, cache, overrides)
    equi_names_lower = {e[0].lower() for e in equi_trans}
    extra_complete = [e for e in comp_trans if e[0].lower() not in equi_names_lower]
    equi_out = DIST_ROOT / "Equilibris_3.51" / "data" / "new_mod.h4r"
    equi_h4rus = DIST_ROOT / "Equilibris_3.51" / "data" / "h4rus_eq.h4r"
    write_h4r(equi_out, font_entries + equi_trans + extra_complete)
    write_h4r(equi_h4rus, font_entries + equi_trans + extra_complete)
    print(f"  [Equilibris 3.51] {equi_out} ({equi_out.stat().st_size:,} B) | equi_cells={e_ok:,} ok, {e_miss} missed (+{len(extra_complete)} shared tables)")
    print("ALL DONE!")


if __name__ == "__main__":
    main()
