# -*- coding: utf-8 -*-
"""把队徽 webp 批量导出为设备可直接 memcpy 的 RGB565 raw，并生成清单。
产物目录结构（可直接同步到 R2 / 任意静态托管）：

  dist/crest/<ref>.raw     52x52 RGB565，小端，行优先，5408 B
  dist/crest/index.json    {"schema":"score-crest/1","size":52,"items":{"86":"<ref>",...}}
  dist/day/<yyyymmdd>.json 赛程（从 v2out 复制，只保留 8 队相关场次）

设备端只做 GET + 写 NAND + memcpy，不解码、不转换。
"""
import json
import shutil
import sys
from pathlib import Path

from PIL import Image

REPO = Path(r"E:\足记\match-tracker")
CRESTS = REPO / "_crest_small"
V2OUT = REPO / "v2out"
DIST = Path(r"E:\esp\mosaico-vibe\products\score-box\dist")
SIZE = 52

# 8 队 ESPN id -> 足记队徽 slug
EIGHT = {
    "86": "real-madrid",
    "83": "barcelona",
    "160": "paris-saint-germain",
    "132": "bayern-munich",
    "382": "manchester-city",
    "363": "chelsea",
    "359": "arsenal",
    "364": "liverpool",
}


def to565(path: Path, size: int) -> bytes:
    im = Image.open(path).convert("RGBA").resize((size, size), Image.LANCZOS)
    out = bytearray(size * size * 2)
    i = 0
    data = im.tobytes()  # RGBA 连续
    for k in range(0, len(data), 4):
        r, g, b, a = data[k], data[k + 1], data[k + 2], data[k + 3]
        v = 0 if a < 96 else (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
        out[i] = v & 0xFF
        out[i + 1] = (v >> 8) & 0xFF
        i += 2
    return bytes(out)


def main() -> int:
    if DIST.exists():
        shutil.rmtree(DIST)
    crest_dir = DIST / "crest"
    crest_dir.mkdir(parents=True)
    index = {}
    total = 0
    for path in sorted(CRESTS.glob("*.webp")):
        ref = path.stem.replace("crests_small__", "")
        raw = to565(path, SIZE)
        (crest_dir / f"{ref}.raw").write_bytes(raw)
        index[ref] = len(raw)
        total += len(raw)
    (crest_dir / "index.json").write_text(
        json.dumps({"schema": "score-crest/1", "size": SIZE,
                    "format": "rgb565le", "items": index}, ensure_ascii=False, separators=(",", ":")),
        encoding="utf-8")
    print(f"队徽 {len(index)} 个 -> {total / 1024:.0f} KB")

    day_dir = DIST / "day"
    day_dir.mkdir()
    n = 0
    for src in sorted((V2OUT / "view" / "day").glob("*.json")):
        doc = json.loads(src.read_text(encoding="utf-8"))
        matches = [m for m in doc.get("matches", [])
                   if m.get("home", {}).get("ref") or m.get("away", {}).get("ref")]
        slim = {"schemaVersion": doc.get("schemaVersion"), "date": doc.get("date"),
                "updatedAtUtc": doc.get("updatedAtUtc"), "count": len(matches),
                "matches": matches}
        (day_dir / src.name).write_text(
            json.dumps(slim, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
        n += 1
    size = sum(f.stat().st_size for f in day_dir.glob("*.json"))
    print(f"赛程 {n} 天 -> {size / 1024:.0f} KB")
    print(f"总产物: {sum(f.stat().st_size for f in DIST.rglob('*') if f.is_file()) / 1024:.0f} KB  -> {DIST}")
    print("DIST_OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
