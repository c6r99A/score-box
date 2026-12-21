# -*- coding: utf-8 -*-
"""核对 font 分区 GFB1 字库是否覆盖 score-box UI 用到的全部汉字。"""
import json
import re
import struct
import sys
from pathlib import Path

SRC = Path(r"E:\esp\mosaico-vibe\products\score-box\main")
FONT_BINS = [
    Path(r"C:\sb-build\system-update\font.bin"),
    Path(r"E:\esp\mosaico-vibe\firmware\backup-before-wipe\ideas\200040\firmware\font.bin"),
]


def parse_gfb1(buf: bytes, pos: int):
    if buf[pos:pos + 4] != b"GFB1":
        return None
    size = struct.unpack_from("<I", buf, pos + 8)[0]
    sec_count = struct.unpack_from("<I", buf, pos + 16)[0]
    if size < 0x20 or pos + size > len(buf) or sec_count == 0 or sec_count > 16:
        return None
    if 0x20 + sec_count * 16 > size:
        return None
    c_off = c_len = None
    glyph_count = px = None
    for i in range(sec_count):
        s = pos + 0x20 + i * 16
        kind, _res, off, slen, items = struct.unpack_from("<HHIII", buf, s)
        if kind == 0x0203:
            c_off, c_len = off, slen
        elif kind == 0x0201:
            px = struct.unpack_from("<H", buf, pos + off)[0]
            glyph_count = struct.unpack_from("<H", buf, pos + off + 14)[0]
        elif kind == 0x0202:
            g_items = items
    if c_off is None or c_len is None or c_len < 190:
        return None
    base = pos + c_off + 190
    count = (c_len - 190) // 6
    cps = set()
    for k in range(count):
        cp = struct.unpack_from("<I", buf, base + k * 6)[0]
        cps.add(cp)
    return {"px": px, "glyphs": glyph_count, "cps": cps, "size": size}


def scan(path: Path):
    buf = path.read_bytes()
    best = None
    start = 0
    while True:
        pos = buf.find(b"GFB1", start)
        if pos < 0:
            break
        got = parse_gfb1(buf, pos)
        if got and (best is None or len(got["cps"]) > len(best["cps"])):
            best = got
        start = pos + 4
    return best


def ui_chars():
    chars = set()
    for f in SRC.glob("*.c"):
        text = f.read_text(encoding="utf-8", errors="ignore")
        for ch in re.findall(r'"([^"\\]*(?:\\.[^"\\]*)*)"', text):
            for c in ch:
                if ord(c) > 0x2000:
                    chars.add(c)
    return chars


def main():
    want = ui_chars()
    print(f"UI 用到的非 ASCII 字符: {len(want)} 个")
    print("".join(sorted(want)))
    for fb in FONT_BINS:
        if not fb.is_file():
            print(f"\n[跳过] {fb} 不存在")
            continue
        got = scan(fb)
        if not got:
            print(f"\n[{fb.name}] 未解析到 GFB1")
            continue
        missing = sorted(c for c in want if ord(c) not in got["cps"])
        print(f"\n[{fb}] {got['size']/1024:.0f} KB  px={got['px']} glyphs={got['glyphs']} cmap_ext={len(got['cps'])}")
        print(f"  缺字 {len(missing)} 个: {''.join(missing) if missing else '无（全覆盖）'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
