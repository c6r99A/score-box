# -*- coding: utf-8 -*-
"""按 ESPN 官方队徽 CDN 重出全部队徽：<espn_id>.raw（52x52 RGB565LE）。

为什么换源：ESPN scoreboard 只给 team.id，本地足记 slug 与 ESPN slug
（eng.man_city / esp.real_madrid）对不上，实测覆盖率 0%。改用 ESPN 自家
CDN 后，id 就是唯一键，凡出现在比分接口里的队必有徽，达成「全有或全无」。

输出：dist/crest/<id>.raw  +  dist/crest/index.json
"""
import json
import os
import time
import urllib.request

from PIL import Image

ROOT = r"E:\esp\mosaico-vibe\products\score-box\dist\crest"
MAP = os.path.join(ROOT, "_espn_map.json")
SIZE = 52
BG = (0x05, 0x07, 0x0A)  # 面板底色，透明边合成用它，避免画面上出现亮边
UA = {"User-Agent": "Mozilla/5.0 (score-box crest export)"}


def to565le(img: Image.Image) -> bytes:
    img = img.convert("RGB").resize((SIZE, SIZE), Image.LANCZOS)
    out = bytearray()
    for y in range(SIZE):
        for x in range(SIZE):
            r, g, b = img.getpixel((x, y))
            v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            out += bytes((v & 0xFF, (v >> 8) & 0xFF))
    return bytes(out)


def flatten(img: Image.Image) -> Image.Image:
    """把透明队徽合成到面板底色上；非方形则等比缩放居中。"""
    img = img.convert("RGBA")
    canvas = Image.new("RGBA", (SIZE, SIZE), BG + (255,))
    w, h = img.size
    scale = min(SIZE / w, SIZE / h)
    nw, nh = max(1, int(round(w * scale))), max(1, int(round(h * scale)))
    img = img.resize((nw, nh), Image.LANCZOS)
    canvas.alpha_composite(img, ((SIZE - nw) // 2, (SIZE - nh) // 2))
    return canvas.convert("RGB")


def clamp_white(img: Image.Image, cap: int = 232) -> Image.Image:
    """压掉纯白：面板是 AMOLED，任何 0xFFFF 区域都是烧屏风险。

    队徽自带的白色按最大分量归一到 cap，成品最亮落在 #E8EEF6 附近，
    和正文 #E4EAF2 同一调性，肉眼几乎无差别。
    """
    px = img.load()
    for y in range(SIZE):
        for x in range(SIZE):
            r, g, b = px[x, y]
            m = max(r, g, b)
            if m > cap:
                k = cap / float(m)
                px[x, y] = (int(r * k), int(g * k), int(b * k))
    return img


def main() -> int:
    with open(MAP, encoding="utf-8") as fh:
        mapping = json.load(fh)
    ids = sorted(mapping, key=lambda s: int(s))
    print(f"目标 {len(ids)} 支球队")

    # 清掉旧 slug 文件，只留 id 命名
    for f in os.listdir(ROOT):
        if f.endswith(".raw"):
            os.remove(os.path.join(ROOT, f))

    ok, bad = [], []
    for n, tid in enumerate(ids, 1):
        url = f"https://a.espncdn.com/i/teamlogos/soccer/500/{tid}.png"
        try:
            req = urllib.request.Request(url, headers=UA)
            with urllib.request.urlopen(req, timeout=25) as r:
                raw = r.read()
            import io
            img = flatten(Image.open(io.BytesIO(raw)))
            img = clamp_white(img)
            data = to565le(img)
            with open(os.path.join(ROOT, f"{tid}.raw"), "wb") as fh:
                fh.write(data)
            ok.append(tid)
            if n % 40 == 0:
                print(f"  {n}/{len(ids)} ...")
        except Exception as exc:  # noqa: BLE001
            bad.append((tid, str(exc)[:60]))
        time.sleep(0.02)

    index = {
        "schema": "score-crest/1",
        "size": SIZE,
        "format": "rgb565le",
        "items": {tid: SIZE * SIZE * 2 for tid in ok},
    }
    with open(os.path.join(ROOT, "index.json"), "w", encoding="utf-8") as fh:
        json.dump(index, fh, ensure_ascii=False)

    total = sum(os.path.getsize(os.path.join(ROOT, f"{t}.raw")) for t in ok)
    print(f"\n完成 {len(ok)}/{len(ids)}  失败 {len(bad)}  合计 {total} B "
          f"({total/1024:.0f} KB)")
    for t, e in bad[:10]:
        print(f"  失败 {t}: {e}")

    EIGHT = {"86": "皇马", "83": "巴萨", "160": "巴黎", "132": "拜仁",
             "382": "曼城", "363": "切尔西", "359": "阿森纳", "364": "利物浦"}
    print("\n8 队核对：")
    for tid, cn in EIGHT.items():
        p = os.path.join(ROOT, f"{tid}.raw")
        print(f"  {cn:4s} id={tid:4s} {os.path.getsize(p)} B" if os.path.exists(p)
              else f"  {cn:4s} id={tid:4s} 缺")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
