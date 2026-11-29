# SPDX-FileCopyrightText: Copyright 2026 Lichii Project
# SPDX-License-Identifier: GPL-3.0-or-later

"""Build offline lookup tables from reference dictionaries supplied by the maintainer."""

import argparse
from collections import defaultdict
import gzip
from itertools import product
from pathlib import Path
import re
import struct
import unicodedata


PINYIN_PHRASES = Path(__file__).with_name("keyboard_pinyin_phrases.tsv")


def write_dictionary(path, rows):
    records = [
        (key + "\t" + "\t".join(values)).encode("utf-8")
        for key, values in sorted(rows.items())
    ]
    offsets = [0]
    for record in records:
        offsets.append(offsets[-1] + len(record))
    with path.open("wb") as out:
        out.write(b"LKD1")
        out.write(struct.pack("<I", len(records)))
        out.write(struct.pack(f"<{len(offsets)}I", *offsets))
        out.writelines(records)
    print(f"{path.name}: {len(records):,} keys, {path.stat().st_size:,} bytes")


def read_frequencies(path):
    frequencies = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        word, _, count = line.rpartition(" ")
        if count.isdecimal():
            frequencies[word] = int(count)
    return frequencies


def english_words(path, frequencies):
    rows = {}
    for word in path.read_text(encoding="utf-8-sig").splitlines():
        word = unicodedata.normalize("NFC", word.strip()).replace("’", "'")
        if not (2 <= len(word) <= 40 and word.replace("'", "").isalpha()):
            continue
        key = word.lower()
        count = frequencies.get(key, 0)
        if key not in rows or word == key:
            rows[key] = (word, str(count))
    return rows


def pinyin_syllables(reading):
    return re.findall(r"[a-z]+", reading.lower().replace("u:", "v").replace("ü", "v"))


def pinyin_keys(syllables):
    if not syllables:
        return []
    aliases = {"".join(syllables)}
    # Standard pinyin inserts an apostrophe before an internal vowel syllable.
    for index in range(1, len(syllables)):
        if syllables[index][0] in "aeo":
            suffix = "".join(syllables[index:])
            aliases |= {
                prefix[:-len(suffix)] + "'" + suffix
                for prefix in aliases
                if prefix.endswith(suffix)
            }
    return sorted(aliases)


def abbreviated_pinyin(syllables):
    if not 2 <= len(syllables) <= 4:
        return ()
    full = "".join(syllables)
    return {
        "~" + key
        for parts in product(*[(syllable, syllable[0]) for syllable in syllables])
        if (key := "".join(parts)) != full
    }


def is_ideograph(character):
    return character == "〇" or unicodedata.name(character, "").startswith(
        ("CJK UNIFIED ", "CJK COMPATIBILITY "))


ZHUYIN_INITIALS = dict(zip(
    ("b", "p", "m", "f", "d", "t", "n", "l", "g", "k", "h", "j", "q", "x",
     "zh", "ch", "sh", "r", "z", "c", "s"),
    "ㄅㄆㄇㄈㄉㄊㄋㄌㄍㄎㄏㄐㄑㄒㄓㄔㄕㄖㄗㄘㄙ",
))
ZHUYIN_FINALS = {
    "a": "ㄚ", "o": "ㄛ", "e": "ㄜ", "eh": "ㄝ", "ê": "ㄝ", "ai": "ㄞ", "ei": "ㄟ",
    "ao": "ㄠ", "ou": "ㄡ", "an": "ㄢ", "en": "ㄣ", "ang": "ㄤ", "eng": "ㄥ", "er": "ㄦ",
    "i": "ㄧ", "ia": "ㄧㄚ", "io": "ㄧㄛ", "ie": "ㄧㄝ", "iai": "ㄧㄞ", "iao": "ㄧㄠ",
    "iu": "ㄧㄡ", "iou": "ㄧㄡ", "ian": "ㄧㄢ", "in": "ㄧㄣ", "iang": "ㄧㄤ", "ing": "ㄧㄥ",
    "u": "ㄨ", "ua": "ㄨㄚ", "uo": "ㄨㄛ", "uai": "ㄨㄞ", "ui": "ㄨㄟ", "uei": "ㄨㄟ",
    "uan": "ㄨㄢ", "un": "ㄨㄣ", "uen": "ㄨㄣ", "uang": "ㄨㄤ", "ueng": "ㄨㄥ", "ong": "ㄨㄥ",
    "v": "ㄩ", "ve": "ㄩㄝ", "van": "ㄩㄢ", "vn": "ㄩㄣ", "iong": "ㄩㄥ",
}
PINYIN_ZERO_INITIAL = {
    "yi": "i", "ya": "ia", "yo": "io", "ye": "ie", "yao": "iao", "you": "iou",
    "yan": "ian", "yin": "in", "yang": "iang", "ying": "ing", "yong": "iong",
    "yu": "v", "yue": "ve", "yuan": "van", "yun": "vn",
    "wu": "u", "wa": "ua", "wo": "uo", "wai": "uai", "wei": "uei", "wan": "uan",
    "wen": "uen", "wang": "uang", "weng": "ueng",
}
TONED_PINYIN = re.compile(r"([a-z:vüê]+)([1-5])", re.IGNORECASE)
CEDICT_ENTRY = re.compile(r"^(\S+)\s+(\S+)\s+\[{1,2}([^\]]+)\]{1,2}\s+/(.*)")
ZHUYIN_SYMBOLS = "".join(map(chr, range(ord("ㄅ"), ord("ㄩ") + 1))) + "ˉˊˇˋ˙"
ZHUYIN_KEY_BYTES = str.maketrans(ZHUYIN_SYMBOLS, "".join(map(chr, range(33, 33 + len(ZHUYIN_SYMBOLS)))))


def zhuyin_syllable(syllable):
    syllable = syllable.lower().replace("u:", "v").replace("ü", "v")
    if syllable == "r":
        return "ㄦ"
    if syllable in PINYIN_ZERO_INITIAL:
        return ZHUYIN_FINALS[PINYIN_ZERO_INITIAL[syllable]]
    initial = next((syllable[:n] for n in (2, 1) if syllable[:n] in ZHUYIN_INITIALS), "")
    final = syllable[len(initial):]
    if initial in {"zh", "ch", "sh", "r", "z", "c", "s"} and final == "i":
        return ZHUYIN_INITIALS[initial]
    if initial in {"j", "q", "x"} and final.startswith("u"):
        final = "v" + final[1:]
    ending = ZHUYIN_FINALS.get(final)
    return ZHUYIN_INITIALS.get(initial, "") + ending if ending else None


def zhuyin_keys(reading):
    if TONED_PINYIN.sub("", reading).strip(" -'’·"):
        return ()
    unmarked, marked = [], []
    for syllable, tone in TONED_PINYIN.findall(reading):
        code = zhuyin_syllable(syllable)
        if not code:
            return ()
        unmarked.append(code)
        marked.append("˙" + code if tone == "5" else code + "ˉˊˇˋ"[int(tone) - 1])
    if not marked:
        return ()
    if len(marked) <= 3:
        return tuple(map("".join, product(*zip(unmarked, marked))))
    return "".join(unmarked), "".join(marked)


def zhuyin_words(path, frequencies):
    rows = defaultdict(dict)
    with gzip.open(path, "rt", encoding="utf-8-sig") as source:
        for line in source:
            match = CEDICT_ENTRY.match(line)
            if not match:
                continue
            traditional, _, reading, gloss = match.groups()
            if any(not (ord(ch) >= 0x3400 or ch == "·") for ch in traditional):
                continue
            variant = gloss.lower().startswith(("variant of ", "old variant of ", "surname "))
            rank = frequencies.get(traditional, 0) // (4 if variant else 1)
            readings = (reading, *re.findall(r"Taiwan pr\.\s*\[+([^\]]+)\]", gloss, re.IGNORECASE))
            for pronunciation in readings:
                for key in zhuyin_keys(pronunciation):
                    key = key.translate(ZHUYIN_KEY_BYTES)
                    rows[key][traditional] = max(rows[key].get(traditional, (-1, False)),
                                                 (rank, not variant))
    return {
        key: sorted(values, key=lambda word: (-values[word][0], not values[word][1], word))[:64]
        for key, values in rows.items()
    }


def chinese_words(path, hans_freq, hant_freq):
    hans, hant = defaultdict(dict), defaultdict(dict)
    entries = 0

    def add(simplified, traditional, reading, variant=False, preferred=False):
        common = max(hans_freq.get(simplified, 0), hant_freq.get(traditional, 0))
        syllables = pinyin_syllables(reading)
        keys = pinyin_keys(syllables)
        if common >= 30 or preferred:
            keys.extend(abbreviated_pinyin(syllables))
        for rows, word, regional in (
            (hans, simplified, hans_freq.get(simplified, 0)),
            (hant, traditional, hant_freq.get(traditional, 0)),
        ):
            rank = (regional + common // 4) // (4 if variant else 1)
            score = (preferred, rank, not variant)
            for key in keys:
                rows[key][word] = max(rows[key].get(word, score), score)

    with gzip.open(path, "rt", encoding="utf-8-sig") as source:
        for line in source:
            match = CEDICT_ENTRY.match(line)
            if not match:
                continue
            traditional, simplified, reading, gloss = match.groups()
            if any(not (ord(ch) >= 0x3400 or ch in "·〇")
                   for word in (traditional, simplified) for ch in word):
                continue
            entries += 1
            variant = gloss.lower().startswith(("variant of ", "old variant of ", "surname "))
            add(simplified, traditional, reading, variant=variant)
    for line in PINYIN_PHRASES.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            simplified, traditional, reading = line.split("\t")
            add(simplified, traditional, reading, preferred=True)
    print(f"CC-CEDICT: {entries:,} admitted Han entries")
    return tuple(
        {
            key: sorted(sorted(values), key=values.__getitem__, reverse=True)[:64]
            for key, values in rows.items()
        }
        for rows in (hans, hant)
    )


def japanese_words(path):
    raw = gzip.decompress(path.read_bytes())
    try:
        source = raw.decode("euc_jp")
    except UnicodeDecodeError:
        source = raw.decode("euc_jis_2004")
    rows = {}
    notices = []
    for line in source.splitlines():
        if line.startswith(";;"):
            notices.append(line)
            continue
        key, space, raw_candidates = line.partition(" ")
        if not space or not re.fullmatch(r"[ぁ-ゖー]+[a-z]?", key):
            continue
        values = list(
            dict.fromkeys(
                item
                for item in raw_candidates.strip("/").split("/")
                if item and not any(ch in item for ch in "[];\t") and not item.startswith("(")
            )
        )
        if values:
            rows[key] = values[:60]
    return rows, "\n".join(notices) + "\n"


def opencc_entries(path):
    entries = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if line.startswith("#"):
            continue
        key, _, values = line.partition("\t")
        if values := values.split():
            entries[key] = values
    return entries


def chinese_conversion(source, direction):
    characters = opencc_entries(source / f"{direction}Characters.txt")
    phrases = opencc_entries(source / f"{direction}Phrases.txt")
    entries = characters | phrases
    longest = max(map(len, entries))

    def convert(word):
        if len(word) == 1:
            return entries.get(word, [word])
        parts = []
        start = 0
        while start < len(word):
            for end in range(min(start + longest, len(word)), start, -1):
                if choices := entries.get(word[start:end]):
                    parts.append(choices[0])
                    start = end
                    break
            else:
                parts.append(word[start])
                start += 1
        return ["".join(parts)]

    return convert


def wubi_phrase_parts(word):
    if len(word) == 1:
        return ((word, 4),)
    if len(word) == 2:
        return zip(word, (2, 2))
    if len(word) == 3:
        return zip(word, (1, 1, 2))
    return zip(word[:3] + word[-1], (1, 1, 1, 1))


def wubi_phrase_code(word, character_codes):
    code = "".join(
        character_codes.get(character, "")[:length]
        for character, length in wubi_phrase_parts(word)
    )
    return code if len(code) == 4 else ""


def wubi_words(source, pinyin_tables, frequencies):
    data = (source / "wubi86-jidian.yaml").read_text(encoding="utf-8-sig")
    _, data = data.split("\n...\n", 1)
    entries = []
    character_codes = {}
    for index, line in enumerate(data.splitlines()):
        columns = line.split("\t")
        if len(columns) < 2 or line.startswith("#"):
            continue
        word, code = columns[:2]
        if not word or not re.fullmatch(r"[a-z]{1,4}", code):
            continue
        if not all(map(is_ideograph, word)):
            continue
        weight = int(columns[2]) if len(columns) > 2 and columns[2].isdecimal() else 0
        entries.append((word, code, weight, index))
        if len(word) == 1:
            rank = (len(code), weight, -index)
            if word not in character_codes or rank > character_codes[word][0]:
                character_codes[word] = (rank, code)

    full_codes = {character: code for character, (_, code) in character_codes.items()}
    to_simplified = chinese_conversion(source, "TS")
    to_traditional = chinese_conversion(source, "ST")
    simplified, traditional = defaultdict(dict), defaultdict(dict)

    def add(rows, code, word, rank):
        candidates = rows[code]
        if word not in candidates or rank > candidates[word]:
            candidates[word] = rank

    for word, code, weight, index in entries:
        for variant, simplified_word in enumerate(to_simplified(word)):
            add(simplified, code, simplified_word, (True, weight, -index, -variant))
        for variant, traditional_word in enumerate(to_traditional(word)):
            add(traditional, code, traditional_word, (True, weight, -index, -variant))
            if len(traditional_word) > 1 and traditional_word != word:
                native_code = wubi_phrase_code(traditional_word, full_codes)
                if native_code and native_code != code:
                    add(traditional, native_code, traditional_word, (False, weight, -index, -variant))

    def add_pinyin_phrases(rows, pinyin, frequency, convert):
        covered = {word for candidates in rows.values() for word in candidates}
        shared_words = {word for values in pinyin.values() for word in values if len(word) > 1}
        extended = 0
        for word in sorted(shared_words):
            han = "".join(filter(is_ideograph, word)) or word
            code = wubi_phrase_code(han, full_codes)
            if not code:
                if word in covered:
                    continue
                parts = []
                for character, length in wubi_phrase_parts(han):
                    full = full_codes.get(character)
                    if not full:
                        full = next((full_codes[c] for c in convert(character)
                                     if c in full_codes), "")
                    parts.append(full.ljust(length, "z")[:length])
                code = "".join(parts)
                extended += "z" in code
            rows[code].setdefault(word, (False, frequency.get(word, 0), -len(entries), 0))
        assert shared_words <= {word for candidates in rows.values() for word in candidates}
        print(f"Wubi: {len(shared_words):,} shared phrases, {extended:,} new extension codes")

    add_pinyin_phrases(simplified, pinyin_tables[0], frequencies[0], to_traditional)
    add_pinyin_phrases(traditional, pinyin_tables[1], frequencies[1], to_simplified)
    return tuple(
        {
            code: sorted(candidates, key=candidates.__getitem__, reverse=True)
            for code, candidates in rows.items()
        }
        for rows in (simplified, traditional)
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("out", type=Path)
    subset = parser.add_mutually_exclusive_group()
    subset.add_argument("--wubi-only", action="store_true", help="regenerate only Wubi 86 tables")
    subset.add_argument("--zhuyin-only", action="store_true", help="regenerate only Traditional Zhuyin")
    subset.add_argument("--pinyin-wubi-only", action="store_true",
                        help="regenerate the shared Pinyin and Wubi tables")
    args = parser.parse_args()
    source = args.source
    out = args.out
    out.mkdir(parents=True, exist_ok=True)

    if not (args.wubi_only or args.pinyin_wubi_only):
        tw_freq = read_frequencies(source / "tw-frequency.txt")
        write_dictionary(out / "zhuyin-Hant.bin", zhuyin_words(source / "zh.gz", tw_freq))
        if args.zhuyin_only:
            return

    frequencies = (read_frequencies(source / "zh-frequency.txt"),
                   read_frequencies(source / "tw-frequency.txt"))
    hans, hant = pinyin_tables = chinese_words(source / "zh.gz", *frequencies)
    wubi_hans, wubi_hant = wubi_words(source, pinyin_tables, frequencies)
    write_dictionary(out / "wubi-Hans.bin", wubi_hans)
    write_dictionary(out / "wubi-Hant.bin", wubi_hant)
    if args.wubi_only:
        return
    write_dictionary(out / "zh-Hans.bin", hans)
    write_dictionary(out / "zh-Hant.bin", hant)
    if args.pinyin_wubi_only:
        return

    en_freq = read_frequencies(source / "en-frequency.txt")
    for region in ("en-US", "en-GB"):
        write_dictionary(out / f"{region}.bin", english_words(source / f"{region}.txt", en_freq))

    japanese, notices = japanese_words(source / "ja.gz")
    write_dictionary(out / "ja.bin", japanese)
    (out / "SKK-NOTICE.txt").write_text(notices, encoding="utf-8", newline="\n")
    (out / "SCOWL-Copyright.txt").write_bytes((source / "EN-Copyright").read_bytes())


if __name__ == "__main__":
    main()
