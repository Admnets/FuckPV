#!/usr/bin/env python3
"""test_mt_app.py — ctest smoke для mt_app (T-075).

Режимы:
  --mode headless — только без окна/GL: сборка кадра, пресеты, уровни,
                    детерминизм, exit-коды ошибок, отсутствие NaN;
  --mode gl       — реальное окно SDL3/GL и скриншот (если SDL3/дисплей/GL
                    недоступны -> код 77/SKIP, если не MT_APP_REQUIRE_GL=1).

Коды: 0 PASS; 1 FAIL; 77 SKIP (только --mode gl).
"""
from __future__ import annotations

import argparse
import os
import re
import struct
import subprocess
import sys
from pathlib import Path


class Checker:
    def __init__(self) -> None:
        self.checks = 0
        self.failures: list[str] = []

    def check(self, cond: bool, msg: str) -> None:
        self.checks += 1
        if not cond:
            self.failures.append(msg)
            print(f"FAIL: {msg}", file=sys.stderr)


def run(cmd: list[str], cwd: Path, timeout: int = 180) -> subprocess.CompletedProcess:
    try:
        return subprocess.run(
            cmd,
            cwd=str(cwd),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except subprocess.TimeoutExpired as exc:
        return subprocess.CompletedProcess(cmd, 124, exc.stdout or "", exc.stderr or "timeout")


def extract_field(out: str, name: str) -> str | None:
    m = re.search(rf"\b{re.escape(name)}=([^\s]+)", out)
    return m.group(1) if m else None


def check_png(path: Path) -> tuple[bool, int, int, int]:
    try:
        data = path.read_bytes()
    except OSError:
        return False, 0, 0, 0
    if len(data) < 33 or data[:8] != b"\x89PNG\r\n\x1a\n":
        return False, 0, 0, len(data)
    if data[12:16] != b"IHDR":
        return False, 0, 0, len(data)
    w, h = struct.unpack(">II", data[16:24])
    return True, w, h, len(data)


def run_headless(chk: Checker, args: argparse.Namespace, work: Path) -> int:
    app = str(Path(args.app))
    level = str(Path(args.level))
    level_bando = str(Path(args.level_bando))
    presets = Path(args.presets_dir)
    preset5 = str(presets / "drone_5_freestyle.json")
    preset3 = str(presets / "drone_3_cinewhoop.json")
    preset7 = str(presets / "drone_7_longrange.json")
    work.mkdir(parents=True, exist_ok=True)

    # 1) Базовый headless smoke: 5" + race_ring.
    r = run([app, "--headless", "--frames", "60", "--width", "640", "--height", "360",
             "--level", level, "--preset", preset5], work)
    chk.check(r.returncode == 0, f"headless basic rc={r.returncode}: {r.stderr.strip()}")
    chk.check("mt_app: OK" in r.stdout, "headless basic: missing 'mt_app: OK'")
    chk.check("mode=headless" in r.stdout, "headless basic: missing mode=headless")
    chk.check("frames=60" in r.stdout, "headless basic: missing frames=60")
    chk.check("nan=0" in r.stdout, "headless basic: nan != 0")
    chk.check("osd_font_rev=" in r.stdout, "headless basic: OSD font_rev not reported")
    ticks_s = extract_field(r.stdout, "ticks")
    chk.check(ticks_s is not None and ticks_s.isdigit() and int(ticks_s) > 0,
              f"headless basic: bad ticks={ticks_s}")
    basic_out = r.stdout
    chk.check(extract_field(basic_out, "cp_hash") is not None, "headless basic: no cp_hash")
    chk.check(extract_field(basic_out, "fc_hash") is not None, "headless basic: no fc_hash")

    # 2) Детерминизм: повторный прогон даёт те же хеши/тики.
    r2 = run([app, "--smoke", "--frames", "60", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5], work)
    chk.check(r2.returncode == 0, f"headless determinism rc={r2.returncode}: {r2.stderr.strip()}")
    for field in ("cp_hash", "fc_hash", "ticks", "frames"):
        chk.check(extract_field(basic_out, field) == extract_field(r2.stdout, field),
                  f"determinism: {field} differs between runs")

    # 3) Пресеты 3"/5"/7" и уровень bando.
    for label, preset, lvl in (
        ("3in", preset3, level),
        ("7in", preset7, level),
        ("bando", preset5, level_bando),
    ):
        rr = run([app, "--headless", "--frames", "20", "--width", "320", "--height", "180",
                  "--level", lvl, "--preset", preset], work)
        chk.check(rr.returncode == 0, f"headless {label} rc={rr.returncode}: {rr.stderr.strip()}")
        chk.check("mt_app: OK" in rr.stdout and "nan=0" in rr.stdout,
                  f"headless {label}: bad summary")

    # 4) Ошибки аргументов/ввода/IO.
    bad_level = work / "bad_level.mtlvl"
    bad_level.write_bytes(b"not a mtlvl file")
    bad_preset = work / "bad_preset.json"
    bad_preset.write_text("{}", encoding="utf-8")
    missing = work / "missing.file"
    existing_png = work / "existing.png"
    existing_png.write_bytes(b"old")

    cases = [
        ("unknown arg", [app, "--headless", "--bogus"], 1),
        ("missing level", [app, "--headless", "--level", str(missing)], 3),
        ("bad level", [app, "--headless", "--level", str(bad_level)], 1),
        ("missing preset", [app, "--headless", "--level", level,
                            "--preset", str(missing)], 3),
        ("bad preset", [app, "--headless", "--level", level,
                        "--preset", str(bad_preset)], 1),
        ("frames 0 headless", [app, "--headless", "--frames", "0",
                               "--level", level, "--preset", preset5], 1),
        ("width 0", [app, "--headless", "--width", "0"], 1),
        ("screenshot headless", [app, "--headless", "--frames", "5",
                                 "--screenshot", str(work / "x.png"),
                                 "--level", level, "--preset", preset5], 1),
        ("screenshot no frames", [app, "--screenshot", str(work / "y.png"),
                                  "--level", level, "--preset", preset5], 1),
        ("screenshot exists", [app, "--frames", "1", "--screenshot",
                               str(existing_png), "--level", level,
                               "--preset", preset5], 3),
    ]
    for name, cmd, want in cases:
        rr = run(cmd, work, timeout=60)
        chk.check(rr.returncode == want,
                  f"error case '{name}': rc={rr.returncode}, want {want}; "
                  f"stderr={rr.stderr.strip()}")

    if chk.failures:
        print(f"mt_app_test: FAIL ({len(chk.failures)}/{chk.checks})", file=sys.stderr)
        return 1
    print(f"mt_app_test: PASS (headless, {chk.checks} проверок)")
    return 0


def run_gl(chk: Checker, args: argparse.Namespace, work: Path) -> int:
    app = str(Path(args.app))
    level = str(Path(args.level))
    preset5 = str(Path(args.presets_dir) / "drone_5_freestyle.json")
    work.mkdir(parents=True, exist_ok=True)
    png = work / "mt_app_frame.png"
    if png.exists():
        png.unlink()

    r = run([app, "--frames", "3", "--width", "640", "--height", "360",
             "--vsync", "0", "--screenshot", str(png), "--force",
             "--level", level, "--preset", preset5], work, timeout=240)
    if r.returncode == 2:
        if os.environ.get("MT_APP_REQUIRE_GL") == "1":
            print(f"mt_app_test: FAIL (GL required, rc=2): {r.stderr.strip()}",
                  file=sys.stderr)
            return 1
        print(f"mt_app_test: SKIP (GL/SDL unavailable: {r.stderr.strip()})")
        return 77
    chk.check(r.returncode == 0, f"gl smoke rc={r.returncode}: {r.stderr.strip()}")
    chk.check("GL_RENDERER=" in r.stdout, "gl smoke: no GL_RENDERER")
    chk.check("GL_VERSION=" in r.stdout, "gl smoke: no GL_VERSION")
    chk.check("mode=window" in r.stdout, "gl smoke: no mode=window")
    chk.check("frames=3" in r.stdout, "gl smoke: frames != 3")
    chk.check("nan=0" in r.stdout, "gl smoke: nan != 0")
    chk.check(extract_field(r.stdout, "osd_font_rev") is not None,
              "gl smoke: no osd_font_rev")
    ok, w, h, size = check_png(png)
    chk.check(ok, f"gl smoke: invalid PNG {png}")
    chk.check(ok and w == 640 and h == 360, f"gl smoke: PNG size {w}x{h}, want 640x360")
    chk.check(ok and size > 1000, f"gl smoke: PNG too small ({size} bytes)")
    if chk.failures:
        print(f"mt_app_test: FAIL (gl, {len(chk.failures)}/{chk.checks})", file=sys.stderr)
        return 1
    print(f"mt_app_test: PASS (gl, {chk.checks} проверок, png={size} B)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("headless", "gl"), default="headless")
    ap.add_argument("--app", required=True)
    ap.add_argument("--level", required=True)
    ap.add_argument("--level-bando", required=True)
    ap.add_argument("--presets-dir", required=True)
    ap.add_argument("--workdir", required=True)
    args = ap.parse_args()
    chk = Checker()
    work = Path(args.workdir)
    if args.mode == "headless":
        return run_headless(chk, args, work)
    return run_gl(chk, args, work)


if __name__ == "__main__":
    sys.exit(main())
