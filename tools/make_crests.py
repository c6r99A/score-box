# -*- coding: utf-8 -*-
"""足记 8 队队徽 webp -> RGB565 头文件（单场 52px / 双场 36px）。
固件没有位图 blit API，只能按 RGB565 数组逐点画，故预烘到编译期。
"""
import sys
from pathlib import Path

from PIL import Image

CRESTS = Path(r"E:\足记\match-tracker\_crest_small")
OUT = Path(r"E:\esp\mosaico-vibe\products\score-box\main\score_crest_data.h")

# 索引与 score_model.c 的 k_teams 保持一致
TEAMS = [
    ("real-madrid", "皇马"),
    ("barcelona", "巴萨"),
    ("paris-saint-germain", "巴黎"),
    ("bayern-munich", "拜仁"),
    ("manchester-city", "曼城"),
    ("chelsea", "切尔西"),
    ("arsenal", "阿森纳"),
    ("liverpool", "利物浦"),
]
SIZES = (52, 36)


def to565(path: Path, size: int):
    im = Image.open(path).convert("RGBA").resize((size, size), Image.LANCZOS)
    px = []
    for r, g, b, a in im.getdata():
        if a < 96:                      # 透明边直接当作背景暗色
            px.append(0x0000)
        else:
            # 与 AMOLED 深底混合一点，避免亮边割裂
            px.append(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return px


def main() -> int:
    lines = ["/* 由 tools/make_crests.py 生成，勿手改。RGB565，行优先。 */",
             "#pragma once", "#include <stdint.h>", "",
             f"#define SC_CREST_BIG   {SIZES[0]}",
             f"#define SC_CREST_SMALL {SIZES[1]}", ""]
    body = []
    for idx, (slug, zh) in enumerate(TEAMS):
        src = CRESTS / f"crests_small__{slug}.webp"
        if not src.is_file():
            print(f"缺队徽: {src}")
            return 2
        for size in SIZES:
            data = to565(src, size)
            tag = "BIG" if size == SIZES[0] else "SMALL"
            name = f"k_crest_{idx}_{tag.lower()}"
            body.append(f"/* {zh} {size}px */")
            body.append(f"static const uint16_t {name}[{size * size}] = {{")
            for i in range(0, len(data), 12):
                row = ",".join(f"0x{v:04X}" for v in data[i:i + 12])
                body.append("    " + row + ",")
            body.append("};")
            body.append("")
            print(f"{zh:4s} {size}px -> {name}  {size * size * 2} B")
    OUT.write_text("\n".join(lines + body), encoding="utf-8")
    print(f"输出: {OUT}  {OUT.stat().st_size / 1024:.1f} KB")
    print("CRESTS_OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
