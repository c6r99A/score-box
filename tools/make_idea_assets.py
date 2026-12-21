# -*- coding: utf-8 -*-
"""按文案裁剪字体子集，再交给 generate_resources 出卡片资源。"""
import sys
from pathlib import Path

from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont

sys.path.insert(0, r"E:\esp\mosaico-vibe\submodule\esp-mosaico-utils")
from shared.ideas import generate_resources

CANDIDATES = [
    Path(r"E:\esp\mosaico-vibe\sdk-upstream\mosaico-idea-sdk-main\components\mosaico_fonts\assets\mosaico_conversation_subset.otf"),
    Path(r"C:\Windows\Fonts\msyh.ttc"),
    Path(r"C:\Windows\Fonts\simhei.ttf"),
]
OUT = Path(r"E:\esp\mosaico-vibe\products\score-box\idea-assets")
WORK = Path(r"C:\sb-build\idea-font")

TEXT = {
    "zh-CN": {
        "name": "比分盒",
        "description": (
            "只盯 8 支球队的实时比分：皇马、巴萨、巴黎、拜仁、曼城、切尔西、阿森纳、利物浦。"
            "开赛前几分钟自己亮起并显示 0:0，进球时全屏提醒并震动响铃，"
            "比赛结束自动收起；没比赛时暗屏挂着当屏保，不烧屏。"
        ),
    },
    "en": {
        "name": "ScoreBox",
        "description": (
            "Live scores for eight clubs only. It lights up a few minutes before kickoff, "
            "takes over the screen with a buzz and a chime on every goal, and folds away "
            "when the match ends. Idle, it drifts as a dim screensaver."
        ),
    },
}


def covers(font_path: Path, text: str, font_number: int = 0) -> bool:
    font = TTFont(str(font_path), fontNumber=font_number, lazy=True)
    cmap = set()
    for table in font["cmap"].tables:
        if table.isUnicode():
            cmap |= set(table.cmap)
    font.close()
    return all(ord(ch) in cmap for ch in text)


def pick_source(text: str):
    for path in CANDIDATES:
        if not path.is_file():
            continue
        if path.suffix.lower() == ".ttc":
            for index in range(0, 6):
                try:
                    if covers(path, text, index):
                        return path, index
                except Exception:
                    continue
        elif covers(path, text):
            return path, 0
    return None, 0


def subset(src: Path, index: int, text: str, dst: Path) -> None:
    font = TTFont(str(src), fontNumber=index)
    opts = Options()
    opts.layout_features = ["*"]
    opts.notdef_outline = True
    opts.recalc_bounds = True
    sub = Subsetter(options=opts)
    sub.populate(text="".join(sorted(set(text))))
    sub.subset(font)
    dst.parent.mkdir(parents=True, exist_ok=True)
    font.save(str(dst))
    font.close()


def main() -> int:
    WORK.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    for locale, text in TEXT.items():
        blob = text["name"] + text["description"] + "0123456789:- "
        src, index = pick_source(blob)
        if src is None:
            print(f"[{locale}] 没有字体覆盖全部文案")
            return 2
        sub_font = WORK / f"{locale}{src.suffix}"
        subset(src, index, blob, sub_font)
        print(f"[{locale}] 源字体 {src.name}#{index} -> {sub_font.name} ({sub_font.stat().st_size} B)")
        files = generate_resources(name=text["name"], description=text["description"], locale=locale, font=sub_font)
        target = OUT / locale
        target.mkdir(parents=True, exist_ok=True)
        for name, data in files.items():
            (target / name).write_bytes(data)
            print(f"  {locale}/{name}: {len(data)} B")
    print("ASSETS_OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
