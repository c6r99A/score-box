# -*- coding: utf-8 -*-
"""把队徽 raw 渲染成 PNG 预览，核对 52px 在 480 圆屏上的观感与深底合成是否干净。"""
import os

from PIL import Image

ROOT = r"E:\esp\mosaico-vibe\products\score-box\dist\crest"
OUT = r"E:\esp\mosaico-vibe\products\score-box\build-sim\crest-preview"
SIZE = 52
BG = (0x05, 0x07, 0x0A)
PICK = [("86", "皇马"), ("83", "巴萨"), ("160", "巴黎"), ("132", "拜仁"),
        ("382", "曼城"), ("363", "切尔西"), ("359", "阿森纳"), ("364", "利物浦"),
        ("349", "伯恩茅斯"), ("1068", "马竞")]


def load(tid):
    p = os.path.join(ROOT, f"{tid}.raw")
    data = open(p, "rb").read()
    assert len(data) == SIZE * SIZE * 2, (tid, len(data))
    img = Image.new("RGB", (SIZE, SIZE))
    px = img.load()
    for y in range(SIZE):
        for x in range(SIZE):
            i = (y * SIZE + x) * 2
            v = data[i] | (data[i + 1] << 8)
            r = (v >> 11) & 0x1F
            g = (v >> 5) & 0x3F
            b = v & 0x1F
            px[x, y] = ((r * 255 + 15) // 31, (g * 255 + 31) // 63, (b * 255 + 15) // 31)
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    # 单张 4 倍放大
    for tid, cn in PICK[:8]:
        img = load(tid).resize((SIZE * 6, SIZE * 6), Image.NEAREST)
        img.save(os.path.join(OUT, f"{tid}-{cn}-6x.png"))
    # 拼接：8 队一排，模拟 IDLE 排布
    pad = 12
    cell = SIZE * 3
    sheet = Image.new("RGB", (cell * 4 + pad * 5, (cell + pad) * 2 + pad), BG)
    for i, (tid, _cn) in enumerate(PICK[:8]):
        img = load(tid).resize((cell, cell), Image.LANCZOS)
        x = pad + (i % 4) * (cell + pad)
        y = pad + (i // 4) * (cell + pad)
        sheet.paste(img, (x, y))
    sheet.save(os.path.join(OUT, "idle-row-8.png"))
    print("输出:", OUT)
    for f in sorted(os.listdir(OUT)):
        print("  ", f, os.path.getsize(os.path.join(OUT, f)), "B")


if __name__ == "__main__":
    main()
