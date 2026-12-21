# -*- coding: utf-8 -*-
"""探明 ESPN 全量球队 id/slug 与本地队徽文件的交集覆盖率。

ESPN teams API 给出 (id, slug, name)；本地 dist/crest 是按足记 slug 命名的
raw 文件。覆盖率的真实值决定「队徽全有」能不能成立。
"""
import json
import os
import urllib.request

LEAGUES = ["eng.1", "esp.1", "ger.1", "fra.1", "uefa.champions",
           "ita.1", "uefa.europa", "ned.1", "por.1", "tur.1", "bra.1", "usa.1"]
UA = {"User-Agent": "Mozilla/5.0 (score-box coverage probe)"}
ROOT = r"E:\esp\mosaico-vibe\products\score-box\dist\crest"

have = {f[:-4] for f in os.listdir(ROOT) if f.endswith(".raw")}
print(f"本地 raw 文件 {len(have)} 个")

teams = {}
for lg in LEAGUES:
    url = f"https://site.api.espn.com/apis/site/v2/sports/soccer/{lg}/teams"
    try:
        req = urllib.request.Request(url, headers=UA)
        with urllib.request.urlopen(req, timeout=20) as r:
            doc = json.loads(r.read().decode("utf-8"))
        lst = doc["sports"][0]["leagues"][0]["teams"]
        for it in lst:
            t = it["team"]
            tid = str(t.get("id", ""))
            slug = t.get("slug", "")
            if tid:
                teams.setdefault(tid, {"slug": slug, "name": t.get("displayName", ""),
                                       "abbr": t.get("abbreviation", ""), "lg": []})
                teams[tid]["lg"].append(lg)
        print(f"  {lg:16s} +{len(lst):3d}  累计 {len(teams)}")
    except Exception as exc:  # noqa: BLE001
        print(f"  {lg:16s} 失败 {exc}")

hit = [i for i, t in teams.items() if t["slug"] in have]
miss = [(i, t) for i, t in teams.items() if t["slug"] not in have]
print(f"\nESPN 球队总数 {len(teams)}  有徽 {len(hit)}  缺徽 {len(miss)}")
print(f"覆盖率 {len(hit)/max(1,len(teams))*100:.1f}%")

EIGHT = {"86": "皇马", "83": "巴萨", "160": "巴黎", "132": "拜仁",
         "382": "曼城", "363": "切尔西", "359": "阿森纳", "364": "利物浦"}
print("\n=== 8 队命中 ===")
for tid, cn in EIGHT.items():
    t = teams.get(tid)
    if not t:
        print(f"  {cn:4s} id={tid} 未在联赛列表")
        continue
    ok = t["slug"] in have
    print(f"  {cn:4s} id={tid:4s} slug={t['slug']:26s} {'有徽' if ok else '缺徽'}")

print("\n=== 缺徽前 40 ===")
for tid, t in miss[:40]:
    print(f"  id={tid:6s} slug={t['slug']:30s} {t['name'][:24]:26s} {','.join(t['lg'])}")

out = r"E:\esp\mosaico-vibe\products\score-box\dist\crest\_espn_map.json"
with open(out, "w", encoding="utf-8") as fh:
    json.dump({i: {"slug": t["slug"], "name": t["name"], "abbr": t["abbr"],
                   "has_crest": t["slug"] in have} for i, t in teams.items()},
              fh, ensure_ascii=False, indent=1)
print(f"\n映射已存 {out}")
