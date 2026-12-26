"""Build bitmap fonts (16x16 and 12x12) for the hanzi the score box shows.

An 8-bit scoreboard cannot scale a vector hanzi down to a dozen cells: at that
size every stroke is thinner than a cell and the majority vote turns the glyph
into porridge. Real machines shipped hard bitmap fonts, one per size, so that is
what this generates -- SimSun at 16 px and at 12 px, thresholded, one bit per
cell.

The character set is scraped from the product's own sources *and its fixtures*,
so neither production strings nor test strings can reference a glyph the table
forgot.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
MAIN = ROOT / "main"
TESTS = ROOT / "tests" / "sim"
OUT_C = MAIN / "score8_cn_font.c"
OUT_H = MAIN / "score8_cn_font.h"

FONT_PATH = r"C:\Windows\Fonts\simsun.ttc"
SIZES = (16, 12)
THRESHOLD = 60


def gb2312_chars() -> list[str]:
    """Every hanzi GB2312 can encode -- 6763 of them.

    The table used to hold only the characters the sources happen to spell,
    which meant 216 glyphs and a hole for any club outside the eight built-in
    sides. A temporary fixture ("赫尔城 vs 利物浦") then drew a blank cell where
    the first hanzi should be, because a bitmap font has no fallback: no glyph
    is no pixels. The score box is now a terminal for matches it has never heard
    of, so the table has to cover the language, not the roster.
    """
    out = []
    for cp in range(0x4E00, 0xA000):
        ch = chr(cp)
        try:
            ch.encode("gb2312")
        except UnicodeEncodeError:
            continue
        out.append(ch)
    return out


def collect_chars() -> list[str]:
    seen: dict[str, None] = {}
    paths = sorted(MAIN.glob("*.c")) + sorted(MAIN.glob("*.h"))
    paths += sorted(TESTS.glob("*.c")) + sorted(TESTS.glob("*.h"))
    paths += sorted((TESTS / "fixtures").glob("*.json"))
    for path in paths:
        text = path.read_text(encoding="utf-8", errors="ignore")
        for ch in text:
            if ord(ch) > 0x2E7F:
                seen.setdefault(ch, None)
    for ch in gb2312_chars():
        seen.setdefault(ch, None)
    return list(seen)


def glyph_rows(font, ch: str, n: int) -> list[int]:
    img = Image.new("L", (n, n), 0)
    ImageDraw.Draw(img).text((0, 0), ch, font=font, fill=255)
    px = img.load()
    rows = []
    for y in range(n):
        bits = 0
        for x in range(n):
            if px[x, y] >= THRESHOLD:
                bits |= 1 << (n - 1 - x)
        rows.append(bits)
    return rows


def main() -> int:
    chars = collect_chars()
    fonts = {n: ImageFont.truetype(FONT_PATH, n) for n in SIZES}

    header = [
        "#pragma once",
        "#include <stdint.h>",
        "",
        f"#define SC8_CN_GLYPHS {len(chars)}u",
    ]
    source = ['#include "score8_cn_font.h"', ""]
    index_rows = []

    for n in SIZES:
        body = []
        for ch in chars:
            rows = glyph_rows(fonts[n], ch, n)
            if not any(rows):
                print(f"warn: empty {n}px glyph for {ch!r}", file=sys.stderr)
            body.append("    { " + ", ".join(f"0x{r:04X}" for r in rows) + " },")
        header += [f"#define SC8_CN_CELLS_{n} {n}", f"extern const uint16_t sc8_cn_{n}[][{n}];", ""]
        source += [f"const uint16_t sc8_cn_{n}[SC8_CN_GLYPHS][{n}] = {{", *body, "};", ""]

    for ch in chars:
        index_rows.append(f"    {{0x{ord(ch):04X}}},")
    header += [
        "typedef struct { uint16_t cp; } sc8_cn_glyph_t;",
        "extern const sc8_cn_glyph_t sc8_cn_index[SC8_CN_GLYPHS];",
        "",
        "/* Returns the row table for `cp` at `cells` (16 or 12), or null. */",
        "const uint16_t *sc8_cn_lookup(uint32_t cp, int cells);",
        "",
    ]
    source += [
        "const sc8_cn_glyph_t sc8_cn_index[SC8_CN_GLYPHS] = {",
        *index_rows,
        "};",
        "",
        "const uint16_t *sc8_cn_lookup(uint32_t cp, int cells)",
        "{",
        "    unsigned i;",
        "    for (i = 0; i < SC8_CN_GLYPHS; ++i) {",
        "        if (sc8_cn_index[i].cp == cp) {",
        "            return (cells >= 14) ? sc8_cn_16[i] : sc8_cn_12[i];",
        "        }",
        "    }",
        "    return 0;",
        "}",
        "",
    ]

    OUT_H.write_text("\n".join(header), encoding="utf-8")
    OUT_C.write_text("\n".join(source), encoding="utf-8")
    print(f"{len(chars)} glyphs x {len(SIZES)} sizes -> {OUT_C.name} ({OUT_C.stat().st_size} B)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
