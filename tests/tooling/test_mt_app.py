#!/usr/bin/env python3
"""test_mt_app.py — ctest smoke/e2e для mt_app (T-075/T-076).

Режимы:
  --mode headless — только без окна/GL: сборка кадра, пресеты, уровни,
                    детерминизм, exit-коды ошибок, отсутствие NaN;
  --mode gl       — реальное окно SDL3/GL и скриншот (если SDL3/дисплей/GL
                    недоступны -> код 77/SKIP, если не MT_APP_REQUIRE_GL=1),
                    плюс GL-кадр сценария stage4 (UI+OSD+стики);
  --mode e2e      — headless сценарии Stage 4: меню → пресет → уровень →
                    полёт → пауза → модалка → выход, bando, настройки
                    save/load, клавиатурный ввод, калибровка/привязки, выход.

Коды: 0 PASS; 1 FAIL; 77 SKIP (только --mode gl).
"""
from __future__ import annotations

import argparse
import json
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
    chk.check(extract_field(r.stdout, "gl_assets") == "1", "gl smoke: UI assets not uploaded")
    ok, w, h, size = check_png(png)
    chk.check(ok, f"gl smoke: invalid PNG {png}")
    chk.check(ok and w == 640 and h == 360, f"gl smoke: PNG size {w}x{h}, want 640x360")
    chk.check(ok and size > 1000, f"gl smoke: PNG too small ({size} bytes)")

    # T-076: реальный GL-кадр Stage 4 (FLIGHT с UI+OSD+стиками).
    flight_png = work / "mt_app_flight.png"
    if flight_png.exists():
        flight_png.unlink()
    rf = run([app, "--scenario", "stage4", "--frames", "80", "--width", "640",
              "--height", "360", "--vsync", "0", "--no-save",
              "--screenshot", str(flight_png), "--force"], work, timeout=240)
    if rf.returncode == 2:
        if os.environ.get("MT_APP_REQUIRE_GL") == "1":
            print(f"mt_app_test: FAIL (GL required scenario, rc=2): {rf.stderr.strip()}",
                  file=sys.stderr)
            return 1
        print(f"mt_app_test: SKIP (GL/SDL unavailable for scenario: {rf.stderr.strip()})")
        return 77
    chk.check(rf.returncode == 0, f"gl stage4 rc={rf.returncode}: {rf.stderr.strip()}")
    chk.check("ui_screen=flight" in rf.stdout, "gl stage4: not in FLIGHT at frame 80")
    chk.check(extract_field(rf.stdout, "fc_armed") == "1", "gl stage4: FC not armed")
    chk.check(extract_field(rf.stdout, "ui_texts") not in (None, "0"),
              "gl stage4: UI text not emitted")
    chk.check(extract_field(rf.stdout, "gl_assets") == "1", "gl stage4: UI assets not uploaded")
    okf, wf, hf, sf = check_png(flight_png)
    chk.check(okf, f"gl stage4: invalid PNG {flight_png}")
    chk.check(okf and wf == 640 and hf == 360, f"gl stage4: PNG size {wf}x{hf}")
    chk.check(okf and sf > 5000, f"gl stage4: PNG too small ({sf} bytes)")
    if chk.failures:
        print(f"mt_app_test: FAIL (gl, {len(chk.failures)}/{chk.checks})", file=sys.stderr)
        return 1
    print(f"mt_app_test: PASS (gl, {chk.checks} проверок, png={size} B, "
          f"flight_png={sf} B)")
    return 0


def _num(out: str, name: str) -> int | None:
    v = extract_field(out, name)
    if v is None or not v.lstrip("-").isdigit():
        return None
    return int(v)


def run_e2e(chk: Checker, args: argparse.Namespace, work: Path) -> int:
    app = str(Path(args.app))
    work.mkdir(parents=True, exist_ok=True)

    # 1) stage4: MAIN -> LEVELS (выбор пресета/уровня) -> FLIGHT -> PAUSE ->
    #    модалка выхода -> MAIN.
    r = run([app, "--headless", "--scenario", "stage4", "--frames", "140",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e stage4 rc={r.returncode}: {r.stderr.strip()}")
    chk.check("mt_app: OK" in out, "e2e stage4: missing OK")
    chk.check("SCENARIO name=stage4" in out, "e2e stage4: no scenario log")
    chk.check("SCREEN from=main to=levels" in out, "e2e stage4: main->levels")
    chk.check("SCREEN from=levels to=flight" in out, "e2e stage4: levels->flight")
    chk.check("SCREEN from=flight to=pause" in out, "e2e stage4: flight->pause")
    chk.check("SCREEN from=pause to=main" in out, "e2e stage4: pause->main")
    chk.check("REQUEST bits=0x00000003" in out, "e2e stage4: LOAD_LEVEL|START_FLIGHT req")
    chk.check("REQUEST bits=0x00002000" in out, "e2e stage4: TOGGLE_PAUSE req")
    chk.check("REQUEST bits=0x00000010" in out, "e2e stage4: EXIT_FLIGHT req")
    chk.check("MODAL_OPEN modal=2" in out, "e2e stage4: confirm modal not opened")
    chk.check("MODAL_CLOSE modal=2 choice=1" in out, "e2e stage4: modal not confirmed")
    chk.check("FLIGHT_START level=" in out and "race_ring.mtlvl" in out,
              "e2e stage4: race_ring not loaded")
    chk.check("drone_5_freestyle.json" in out, "e2e stage4: 5in preset not applied")
    chk.check("nan=0" in out, "e2e stage4: nan != 0")
    chk.check("ui_screen=main" in out, "e2e stage4: did not return to MAIN")
    chk.check("ui_dropped=0" in out, "e2e stage4: UI commands dropped")
    chk.check("ui_overflows=0" in out, "e2e stage4: UI overflow")
    chk.check(_num(out, "ui_requests") == 3, f"e2e stage4: ui_requests={_num(out, 'ui_requests')}")
    chk.check((_num(out, "ui_cmds") or 0) > 0, "e2e stage4: ui_build cmds=0")
    chk.check((_num(out, "ui_texts") or 0) > 0, "e2e stage4: ui_build texts=0")
    chk.check((_num(out, "ui_quads") or 0) > 0, "e2e stage4: ui_build quads=0")
    chk.check(extract_field(out, "ui_hash") not in (None, "0x0000000000000000"),
              "e2e stage4: ui_hash missing/zero")
    chk.check(_num(out, "fc_armed") == 1, "e2e stage4: FC not armed in flight")
    chk.check(extract_field(out, "hid_connected") == "1", "e2e stage4: HID not connected")

    # 2) stage4-bando: выбор пресета 3" и уровня bando через UI.
    r = run([app, "--headless", "--scenario", "stage4-bando", "--frames", "90",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e bando rc={r.returncode}: {r.stderr.strip()}")
    chk.check("bando.mtlvl" in out, "e2e bando: bando level not loaded")
    chk.check("drone_3_cinewhoop.json" in out, "e2e bando: 3in preset not applied")
    chk.check("SCREEN from=levels to=flight" in out, "e2e bando: no flight")
    chk.check("MODAL_CLOSE modal=2 choice=1" in out, "e2e bando: exit modal not confirmed")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e bando: nan/dropped")
    chk.check("ui_screen=main" in out, "e2e bando: did not return to MAIN")

    # 3) settings: сохранение и загрузка settings_ui.json.
    settings = work / "settings_ui.json"
    if settings.exists():
        settings.unlink()
    r = run([app, "--headless", "--scenario", "settings", "--frames", "50",
             "--settings", str(settings)], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e settings save rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SETTINGS_SAVED" in out and "ok=1" in out, "e2e settings: save not ok")
    chk.check(settings.exists(), "e2e settings: file not created")
    content = settings.read_text(encoding="utf-8") if settings.exists() else ""
    for needle in ('"lang": "en"', '"units": 1', '"hud_scale_pct": 125', '"stick_mode": 1'):
        chk.check(needle in content, f"e2e settings: missing {needle}")
    chk.check("settings_saved=1" in out, "e2e settings: summary saved!=1")
    chk.check("settings_lang=1" in out and "settings_units=1" in out and
              "settings_hud=125" in out and "settings_stick_mode=1" in out,
              "e2e settings: mirror values wrong")

    r = run([app, "--headless", "--frames", "5", "--settings", str(settings)],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e settings load rc={r.returncode}: {r.stderr.strip()}")
    chk.check("settings_source=loaded" in out, "e2e settings: not loaded")
    chk.check("settings_lang=1" in out and "settings_units=1" in out and
              "settings_hud=125" in out and "settings_stick_mode=1" in out,
              "e2e settings: loaded values wrong")

    bad_settings = work / "bad_settings.json"
    bad_settings.write_text("{not a settings json", encoding="utf-8")
    r = run([app, "--headless", "--frames", "5", "--settings", str(bad_settings)],
            work, timeout=60)
    chk.check(r.returncode == 0, f"e2e settings corrupt rc={r.returncode}: {r.stderr.strip()}")
    chk.check("settings_lang=0" in r.stdout and "nan=0" in r.stdout,
              "e2e settings: corrupt fallback failed")

    # 4) input: клавиатурная навигация/пауза/возврат/язык/OSD.
    r = run([app, "--headless", "--scenario", "input", "--frames", "80", "--no-save"],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e input rc={r.returncode}: {r.stderr.strip()}")
    for seq in ("SCREEN from=main to=levels", "SCREEN from=levels to=main",
                "SCREEN from=levels to=flight", "SCREEN from=flight to=pause",
                "SCREEN from=pause to=flight", "SCREEN from=flight to=pause"):
        chk.check(seq in out, f"e2e input: missing '{seq}'")
    chk.check("REQUEST bits=0x00000004" in out, "e2e input: RESUME req missing")
    chk.check("ui_screen=pause" in out, "e2e input: final screen != pause")
    chk.check("settings_lang=1" in out, "e2e input: L key did not switch language")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e input: nan/dropped")

    # 5) calib: калибровка (6 шагов) -> CALIBRATION_SAVE|SAVE_HID_PROFILE ->
    #    BINDINGS; профиль сохраняется и читается обратно.
    cal_settings = work / "cal_settings.json"
    hid_out = work / "input_profile_custom.json"
    for p in (cal_settings, hid_out):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "calib", "--frames", "100",
             "--settings", str(cal_settings), "--hid-profile-out", str(hid_out)],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e calib rc={r.returncode}: {r.stderr.strip()}")
    chk.check("REQUEST bits=0x00010000" in out, "e2e calib: CALIBRATION_BEGIN req")
    for seq in ("CAL_STEP step=0 status=0", "CAL_STEP step=0 status=1",
                "CAL_STEP step=1 status=0", "CAL_STEP step=1 status=1",
                "CAL_STEP step=2 status=0", "CAL_STEP step=2 status=1",
                "CAL_STEP step=3 status=0", "CAL_STEP step=3 status=1",
                "CAL_STEP step=4 status=0", "CAL_STEP step=4 status=1",
                "CAL_STEP step=5 status=0", "CAL_STEP step=5 status=1"):
        chk.check(seq in out, f"e2e calib: missing '{seq}'")
    chk.check("CAL_STEP step=1 status=2" not in out,
              "e2e calib: step 1 error (center lost after 1->2)")
    chk.check("CAL_STEP step=5 status=2" not in out, "e2e calib: finish error")
    chk.check("CAL_COMPLETED result=0" in out, "e2e calib: wizard did not complete ok")
    chk.check("REQUEST bits=0x000a0000" in out, "e2e calib: SAVE|SAVE_HID_PROFILE req")
    chk.check("HID_PROFILE_SAVED" in out and "ok=1" in out, "e2e calib: profile save failed")
    chk.check("SCREEN from=settings to=calibration" in out, "e2e calib: calibration not opened")
    chk.check("SCREEN from=calibration to=settings" in out, "e2e calib: calibration back")
    chk.check("SCREEN from=settings to=bindings" in out, "e2e calib: bindings not opened")
    chk.check("SCREEN from=bindings to=settings" in out, "e2e calib: bindings back")
    chk.check("hid_profile_saved=1" in out, "e2e calib: summary profile saved != 1")
    chk.check(hid_out.exists(), "e2e calib: HID profile file not created")
    pcontent = hid_out.read_text(encoding="utf-8") if hid_out.exists() else ""
    for needle in ('"format_version": 1', '"layout_override"', '"switches"', '"arm"'):
        chk.check(needle in pcontent, f"e2e calib: profile missing {needle}")
    chk.check("CAL_STEP step=3 status=2" not in out, "e2e calib: step 3 error")
    try:
        pj = json.loads(pcontent)
        chans = pj["profile"]["channels"]
    except Exception as exc:  # noqa: BLE001
        chans = []
        chk.check(False, f"e2e calib: profile JSON invalid: {exc}")
    chk.check(len([c for c in chans if c.get("channel", -1) in (0, 1, 2, 3)]) == 4,
              "e2e calib: 4 axis channels exported")
    for c in chans:
        if c.get("channel", -1) not in (0, 1, 2, 3):
            continue
        chk.check(c.get("min", 1) <= 5 and c.get("max", -1) >= 2040,
                  f"e2e calib: channel {c.get('channel')} min/max not calibrated")
        chk.check(1015 <= c.get("center", -1) <= 1033,
                  f"e2e calib: channel {c.get('channel')} center not captured")
    r = run([app, "--headless", "--frames", "2", "--no-save",
             "--hid-profile", str(hid_out)], work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: profile reload rc={r.returncode}: {r.stderr.strip()}")
    chk.check("hid_profile_loaded=1" in r.stdout, "e2e calib: profile not reloaded")

    # 6) quit: Esc -> модалка CONFIRM_QUIT_APP -> подтверждение -> UI_REQ_QUIT_APP.
    r = run([app, "--headless", "--scenario", "quit", "--no-save"], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e quit rc={r.returncode}: {r.stderr.strip()}")
    chk.check("MODAL_OPEN modal=4" in out, "e2e quit: quit modal not opened")
    chk.check("REQUEST bits=0x00000020" in out, "e2e quit: QUIT_APP req missing")
    chk.check("ui_quits=1" in out, "e2e quit: ui_quits != 1")

    if chk.failures:
        print(f"mt_app_test: FAIL (e2e, {len(chk.failures)}/{chk.checks})", file=sys.stderr)
        return 1
    print(f"mt_app_test: PASS (e2e, {chk.checks} проверок)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("headless", "gl", "e2e"), default="headless")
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
    if args.mode == "e2e":
        return run_e2e(chk, args, work)
    return run_gl(chk, args, work)


if __name__ == "__main__":
    sys.exit(main())
