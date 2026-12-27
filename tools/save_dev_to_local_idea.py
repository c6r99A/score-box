#!/usr/bin/env python3
"""Save the current USB development build (ota_0) into Vibe Mode's persistent local IDEA library.

No cloud review, no mosaico.ai upload, no local HTTP gateway child processes.
Uses ESP-Iris public USB session APIs (IrisHub) + Vibe Mode's official menu:
  Vibe Mode -> 开发 -> 保存当前开发版 -> (name) -> GO -> 开发版本已就绪 -> 完成

Same-name save behaviour (Vibe Mode 0.5.1): an earlier save reused local ID dcf0f0, but
2026-12-27 saves created NEW local IDs instead of overwriting (dcf0f0 -> d334fa -> d1bb1b),
so after saving ALWAYS open 「我的 IDEA」 and verify how many local development cards exist.
IMPORTANT: two superseded and current cards can BOTH display the exact same label
(e.g. both `v1.1.7 | 11173 KiB`) while holding different binaries. To know which card is
really the build you just flashed, compare `part-1.bin` `sha256` in
`nand:ideas/<code>/current/firmware/manifest.json` against your built `mosaico_score_box.bin`.
Then delete superseded same-name development cards via the detail page 「删除」 button
(confirm dialog orange button at ~(240,285); verify the 6-char ID before tapping delete, and
expect `DeviceFiles` list calls to return `busy` for ~30-40 s during NAND erase).
Keep store cards (numeric IDs like 200493) and other projects' cards untouched — e.g. a local
card labelled `mosaico_sc...` may be `mosaico_mini_box` (different application.id!), not
`mosaico_score_box`. Once saved and old dev duplicates removed, opening this local entry from
「我的 IDEA」 keeps running the saved version even after you run other apps and come back.

Python interpreter note: use an IRIS runtime python with BOTH zeroconf and Pillow, e.g.
C:/Users/Administrator/AppData/Local/esp-mosaico/runtimes/esp-iris/7aab752a83d59cd0/py3.13/Scripts/python.exe
(verified to work; hash 282c1f775f40dd38 lacks PIL and raises ModuleNotFoundError).

Run with the IRIS runtime Python (has aiohttp + Pillow):
  C:\\Users\\Administrator\\AppData\\Local\\esp-mosaico\\runtimes\\esp-iris\\<hash>\\py3.13\\Scripts\\python.exe
Examples:
  # Save what is already flashed in ota_0 (default name = project name):
  python save_dev_to_local_idea.py --device-id 4553502d4952495301001c2904d10380
  # Flash a specific .irisfw system-update bundle first, then save it into 我的 IDEA:
  python save_dev_to_local_idea.py --device-id 4553502d4952495301001c2904d10380 \
      --bundle C:\\sb-build\\mosaico_score_box-system-update.irisfw
"""
from __future__ import annotations

import argparse
import asyncio
import inspect
import io
import os
import pathlib
import subprocess
import sys
import time

from PIL import Image

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
_SDK_CANDIDATES = [
    SCRIPT_DIR.parents[2] / "sdk-upstream" / "mosaico-idea-sdk-main",
    pathlib.Path(r"E:\esp\mosaico-vibe\sdk-upstream\mosaico-idea-sdk-main"),
]
SDK_ROOT = next((p for p in _SDK_CANDIDATES if (p / "mosaico.py").is_file()), _SDK_CANDIDATES[0])
MOS_PY = SDK_ROOT / "mosaico.py"
TOOLS_DIR = SDK_ROOT / "third_party" / "esp-mosaico-utils" / "ESP-Iris" / "components" / "esp_iris" / "tools"
sys.path.insert(0, str(TOOLS_DIR))

from iris_gateway.hub import IrisHub  # noqa: E402

# On-screen keyboard map from verified Vibe Mode 0.5.1 naming dialog screenshot (480x480).
KB_ROWS = {
    "q": (33, 255), "w": (80, 255), "e": (127, 255), "r": (174, 255), "t": (221, 255),
    "y": (268, 255), "u": (315, 255), "i": (362, 255), "o": (409, 255), "p": (456, 255),
    "a": (56, 312), "s": (103, 312), "d": (150, 312), "f": (197, 312), "g": (244, 312),
    "h": (291, 312), "j": (338, 312), "k": (385, 312), "l": (432, 312),
    "z": (108, 370), "x": (155, 370), "c": (202, 370), "v": (249, 370), "b": (296, 370),
    "n": (343, 370), "m": (390, 370),
}
KB_SHIFT = (43, 370)
KB_BACKSPACE = (432, 370)


async def tap(hub: IrisHub, device_id: str, px: float, py: float) -> None:
    nx, ny = round(px * 10000 / 479), round(py * 10000 / 479)
    await hub.input_event(device_id, {
        "begin": {"x": nx, "y": ny},
        "moves": [{"x": nx, "y": ny}],
        "end": {"x": nx, "y": ny},
    })


async def shot_img(sess) -> Image.Image | None:
    try:
        desc, data = await sess.screenshot()
        if desc.get("format") == 1 and len(data) >= desc["stride"] * desc["height"]:
            return Image.frombytes(
                "RGB", (desc["width"], desc["height"]), data, "raw", "BGR;16", desc["stride"], 1
            )
        return Image.open(io.BytesIO(data)).convert("RGB")
    except Exception:
        return None


def is_orange(rgb: tuple[int, int, int]) -> bool:
    r, g, b = rgb
    return r > 210 and 60 <= g <= 160 and b < 100


def is_white(rgb: tuple[int, int, int]) -> bool:
    r, g, b = rgb
    return r > 220 and g > 220 and b > 220


def is_vibe_home(img: Image.Image | None) -> bool:
    if img is None or not is_white(img.getpixel((60, 80))):
        return False
    orange_px = sum(
        1 for x in range(58, 104) for y in range(362, 392) if is_orange(img.getpixel((x, y)))
    )
    return orange_px > 10


def get_ready_session(hub: IrisHub, device_id: str):
    try:
        s = hub.get(device_id)
        if getattr(s, "info", None) is not None:
            return s
    except Exception:
        pass
    return None


async def ensure_vibe_home(hub: IrisHub, device_id: str, timeout: float = 40.0):
    t0 = time.time()
    sess = None
    while time.time() - t0 < timeout:
        s = get_ready_session(hub, device_id)
        if s is not None:
            pn = getattr(s.info, "project_name", "") or ""
            if pn == "vibe-mode":
                sess = s
                break
        await asyncio.sleep(1.0)
    if sess is None:
        raise RuntimeError("device did not enter Vibe Mode in time")

    # Navigate back to Vibe home screen by Back button until hero card + orange 开发 icon are visible.
    for _ in range(6):
        img = await shot_img(sess)
        if is_vibe_home(img):
            return sess
        await tap(hub, device_id, 42, 65)  # top-left back arrow (harmless on home)
        await asyncio.sleep(1.8)
    raise RuntimeError("could not confirm Vibe Mode home screen (please leave Vibe Mode on home and retry)")


async def open_naming_dialog(hub: IrisHub, device_id: str, sess):
    for _attempt in range(3):
        if is_vibe_home(await shot_img(sess)):
            await tap(hub, device_id, 80, 395)  # 开发 on Vibe home
            await asyncio.sleep(2.2)
            await tap(hub, device_id, 220, 342)  # 保存当前开发版 row
            await asyncio.sleep(2.2)
            img2 = await shot_img(sess)
            if img2 is not None and is_orange(img2.getpixel((430, 428))):
                return sess
        # Back out to home and retry
        await tap(hub, device_id, 42, 65)
        await asyncio.sleep(1.5)
        sess = await ensure_vibe_home(hub, device_id, timeout=25)
    raise RuntimeError("could not reach 为 IDEA 命名 dialog")


async def type_ascii_name(hub: IrisHub, device_id: str, name: str) -> None:
    if not name or len(name) > 32 or not name.isascii() or any(ord(c) < 32 for c in name):
        raise ValueError("--name must be 1..32 printable ASCII characters")
    # Clear pre-filled text
    for _ in range(32):
        await tap(hub, device_id, *KB_BACKSPACE)
        await asyncio.sleep(0.08)
    for ch in name:
        if ch == " ":
            await tap(hub, device_id, 240, 428)
        elif ch.islower():
            await tap(hub, device_id, *KB_ROWS[ch])
        elif ch.isupper():
            await tap(hub, device_id, *KB_SHIFT)
            await asyncio.sleep(0.12)
            await tap(hub, device_id, *KB_ROWS[ch.lower()])
        elif ch.isdigit():
            # '123' toggle bottom-left (60, 428), digits top row — fallback: avoid unsupported digits by error
            raise ValueError("automated typing supports letters and space; type digits manually on device or keep default name")
        else:
            raise ValueError(f"unsupported character for automated keyboard: {ch!r}; keep default project name")
        await asyncio.sleep(0.1)


async def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--device-id", required=True, help="target ESP-Mosaico device_id")
    ap.add_argument("--bundle", help="optional system-update .irisfw to flash to ota_0 first")
    ap.add_argument("--name", help="ASCII IDEA name (default: keep pre-filled project name)")
    ap.add_argument("--boot-ota", action="store_true", help="after saving, restart board out of Vibe Mode to run ota_0")
    ap.add_argument("--endpoint", help="optional explicit endpoint for system-update, e.g. tcp:192.168.31.206:19772 or COM3")
    args = ap.parse_args()

    if args.bundle:
        bundle = pathlib.Path(args.bundle).resolve()
        if not bundle.is_file():
            raise SystemExit(f"bundle not found: {bundle}")
        print(f"[1/4] Flashing bundle via official system-update: {bundle}", flush=True)
        env = dict(os.environ)
        env.setdefault("IDF_PATH", r"E:\esp\esp-idf")
        env.setdefault("ESP_IDF_VERSION", "6.2.0")
        env.setdefault("IDF_SKIP_TOOLS_CHECK", "1")
        env.setdefault("IDF_TOOLS_PATH", r"E:\esp\idf-tools")
        idf_py = os.environ.get("IDF_PYTHON") or sys.executable
        # Prefer IDF python for mosaico.py if running under IRIS runtime
        cand_idf_py = pathlib.Path(r"E:\esp\idf-tools\python_env\idf6.2_py3.13_env\Scripts\python.exe")
        if cand_idf_py.is_file():
            idf_py = str(cand_idf_py)
        # cwd must be the score-box project dir so resolve_project() picks
        # score-box's .gateway (which holds our board's pairing credentials)
        # instead of falling back to another project like projects/claw.
        # Keep no --project flag: CLI forbids combining --bundle with --project.
        proj_dir = pathlib.Path(r"E:\esp\mosaico-vibe\products\score-box")
        cmd = [
            idf_py, "-u", str(MOS_PY), "iris", "system-update",
            "--bundle", str(bundle), "--device-id", args.device_id, "--timeout", "900",
        ]
        if args.endpoint:
            cmd += ["--endpoint", args.endpoint]
        r = subprocess.run(cmd, cwd=str(proj_dir), env=env, check=False, timeout=960)
        print(f"      system-update CLI exit code: {r.returncode}", flush=True)
        if r.returncode != 0:
            raise SystemExit(42)
        print("      Bundle flashed OK.", flush=True)

    else:
        print("[1/4] Using current dev build already in ota_0 (no bundle given).", flush=True)

    hub = IrisHub(instance_id="save-dev-local-idea")
    try:
        print("[2/4] Connecting USB/mDNS/TCP session and entering Vibe Mode...", flush=True)
        try:
            await hub.start_mdns_discovery()
        except Exception as e:
            print(f"      mdns note: {str(e)[:100]}", flush=True)
        await hub.add_tcp("192.168.31.206", 19772)
        await hub.add_tcp("192.168.31.206", 19773)
        try:
            await hub.start_usb_discovery(2.0, include_usb_serial_jtag=True)
        except Exception as e:
            print(f"      usb discovery note: {str(e)[:100]}", flush=True)
        sess = None
        t0 = time.time()
        while time.time() - t0 < 45:
            sess = get_ready_session(hub, args.device_id)
            if sess is not None:
                break
            await asyncio.sleep(1.5)
        if sess is None:
            raise RuntimeError("device IRIS session not found (check board link state and device_id)")

        pn = getattr(sess.info, "project_name", "") or ""
        if pn != "vibe-mode":
            try:
                r = hub.enter_recovery(args.device_id)
                if inspect.isawaitable(r):
                    await r
            except Exception as e:
                print(f"      enter_recovery note: {str(e)[:120]}", flush=True)
            sess = await ensure_vibe_home(hub, args.device_id, timeout=45)
        else:
            sess = await ensure_vibe_home(hub, args.device_id, timeout=20)

        print("[3/4] Saving current dev build via 开发 -> 保存当前开发版 ...", flush=True)
        sess = await open_naming_dialog(hub, args.device_id, sess)
        if args.name:
            await type_ascii_name(hub, args.device_id, args.name)
            await asyncio.sleep(0.5)
        await tap(hub, args.device_id, 430, 428)  # GO

        saved = False
        t0 = time.time()
        while time.time() - t0 < 150:
            await asyncio.sleep(5)
            s2 = get_ready_session(hub, args.device_id) or sess
            sess = s2
            img = await shot_img(sess)
            if img is not None and is_white(img.getpixel((80, 392))) and is_white(img.getpixel((400, 392))):
                # White 完成 pill on both sides of its centered label (dark 取消 on progress screen)
                saved = True
                break
        if not saved:
            raise RuntimeError("timed out waiting for 开发版本已就绪 completion page (check board screen)")
        print(f"      开发版本已就绪 ({time.time() - t0:.0f}s). Tapping 完成...", flush=True)
        await tap(hub, args.device_id, 240, 392)  # 完成
        await asyncio.sleep(3)

        if args.boot_ota:
            s3 = get_ready_session(hub, args.device_id) or sess
            restart_fn = getattr(s3, "restart", None)
            if restart_fn is not None:
                try:
                    r = restart_fn()
                    if inspect.isawaitable(r):
                        await r
                except Exception as e:
                    print(f"      restart note: {str(e)[:120]}", flush=True)
        print("Done. 新版已保存为「我的 IDEA」里的本地开发包（可离线运行，切走再切回不退版）。", flush=True)
    finally:
        close_fn = getattr(hub, "close", None) or getattr(hub, "stop", None)
        if close_fn is not None:
            try:
                r = close_fn()
                if inspect.isawaitable(r):
                    await r
            except Exception:
                pass


if __name__ == "__main__":
    asyncio.run(main())

