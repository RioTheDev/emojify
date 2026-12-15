import struct
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent
ANNOTATIONS_DIR = ROOT / "cldr" / "annotations"
ANNOTATIONS_DERIVED_DIR = ROOT / "cldr" / "annotations-derived"
EMOJI_TEST_PATH = ROOT / "emoji-test.txt"
DATA_DIR = ROOT.parent / "data" / "emoji"
LOCALES_DIR = DATA_DIR / "locales"

GROUPS = [
    "Smileys & Emotion", "People & Body", "Component",
    "Animals & Nature", "Food & Drink", "Travel & Places",
    "Activities", "Objects", "Symbols", "Flags"
]
GROUP_INDEX = {g: i for i, g in enumerate(GROUPS)}

LANGUAGES = [
    ("en", "English"),
    ("ar", "العربية"),
    ("de", "Deutsch"),
    ("es", "Español"),
    ("fr", "Français"),
    ("hi", "हिन्दी"),
    ("it", "Italiano"),
    ("ja", "日本語"),
    ("ko", "한국어"),
    ("nl", "Nederlands"),
    ("pl", "Polski"),
    ("pt", "Português"),
    ("ru", "Русский"),
    ("tr", "Türkçe"),
    ("uk", "Українська"),
    ("zh", "简体中文"),
    ("zh_Hant", "繁體中文"),
]

SKIN_TONE_MODIFIERS = [
    '\U0001F3FB',  # 0 - light
    '\U0001F3FC',  # 1 - medium-light
    '\U0001F3FD',  # 2 - medium
    '\U0001F3FE',  # 3 - medium-dark
    '\U0001F3FF',  # 4 - dark
]
SKIN_TONE_SET = set(SKIN_TONE_MODIFIERS)


def get_base_key(char):
    """Strip all skin tone modifiers and VS16 to get canonical base key."""
    return ''.join(c for c in char if c not in SKIN_TONE_SET and c != '\uFE0F')


def get_modifier(char):
    """Return first skin tone modifier found, or None."""
    for c in char:
        if c in SKIN_TONE_SET:
            return c
    return None


def normalize_keywords(text):
    """Normalize CLDR pipe-separated keywords, dedupe case-insensitively."""
    parts = []
    seen = set()
    for token in text.split("|"):
        token = token.strip()
        key = token.casefold()
        if token and key not in seen:
            seen.add(key)
            parts.append(token)
    return " | ".join(parts)


def parse_cldr_annotations(locale_code):
    """Return cp -> {'name': tts name, 'keywords': pipe-separated keywords}."""
    annotations = {}
    for directory in (ANNOTATIONS_DIR, ANNOTATIONS_DERIVED_DIR):
        xml_path = directory / f"{locale_code}.xml"
        try:
            root = ET.parse(xml_path).getroot()
        except FileNotFoundError:
            print(f"Warning: {xml_path} not found. Skipping.")
            continue
        for anno in root.findall(".//annotation"):
            cp = anno.attrib.get("cp")
            if cp is None:
                continue
            text = (anno.text or "").strip()
            entry = annotations.setdefault(cp, {"name": "", "keywords": ""})
            if anno.attrib.get("type") == "tts":
                if text:
                    entry["name"] = text
            else:
                keywords = normalize_keywords(text)
                if keywords:
                    entry["keywords"] = keywords
    return annotations


def write_string16(f, value):
    data = value.encode("utf-8")
    if len(data) > 0xFFFF:
        raise ValueError(f"String too long for binary format: {len(data)} bytes")
    f.write(struct.pack("<H", len(data)))
    f.write(data)


def write_locale_binary(output_path, locale_code, annotations, entries):
    output_path.parent.mkdir(parents=True, exist_ok=True)
    localized_count = 0
    with open(output_path, "wb") as f:
        f.write(b"EML1")
        f.write(struct.pack("<I", len(entries)))
        for e in entries:
            base = get_base_key(e["char"])
            entry = annotations.get(base) or annotations.get(e["char"]) or {}
            name = entry.get("name", "") if locale_code != "en" else ""
            keywords = entry.get("keywords", "")
            if name:
                localized_count += 1
            write_string16(f, name)
            write_string16(f, keywords)
    print(f"Baked locale {locale_code} → {output_path} "
          f"({localized_count}/{len(entries)} localized names)")


def bake_emoji_data():
    if not EMOJI_TEST_PATH.exists():
        raise SystemExit(
            f"{EMOJI_TEST_PATH} not found. Run `python3 tools/fetch_cldr.py` first."
        )

    locale_annotations = {}
    for code, _ in LANGUAGES:
        locale_annotations[code] = parse_cldr_annotations(code)

    locales = locale_annotations["en"]

    line_re = re.compile(r'^\s*[^#]+;\s*fully-qualified\s*#\s*(\S+)\s+E\d+\.\d+\s+(.+)$')

    current_group = "Unknown"
    raw_lines = []
    with open(EMOJI_TEST_PATH, 'r', encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if line.startswith("# group:"):
                current_group = line.split(":", 1)[1].strip()
            else:
                m = line_re.search(line)
                if m:
                    raw_lines.append((m.group(1), m.group(2), current_group))

    variants: dict[str, dict[int, str]] = {}
    for char, _, _ in raw_lines:
        mod = get_modifier(char)
        if mod is None:
            continue
        base = get_base_key(char)
        tone_index = SKIN_TONE_MODIFIERS.index(mod)
        variants.setdefault(base, {})[tone_index] = char

    seen = set()
    emoji_entries = []
    for char, desc, group in raw_lines:
        if get_modifier(char) is not None:
            continue
        base = get_base_key(char)
        if base in seen:
            continue
        seen.add(base)

        tone_variants = variants.get(base, {})
        en_entry = locales.get(base) or locales.get(char) or {}
        emoji_entries.append({
            'char': char,
            'desc': desc,
            'group': group,
            'keywords': en_entry.get("keywords", ""),
            'variants': tone_variants,
        })

    # Binary format per emoji (base database):
    #   2B+data  base sequence (utf-8)
    #   2B+data  description (utf-8, English fallback)
    #   1B       group index
    #   2B+data  keywords (utf-8, pipe-separated, English fallback)
    #   1B       variant count N
    #   N x (1B tone_index + 2B+data sequence utf-8)
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    output_path = DATA_DIR / "emoji_data.bin"
    with open(output_path, 'wb') as f:
        f.write(struct.pack('<I', len(emoji_entries)))
        for e in emoji_entries:
            write_string16(f, e['char'])
            write_string16(f, e['desc'])
            f.write(struct.pack('<B', GROUP_INDEX.get(e['group'], 0xFF)))
            write_string16(f, e['keywords'])

            ordered = sorted(e['variants'].items())
            f.write(struct.pack('<B', len(ordered)))
            for tone_index, seq in ordered:
                f.write(struct.pack('<B', tone_index))
                write_string16(f, seq)

    print(f"Baked {len(emoji_entries)} emojis → {output_path}")
    with_variants = sum(1 for e in emoji_entries if e['variants'])
    print(f"  {with_variants} with skin tone variants")

    # Locale files: aligned by emoji index, only localized name + keywords.
    # Empty fields fall back to the English text in emoji_data.bin.
    for code, _ in LANGUAGES:
        if code == "en":
            continue
        write_locale_binary(
            LOCALES_DIR / f"{code}.bin",
            code,
            locale_annotations[code],
            emoji_entries,
        )

    languages_path = DATA_DIR / "languages.txt"
    with open(languages_path, 'w', encoding='utf-8') as f:
        for code, label in LANGUAGES:
            f.write(f"{code}|{label}\n")
    print(f"Wrote language manifest → {languages_path}")


if __name__ == "__main__":
    bake_emoji_data()
