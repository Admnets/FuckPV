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
import queue
import re
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib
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
    for line in out.splitlines():
        if line.startswith("mt_app: OK "):
            m = re.search(rf"\b{re.escape(name)}=([^\s]+)", line)
            if m:
                return m.group(1)
    m = re.search(rf"\b{re.escape(name)}=([^\s]+)", out)
    return m.group(1) if m else None


def parse_load_progress(out: str) -> list[tuple[int, str, int, int]]:
    """T-149: строки LOAD_PROGRESS kind=level -> (percent, stage, active, skipped)."""
    res: list[tuple[int, str, int, int]] = []
    for line in out.splitlines():
        if "mt_app: LOAD_PROGRESS " not in line:
            continue
        m = re.search(
            r"kind=level percent=(\d+) stage=([a-z]+) active=(\d)(?: skipped=(\d))?", line
        )
        if m:
            res.append((int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4) or 0)))
    return res


def validate_load_progress(chk: Checker, out: str, label: str,
                           expect_skipped: bool = False) -> None:
    """T-149: реальный прогресс загрузки — этапы по порядку, монотонный 0->100%."""
    expected = ["read", "parse", "upload", "preset", "physics", "rebind", "ready"]
    prog = parse_load_progress(out)
    chk.check("mt_app: LOAD_BEGIN kind=level" in out, f"{label}: LOAD_BEGIN missing")
    chk.check("mt_app: LOAD_DONE kind=level percent=100" in out, f"{label}: LOAD_DONE missing")
    chk.check(len(prog) >= 8, f"{label}: LOAD_PROGRESS lines={len(prog)} (want >=8)")
    if len(prog) < 8:
        return
    percents = [p[0] for p in prog]
    stages = [p[1] for p in prog]
    chk.check(percents[0] == 0 and stages[0] == "read" and prog[0][2] == 1,
              f"{label}: first progress not 0% read active ({prog[0]})")
    chk.check(percents[-1] == 100 and stages[-1] == "ready",
              f"{label}: last progress not 100% ready ({prog[-1]})")
    chk.check(all(percents[i] < percents[i + 1] for i in range(len(percents) - 1)),
              f"{label}: progress not strictly increasing {percents}")
    chk.check(len(set(percents)) >= 7 and len(set(percents)) != 1,
              f"{label}: progress constant/placeholder {percents}")
    dedup = [stages[0]]
    for sname in stages[1:]:
        if sname != dedup[-1]:
            dedup.append(sname)
    chk.check(dedup == expected,
              f"{label}: stages {dedup} != {expected}")
    chk.check(all(p[2] == 1 for p in prog), f"{label}: progress active flag lost")
    if expect_skipped:
        chk.check(any(p[3] == 1 and p[1] == "upload" for p in prog),
                  f"{label}: skipped upload stage not reported in headless")
    chk.check("RENDER_MODE scene=0 menu=1 screen=flight modal=0" in out,
              f"{label}: loading frame did not render UI-only")
    chk.check("RENDER_MODE scene=1 menu=0 screen=flight modal=0" in out,
              f"{label}: flight render did not resume after loading")
    ready_pos = out.rfind("mt_app: LOAD_PROGRESS kind=level percent=100 stage=ready")
    flight_pos = out.rfind("mt_app: FLIGHT_START")
    done_pos = out.rfind("mt_app: LOAD_DONE kind=level percent=100")
    chk.check(ready_pos >= 0 and flight_pos > ready_pos and done_pos > ready_pos,
              f"{label}: completion order wrong (ready={ready_pos} flight={flight_pos} "
              f"done={done_pos})")


def extract_float(out: str, name: str) -> float | None:
    v = extract_field(out, name)
    if v is None:
        return None
    try:
        return float(v)
    except ValueError:
        return None


def parse_png_rgb(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if len(data) < 33 or data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("bad PNG signature")
    pos = 8
    w = h = 0
    idat = bytearray()
    while pos + 12 <= len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        tag = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            w, h, depth, ctype, comp, filt, inter = struct.unpack(">IIBBBBB", chunk)
            if depth != 8 or ctype != 2 or comp != 0 or filt != 0 or inter != 0:
                raise ValueError(f"unexpected IHDR {w}x{h} depth={depth} ctype={ctype}")
        elif tag == b"IDAT":
            idat += chunk
        elif tag == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = w * 3
    if len(raw) != h * (stride + 1):
        raise ValueError("decompressed size mismatch")
    pixels = bytearray()
    prev = bytearray(stride)
    off = 0
    for _y in range(h):
        ftype = raw[off]
        off += 1
        row = bytearray(raw[off:off + stride])
        off += stride
        if ftype == 1:
            for i in range(3, stride):
                row[i] = (row[i] + row[i - 3]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = row[i - 3] if i >= 3 else 0
                row[i] = (row[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - 3] if i >= 3 else 0
                b = prev[i]
                c = prev[i - 3] if i >= 3 else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        elif ftype != 0:
            raise ValueError(f"filter {ftype}")
        pixels += row
        prev = row
    return w, h, bytes(pixels)


def count_rgb_color(path: Path, rgb: tuple[int, int, int],
                    box: tuple[int, int, int, int] | None = None) -> int:
    w, h, pix = parse_png_rgb(path)
    x0, y0, x1, y1 = box if box else (0, 0, w, h)
    n = 0
    for y in range(max(0, y0), min(h, y1)):
        row = y * w * 3
        for x in range(max(0, x0), min(w, x1)):
            i = row + x * 3
            if (pix[i], pix[i + 1], pix[i + 2]) == rgb:
                n += 1
    return n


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
    for stale in ("settings_ui.json", "settings_graphics.json", "settings_hid.json"):
        if (work / stale).exists():
            (work / stale).unlink()

    # 1) Базовый headless smoke: 5" + race_ring.
    r = run([app, "--headless", "--frames", "60", "--width", "640", "--height", "360",
             "--level", level, "--preset", preset5], work)
    chk.check(r.returncode == 0, f"headless basic rc={r.returncode}: {r.stderr.strip()}")
    chk.check("mt_app: OK" in r.stdout, "headless basic: missing 'mt_app: OK'")
    chk.check("mode=headless" in r.stdout, "headless basic: missing mode=headless")
    chk.check("frames=60" in r.stdout, "headless basic: missing frames=60")
    chk.check("nan=0" in r.stdout, "headless basic: nan != 0")
    chk.check("osd_font_rev=" in r.stdout, "headless basic: OSD font_rev not reported")
    # T-148: дефолтный запуск остаётся в меню MAIN — полётный тик/управление и
    # рендер сцены отключены, UI работает.
    chk.check(extract_field(r.stdout, "ticks") == "0",
              f"headless basic: ticks={extract_field(r.stdout, 'ticks')} in menu")
    chk.check(extract_field(r.stdout, "flight_ticks") == "0" and
              extract_field(r.stdout, "hid_ticks") == "0",
              "headless basic: flight/hid ticks in MAIN menu")
    chk.check(extract_field(r.stdout, "scene_frames") == "0" and
              extract_field(r.stdout, "frame_scene") == "0" and
              extract_field(r.stdout, "menu_frames") == "60",
              f"headless basic: scene_frames={extract_field(r.stdout, 'scene_frames')} "
              f"menu_frames={extract_field(r.stdout, 'menu_frames')} "
              f"frame_scene={extract_field(r.stdout, 'frame_scene')}")
    chk.check((_num(r.stdout, "menu_skip_ticks") or 0) > 0,
              "headless basic: menu_skip_ticks not counted")
    chk.check("RENDER_MODE scene=0 menu=1 screen=main modal=0" in r.stdout and
              "RENDER_MODE scene=1" not in r.stdout,
              "headless basic: menu render mode log missing")
    basic_out = r.stdout
    chk.check(extract_field(basic_out, "cp_hash") is not None, "headless basic: no cp_hash")
    chk.check(extract_field(basic_out, "fc_hash") is not None, "headless basic: no fc_hash")
    # T-086: спавн на земле (не в воздухе), без падений/респавнов; OSD реальный.
    chk.check(extract_field(basic_out, "respawns") == "0",
              f"headless basic: respawns={extract_field(basic_out, 'respawns')}")
    chk.check(extract_field(basic_out, "crashes") == "0",
              f"headless basic: crashes={extract_field(basic_out, 'crashes')}")
    chk.check(extract_field(basic_out, "flight_starts") == "0",
              "headless basic: unexpected flight start")
    chk.check("SPAWN " in basic_out and "grounded=1" in basic_out,
              "headless basic: no grounded SPAWN log")
    spawn_y = extract_float(basic_out, "spawn_y")
    pos_y = extract_float(basic_out, "pos_y")
    chk.check(spawn_y is not None and abs(spawn_y - 0.085) < 0.005,
              f"headless basic: spawn_y={spawn_y} (want grounded ~0.085)")
    chk.check(pos_y is not None and abs(pos_y - 0.085) < 0.03,
              f"headless basic: pos_y={pos_y} (want resting ~0.085, not in air)")
    # T-148: в меню OSD/сцена не рендерятся и FC не тикает.
    chk.check(extract_field(basic_out, "osd") == "0" and
              extract_field(basic_out, "osd_frames") == "0" and
              extract_field(basic_out, "osd_cells") == "0",
              f"headless basic: menu OSD rendered "
              f"(osd={extract_field(basic_out, 'osd')} "
              f"osd_frames={extract_field(basic_out, 'osd_frames')} "
              f"osd_cells={extract_field(basic_out, 'osd_cells')})")
    chk.check("ui_screen=main" in basic_out, "headless basic: not on MAIN")
    # T-096 (HR-002-2c, Q3): вариант C — постоянный SNR по умолчанию.
    chk.check(extract_field(basic_out, "snr_fixed") == "1",
              "headless basic: snr_fixed != 1 (variant C off)")
    chk.check(extract_field(basic_out, "snr_db") == "40.00" and
              extract_field(basic_out, "snr_set_db") == "40.00",
              f"headless basic: snr_db={extract_field(basic_out, 'snr_db')} "
              f"snr_set_db={extract_field(basic_out, 'snr_set_db')} (want 40.00)")
    chk.check(_num(basic_out, "snr_manual") == 0,
              f"headless basic: snr_manual={extract_field(basic_out, 'snr_manual')}")
    # T-117/T-114: окно/масштаб независимы от пресетов; дефолт Performance — 25 %.
    chk.check(extract_field(basic_out, "window_mode") == "window" and
              extract_field(basic_out, "internal_scale_pct") == "25",
              f"headless basic: window_mode={extract_field(basic_out, 'window_mode')} "
              f"internal_scale_pct={extract_field(basic_out, 'internal_scale_pct')} "
              "(want window/25)")
    # T-116/T-114: visibility prep дефолта Performance = contrast_presharp 1.5/1.0.
    chk.check(extract_field(basic_out, "visibility") == "contrast_presharp" and
              extract_field(basic_out, "visibility_strength") == "1.500",
              f"headless basic: visibility={extract_field(basic_out, 'visibility')} "
              f"visibility_strength={extract_field(basic_out, 'visibility_strength')} "
              "(want contrast_presharp/1.500)")
    chk.check(extract_field(basic_out, "visibility_contrast_strength") == "1.500" and
              extract_field(basic_out, "visibility_presharp_strength") == "1.000",
              "headless basic: visibility default strengths not 1.5/1.0")
    # T-098: VTX из пресета 5" (27 dBm) доходит до video_link; bf PID читается.
    chk.check(extract_field(basic_out, "vtx_preset_dbm") == "27.0" and
              extract_field(basic_out, "vtx_power_dbm") == "27.0",
              f"headless basic: vtx power={extract_field(basic_out, 'vtx_power_dbm')} "
              f"preset={extract_field(basic_out, 'vtx_preset_dbm')} (want 27.0/27.0)")
    chk.check(extract_field(basic_out, "gfx_quality") == "1" and
              extract_field(basic_out, "gfx_vsync") == "1" and
              extract_field(basic_out, "gfx_hud") == "1" and
              extract_field(basic_out, "gfx_osd") == "1" and
              extract_field(basic_out, "gfx_osd_mode") == "1" and
              extract_field(basic_out, "gfx_fps") == "0" and
              extract_field(basic_out, "gfx_res") == "1280x720" and
              extract_field(basic_out, "gfx_preset") == "performance" and
              extract_field(basic_out, "gfx_base") == "performance" and
              extract_field(basic_out, "gfx_custom") == "0" and
              extract_field(basic_out, "gfx_scale") == "25" and
              extract_field(basic_out, "gfx_passes") == "5" and
              extract_field(basic_out, "gfx_effects") == "0" and
              extract_field(basic_out, "gfx_visibility") == "contrast_presharp" and
              extract_field(basic_out, "gfx_scanlines") == "0" and
              extract_field(basic_out, "gfx_crt") == "0",
              "headless basic: default gfx summary fields wrong")
    if args.fc_backend == "betaflight":
        chk.check(extract_field(basic_out, "bf_pid_valid") == "1" and
                  "45/80/40" in (extract_field(basic_out, "bf_pid") or ""),
                  f"headless basic: bf_pid_valid={extract_field(basic_out, 'bf_pid_valid')} "
                  f"bf_pid={extract_field(basic_out, 'bf_pid')} (want BF PID)")
    else:
        chk.check(extract_field(basic_out, "bf_pid_valid") == "0",
                  "headless basic: cleanroom must not report BF PID")

    # T-093: профиль главного цикла headless — без периодических фризов.
    rp = run([app, "--headless", "--frames", "600", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5, "--no-save", "--profile"], work)
    chk.check(rp.returncode == 0, f"headless profile rc={rp.returncode}: {rp.stderr.strip()}")
    chk.check("mt_app: PROFILE frames=600 " in rp.stdout,
              "headless profile: missing PROFILE summary")
    chk.check(_num(rp.stdout, "stalls_250ms") == 0,
              f"headless profile: stalls_250ms={extract_field(rp.stdout, 'stalls_250ms')}")
    chk.check((_num(rp.stdout, "stalls_100ms") or 0) <= 1,
              f"headless profile: stalls_100ms={extract_field(rp.stdout, 'stalls_100ms')}")
    chk.check("PROFILE frames=600 " in rp.stdout and
              "window_mode=window internal_scale_pct=25" in rp.stdout,
              "headless profile: window_mode/internal_scale_pct missing")
    chk.check(" p99_ms=" in rp.stdout and " min_ms=" in rp.stdout,
              "headless profile: p99_ms/min_ms missing (T-137)")
    chk.check("visibility=contrast_presharp visibility_strength=1.500" in rp.stdout,
              "headless profile: visibility defaults missing")

    # T-117: CLI --window-mode / --internal-scale (синонимы, границы 25..200,
    # отражение в сводке и --profile; окно/разрешение не привязаны к пресетам).
    rw = run([app, "--headless", "--frames", "8", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5, "--no-save", "--profile",
              "--window-mode", "borderless", "--internal-scale", "30"], work)
    chk.check(rw.returncode == 0, f"headless window-mode rc={rw.returncode}: {rw.stderr.strip()}")
    chk.check("mode=headless" in rw.stdout and
              extract_field(rw.stdout, "window_mode") == "borderless" and
              extract_field(rw.stdout, "internal_scale_pct") == "30",
              f"headless window-mode: mode={extract_field(rw.stdout, 'mode')} "
              f"window_mode={extract_field(rw.stdout, 'window_mode')} "
              f"internal_scale_pct={extract_field(rw.stdout, 'internal_scale_pct')}")
    chk.check("window_mode=borderless internal_scale_pct=30" in rw.stdout,
              "headless window-mode: PROFILE lacks window_mode/internal_scale_pct")
    chk.check(extract_field(rw.stdout, "width") == "640" and
              extract_field(rw.stdout, "height") == "360",
              "headless window-mode: --width/--height changed by window mode")
    rf = run([app, "--headless", "--frames", "5", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5, "--no-save",
              "--window-mode", "full", "--internal-scale", "125"], work)
    chk.check(rf.returncode == 0, f"headless fullscreen/125 rc={rf.returncode}: {rf.stderr.strip()}")
    chk.check(extract_field(rf.stdout, "window_mode") == "fullscreen" and
              extract_field(rf.stdout, "internal_scale_pct") == "125",
              f"headless fullscreen/125: window_mode={extract_field(rf.stdout, 'window_mode')} "
              f"internal_scale_pct={extract_field(rf.stdout, 'internal_scale_pct')}")
    rwd = run([app, "--headless", "--frames", "3", "--width", "640", "--height", "360",
               "--level", level, "--preset", preset5, "--no-save",
               "--window-mode", "windowed", "--internal-scale", "25"], work)
    chk.check(rwd.returncode == 0 and
              extract_field(rwd.stdout, "window_mode") == "window" and
              extract_field(rwd.stdout, "internal_scale_pct") == "25",
              f"headless windowed/25: rc={rwd.returncode} "
              f"window_mode={extract_field(rwd.stdout, 'window_mode')} "
              f"internal_scale_pct={extract_field(rwd.stdout, 'internal_scale_pct')}")

    # T-116: CLI --visibility / --visibility-strength (+ раздельные силы) вместе с
    # --window-mode/--internal-scale; поведение по умолчанию не меняется.
    rv = run([app, "--headless", "--frames", "5", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5, "--no-save", "--profile",
              "--window-mode", "borderless", "--internal-scale", "30",
              "--visibility", "contrast_presharp"], work)
    chk.check(rv.returncode == 0, f"headless visibility combo rc={rv.returncode}: {rv.stderr.strip()}")
    chk.check(extract_field(rv.stdout, "visibility") == "contrast_presharp" and
              extract_field(rv.stdout, "visibility_strength") == "1.500" and
              extract_field(rv.stdout, "visibility_contrast_strength") == "1.500" and
              extract_field(rv.stdout, "visibility_presharp_strength") == "1.000",
              f"headless visibility combo summary: visibility={extract_field(rv.stdout, 'visibility')} "
              f"strength={extract_field(rv.stdout, 'visibility_strength')} "
              f"contrast={extract_field(rv.stdout, 'visibility_contrast_strength')} "
              f"presharp={extract_field(rv.stdout, 'visibility_presharp_strength')}")
    chk.check("window_mode=borderless internal_scale_pct=30 visibility=contrast_presharp "
              "visibility_strength=1.500" in rv.stdout,
              "headless visibility combo: PROFILE fields missing")
    chk.check(extract_field(rv.stdout, "width") == "640" and
              extract_field(rv.stdout, "height") == "360",
              "headless visibility combo: width/height changed")

    rvc = run([app, "--headless", "--frames", "4", "--width", "640", "--height", "360",
               "--level", level, "--preset", preset5, "--no-save",
               "--internal-scale", "25", "--visibility", "contrast",
               "--visibility-strength", "1.2"], work)
    chk.check(rvc.returncode == 0, f"headless visibility contrast rc={rvc.returncode}: {rvc.stderr.strip()}")
    chk.check(extract_field(rvc.stdout, "visibility") == "contrast" and
              extract_field(rvc.stdout, "visibility_strength") == "1.200" and
              extract_field(rvc.stdout, "visibility_contrast_strength") == "1.200" and
              extract_field(rvc.stdout, "visibility_presharp_strength") == "1.000",
              f"headless visibility contrast strength wrong: "
              f"{extract_field(rvc.stdout, 'visibility_strength')}/"
              f"{extract_field(rvc.stdout, 'visibility_contrast_strength')}/"
              f"{extract_field(rvc.stdout, 'visibility_presharp_strength')}")

    rvp = run([app, "--headless", "--frames", "4", "--width", "640", "--height", "360",
               "--level", level, "--preset", preset5, "--no-save",
               "--internal-scale", "40", "--visibility", "presharp",
               "--visibility-presharp-strength", "0.75",
               "--visibility-contrast-strength", "0.5"], work)
    chk.check(rvp.returncode == 0, f"headless visibility presharp rc={rvp.returncode}: {rvp.stderr.strip()}")
    chk.check(extract_field(rvp.stdout, "visibility") == "presharp" and
              extract_field(rvp.stdout, "visibility_strength") == "0.750" and
              extract_field(rvp.stdout, "visibility_contrast_strength") == "0.500" and
              extract_field(rvp.stdout, "visibility_presharp_strength") == "0.750",
              f"headless visibility presharp strengths wrong: "
              f"{extract_field(rvp.stdout, 'visibility_strength')}/"
              f"{extract_field(rvp.stdout, 'visibility_contrast_strength')}/"
              f"{extract_field(rvp.stdout, 'visibility_presharp_strength')}")

    rvo = run([app, "--headless", "--frames", "3", "--width", "640", "--height", "360",
               "--level", level, "--preset", preset5, "--no-save",
               "--visibility", "off", "--visibility-strength", "2.0"], work)
    chk.check(rvo.returncode == 0 and
              extract_field(rvo.stdout, "visibility") == "off" and
              extract_field(rvo.stdout, "visibility_strength") == "0.000",
              f"headless visibility off rc={rvo.returncode} "
              f"visibility={extract_field(rvo.stdout, 'visibility')} "
              f"strength={extract_field(rvo.stdout, 'visibility_strength')}")

    # 2) Детерминизм: повторный прогон даёт те же хеши/тики.
    r2 = run([app, "--smoke", "--frames", "60", "--width", "640", "--height", "360",
              "--level", level, "--preset", preset5], work)
    chk.check(r2.returncode == 0, f"headless determinism rc={r2.returncode}: {r2.stderr.strip()}")
    for field in ("cp_hash", "fc_hash", "ticks", "frames"):
        chk.check(extract_field(basic_out, field) == extract_field(r2.stdout, field),
                  f"determinism: {field} differs between runs")

    # 3) Пресеты 3"/5"/7" и уровень bando: спавн на земле для всех, OSD есть.
    for label, preset, lvl, rest_y in (
        ("3in", preset3, level, 0.055),
        ("7in", preset7, level, 0.110),
        ("bando", preset5, level_bando, 0.085),
    ):
        rr = run([app, "--headless", "--frames", "60", "--width", "320", "--height", "180",
                  "--level", lvl, "--preset", preset], work)
        chk.check(rr.returncode == 0, f"headless {label} rc={rr.returncode}: {rr.stderr.strip()}")
        chk.check("mt_app: OK" in rr.stdout and "nan=0" in rr.stdout,
                  f"headless {label}: bad summary")
        chk.check(extract_field(rr.stdout, "respawns") == "0" and
                  extract_field(rr.stdout, "crashes") == "0",
                  f"headless {label}: respawn/crash on ground")
        sy = extract_float(rr.stdout, "spawn_y")
        py = extract_float(rr.stdout, "pos_y")
        chk.check(sy is not None and abs(sy - rest_y) < 0.005,
                  f"headless {label}: spawn_y={sy} want ~{rest_y}")
        chk.check(py is not None and abs(py - rest_y) < 0.03,
                  f"headless {label}: pos_y={py} want resting ~{rest_y}")
        # T-148: запуск без сценария остаётся в MAIN (меню) — сцена/тик/OSD off.
        chk.check(extract_field(rr.stdout, "ticks") == "0" and
                  extract_field(rr.stdout, "flight_ticks") == "0" and
                  extract_field(rr.stdout, "scene_frames") == "0" and
                  extract_field(rr.stdout, "menu_frames") == "60" and
                  extract_field(rr.stdout, "frame_scene") == "0",
                  f"headless {label}: menu must not tick/render scene "
                  f"(ticks={extract_field(rr.stdout, 'ticks')} "
                  f"scene_frames={extract_field(rr.stdout, 'scene_frames')})")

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
        ("throttle-us out of range", [app, "--headless", "--frames", "1",
                                      "--throttle-us", "999",
                                      "--level", level, "--preset", preset5], 1),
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
        ("snr out of range", [app, "--headless", "--frames", "1", "--snr", "999",
                              "--level", level, "--preset", preset5], 1),
        ("snr not a number", [app, "--headless", "--frames", "1", "--snr", "abc",
                              "--level", level, "--preset", preset5], 1),
        ("window-mode unknown", [app, "--headless", "--frames", "1",
                                 "--window-mode", "bogus",
                                 "--level", level, "--preset", preset5], 1),
        ("internal-scale low", [app, "--headless", "--frames", "1",
                                "--internal-scale", "24",
                                "--level", level, "--preset", preset5], 1),
        ("internal-scale high", [app, "--headless", "--frames", "1",
                                 "--internal-scale", "201",
                                 "--level", level, "--preset", preset5], 1),
        ("internal-scale not a number", [app, "--headless", "--frames", "1",
                                         "--internal-scale", "abc",
                                         "--level", level, "--preset", preset5], 1),
        ("visibility unknown", [app, "--headless", "--frames", "1",
                                "--visibility", "bogus",
                                "--level", level, "--preset", preset5], 1),
        ("visibility-strength high", [app, "--headless", "--frames", "1",
                                      "--visibility-strength", "2.1",
                                      "--level", level, "--preset", preset5], 1),
        ("visibility-strength low", [app, "--headless", "--frames", "1",
                                     "--visibility-strength", "-0.1",
                                     "--level", level, "--preset", preset5], 1),
        ("visibility-strength nan", [app, "--headless", "--frames", "1",
                                     "--visibility-strength", "abc",
                                     "--level", level, "--preset", preset5], 1),
        ("visibility-contrast high", [app, "--headless", "--frames", "1",
                                      "--visibility-contrast-strength", "3",
                                      "--level", level, "--preset", preset5], 1),
        ("visibility-presharp nan", [app, "--headless", "--frames", "1",
                                     "--visibility-presharp-strength", "abc",
                                     "--level", level, "--preset", preset5], 1),
        ("bf-bridge-port high", [app, "--headless", "--frames", "1",
                                 "--bf-bridge-port", "65536",
                                 "--level", level, "--preset", preset5], 1),
        ("bf-bridge-port nan", [app, "--headless", "--frames", "1",
                                "--bf-bridge-port", "abc",
                                "--level", level, "--preset", preset5], 1),
    ]
    for name, cmd, want in cases:
        rr = run(cmd, work, timeout=60)
        chk.check(rr.returncode == want,
                  f"error case '{name}': rc={rr.returncode}, want {want}; "
                  f"stderr={rr.stderr.strip()}")
        if name.startswith(("window-mode", "internal-scale", "visibility", "bf-bridge-port")):
            chk.check("MT-E-ARG" in rr.stderr,
                      f"error case '{name}': missing MT-E-ARG tag: {rr.stderr.strip()}")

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
    # T-148: базовый запуск остаётся в меню MAIN — сцена уровня и полётный тик
    # отключены, но UI рисуется (rr_render_ui_only).
    chk.check("RENDER_MODE scene=0 menu=1 screen=main modal=0" in r.stdout and
              "RENDER_MODE scene=1" not in r.stdout,
              "gl smoke: menu render mode not disabled")
    chk.check(extract_field(r.stdout, "scene_frames") == "0" and
              extract_field(r.stdout, "menu_frames") == "3" and
              extract_field(r.stdout, "frame_scene") == "0",
              f"gl smoke: menu scene_frames={extract_field(r.stdout, 'scene_frames')} "
              f"menu_frames={extract_field(r.stdout, 'menu_frames')} "
              f"frame_scene={extract_field(r.stdout, 'frame_scene')}")
    chk.check(extract_field(r.stdout, "ticks") == "0" and
              extract_field(r.stdout, "flight_ticks") == "0" and
              extract_field(r.stdout, "hid_ticks") == "0",
              "gl smoke: flight tick/control active in menu")
    chk.check(extract_field(r.stdout, "osd") == "0",
              "gl smoke: OSD rendered in menu")
    menu_draws = _num(r.stdout, "draw_calls")
    menu_tris = _num(r.stdout, "triangles")
    chk.check(menu_draws is not None and menu_draws > 0 and
              extract_field(r.stdout, "scene_objects") == "0",
              f"gl smoke: menu draw_calls={menu_draws} "
              f"scene_objects={extract_field(r.stdout, 'scene_objects')}")
    ok, w, h, size = check_png(png)
    chk.check(ok, f"gl smoke: invalid PNG {png}")
    chk.check(ok and w == 640 and h == 360, f"gl smoke: PNG size {w}x{h}, want 640x360")
    chk.check(ok and size > 1000, f"gl smoke: PNG too small ({size} bytes)")
    chk.check(extract_field(r.stdout, "window_mode") == "window" and
              extract_field(r.stdout, "internal_scale_pct") == "25",
              f"gl smoke: window_mode={extract_field(r.stdout, 'window_mode')} "
              f"internal_scale_pct={extract_field(r.stdout, 'internal_scale_pct')} "
              "(want window/25)")

    # T-117: borderless с запрошенным размером drawable и малым internal-scale.
    rb = run([app, "--frames", "2", "--width", "320", "--height", "180",
              "--vsync", "0", "--no-save", "--window-mode", "borderless",
              "--internal-scale", "25"], work, timeout=240)
    chk.check(rb.returncode == 0, f"gl borderless rc={rb.returncode}: {rb.stderr.strip()}")
    chk.check("mode=window" in rb.stdout and "window_mode=borderless" in rb.stdout and
              "internal_scale_pct=25" in rb.stdout,
              "gl borderless: summary window_mode/internal_scale_pct wrong")
    # T-116: visibility prep вместе с borderless/internal-scale 25.
    rv = run([app, "--frames", "2", "--width", "320", "--height", "180",
              "--vsync", "0", "--no-save", "--window-mode", "borderless",
              "--internal-scale", "25", "--visibility", "contrast_presharp"], work,
             timeout=240)
    chk.check(rv.returncode == 0, f"gl visibility rc={rv.returncode}: {rv.stderr.strip()}")
    chk.check("mode=window" in rv.stdout and "window_mode=borderless" in rv.stdout and
              "internal_scale_pct=25" in rv.stdout and
              extract_field(rv.stdout, "visibility") == "contrast_presharp" and
              extract_field(rv.stdout, "visibility_strength") == "1.500",
              f"gl visibility: summary wrong visibility={extract_field(rv.stdout, 'visibility')} "
              f"strength={extract_field(rv.stdout, 'visibility_strength')}")
    chk.check("nan=0" in rv.stdout, "gl visibility: nan != 0")
    chk.check("WINDOW mode=borderless requested=320x180 drawable=320x180" in rb.stdout,
              "gl borderless: drawable size != requested "
              f"({[ln for ln in rb.stdout.splitlines() if 'WINDOW mode=' in ln]})")
    chk.check("nan=0" in rb.stdout, "gl borderless: nan != 0")

    # T-117: fullscreen (режим рабочего стола/монитора, drawable от режима).
    rfs = run([app, "--frames", "2", "--width", "320", "--height", "180",
               "--vsync", "0", "--no-save", "--window-mode", "full"], work, timeout=240)
    chk.check(rfs.returncode == 0, f"gl fullscreen rc={rfs.returncode}: {rfs.stderr.strip()}")
    chk.check("mode=window" in rfs.stdout and "window_mode=fullscreen" in rfs.stdout,
              "gl fullscreen: summary window_mode wrong")
    chk.check(any(ln.startswith("mt_app: WINDOW mode=fullscreen requested=320x180 drawable=")
                  for ln in rfs.stdout.splitlines()),
              "gl fullscreen: missing WINDOW mode=fullscreen log")
    fw = extract_field(rfs.stdout, "width")
    fh = extract_field(rfs.stdout, "height")
    chk.check(fw is not None and fh is not None and int(fw) > 0 and int(fh) > 0,
              f"gl fullscreen: bad drawable {fw}x{fh}")
    chk.check("nan=0" in rfs.stdout, "gl fullscreen: nan != 0")

    # T-117: SSAA 1.25x (internal-scale 125) в оконном режиме.
    rs = run([app, "--frames", "1", "--width", "640", "--height", "360",
              "--vsync", "0", "--no-save", "--window-mode", "window",
              "--internal-scale", "125"], work, timeout=240)
    chk.check(rs.returncode == 0, f"gl scale-125 rc={rs.returncode}: {rs.stderr.strip()}")
    chk.check("window_mode=window" in rs.stdout and
              extract_field(rs.stdout, "internal_scale_pct") == "125",
              f"gl scale-125: summary internal_scale_pct="
              f"{extract_field(rs.stdout, 'internal_scale_pct')}")

    # T-076: реальный GL-кадр Stage 4 (FLIGHT с UI+OSD+стиками).
    flight_png = work / "mt_app_flight.png"
    if flight_png.exists():
        flight_png.unlink()
    rf = run([app, "--scenario", "stage4", "--frames", "100", "--width", "640",
              "--height", "360", "--vsync", "0", "--no-save", "--osd-readable",
              "--screenshot", str(flight_png), "--force"], work, timeout=240)
    if rf.returncode == 2:
        if os.environ.get("MT_APP_REQUIRE_GL") == "1":
            print(f"mt_app_test: FAIL (GL required scenario, rc=2): {rf.stderr.strip()}",
                  file=sys.stderr)
            return 1
        print(f"mt_app_test: SKIP (GL/SDL unavailable for scenario: {rf.stderr.strip()})")
        return 77
    chk.check(rf.returncode == 0, f"gl stage4 rc={rf.returncode}: {rf.stderr.strip()}")
    chk.check("ui_screen=flight" in rf.stdout, "gl stage4: not in FLIGHT at frame 100")
    chk.check(extract_field(rf.stdout, "frame_scene") == "1" and
              (_num(rf.stdout, "scene_frames") or 0) > 0 and
              (_num(rf.stdout, "menu_frames") or 0) > 0 and
              (_num(rf.stdout, "flight_ticks") or 0) > 0 and
              (_num(rf.stdout, "hid_ticks") or 0) > 0,
              "gl stage4: flight scene render/tick not active")
    chk.check("RENDER_MODE scene=1 menu=0 screen=flight" in rf.stdout,
              "gl stage4: flight render mode log missing")
    chk.check(extract_field(rf.stdout, "fc_armed") == "1", "gl stage4: FC not armed")
    chk.check(extract_field(rf.stdout, "ui_texts") not in (None, "0"),
              "gl stage4: UI text not emitted")
    chk.check(extract_field(rf.stdout, "gl_assets") == "1", "gl stage4: UI assets not uploaded")
    log_osd("gl stage4", rf.stdout, args.fc_backend)
    chk.check(flight_osd_ok(rf.stdout, args.fc_backend),
              f"gl stage4: osd_cells={extract_field(rf.stdout, 'osd_cells')} (real OSD expected)")
    chk.check(extract_field(rf.stdout, "osd_hash") not in (None, "0x0000000000000000"),
              "gl stage4: osd_hash missing/zero (OSD placeholder?)")
    chk.check((_num(rf.stdout, "osd_frames") or 0) > 0, "gl stage4: osd not uploaded to renderer")
    chk.check((_num(rf.stdout, "osd_seq") or 0) > 0, "gl stage4: osd_seq=0 (no telemetry)")
    chk.check(extract_field(rf.stdout, "osd") == "1", "gl stage4: osd flag != 1")
    chk.check(_num(rf.stdout, "flight_starts") == 1, "gl stage4: flight_starts != 1")
    chk.check(_num(rf.stdout, "respawns") == 0, "gl stage4: respawn in flight")
    chk.check(extract_field(rf.stdout, "rc_roll_us") == "1500" and
              extract_field(rf.stdout, "rc_pitch_us") == "1500" and
              extract_field(rf.stdout, "rc_yaw_us") == "1500" and
              extract_field(rf.stdout, "demo_sticks") == "0",
              "gl stage4: demo sticks present in verification scenario")
    chk.check(extract_field(rf.stdout, "rc_thr_us") == "1242",
              f"gl stage4: rc_thr_us={extract_field(rf.stdout, 'rc_thr_us')} "
              "(want unified hover 1242)")
    chk.check(extract_field(rf.stdout, "fc_gyro_model") == "1" and
              extract_field(rf.stdout, "fc_imu_mode") == "1" and
              extract_field(rf.stdout, "fc_loop_hz") == "8000" and
              extract_field(rf.stdout, "fc_tune_zero") == "1",
              "gl stage4: FC parity defaults wrong")
    okf, wf, hf, sf = check_png(flight_png)
    chk.check(okf, f"gl stage4: invalid PNG {flight_png}")
    chk.check(okf and wf == 640 and hf == 360, f"gl stage4: PNG size {wf}x{hf}")
    chk.check(okf and sf > 5000, f"gl stage4: PNG too small ({sf} bytes)")
    flight_draws = _num(rf.stdout, "draw_calls")
    flight_tris = _num(rf.stdout, "triangles")
    if okf:
        try:
            # OSD fg палитры (0xFFFAF5F2 -> RGB F2:F5:FA), readable overlay
            # после grade: точные пиксели OSD в верхней части safe area.
            n_osd_px = count_rgb_color(flight_png, (0xF2, 0xF5, 0xFA), (0, 0, 640, 240))
            chk.check(n_osd_px > 100, f"gl stage4: OSD fg pixels={n_osd_px} (want >100)")
        except Exception as exc:  # noqa: BLE001
            chk.check(False, f"gl stage4: OSD pixel check failed: {exc}")

    # T-148: кадр меню паузы (сценарий input, кадр 80 = PAUSE) — сцена уровня не
    # рендерится (только UI): draw_calls/triangles меньше полётного кадра,
    # scene_objects=0, PNG с UI-пикселями.
    pause_png = work / "mt_app_menu_pause.png"
    if pause_png.exists():
        pause_png.unlink()
    rp = run([app, "--scenario", "input", "--frames", "80", "--width", "640",
              "--height", "360", "--vsync", "0", "--no-save",
              "--screenshot", str(pause_png), "--force"], work, timeout=240)
    chk.check(rp.returncode == 0, f"gl menu-pause rc={rp.returncode}: {rp.stderr.strip()}")
    chk.check("ui_screen=pause" in rp.stdout, "gl menu-pause: not in PAUSE at frame 80")
    chk.check("RENDER_MODE scene=0 menu=1 screen=pause modal=0" in rp.stdout,
              "gl menu-pause: pause render mode log missing")
    chk.check(extract_field(rp.stdout, "frame_scene") == "0" and
              extract_field(rp.stdout, "scene_objects") == "0" and
              (_num(rp.stdout, "scene_frames") or 0) > 0 and
              (_num(rp.stdout, "menu_frames") or 0) > 0 and
              (_num(rp.stdout, "flight_ticks") or 0) > 0 and
              (_num(rp.stdout, "menu_skip_ticks") or 0) > 0,
              "gl menu-pause: menu must not render scene / tick flight "
              f"(frame_scene={extract_field(rp.stdout, 'frame_scene')} "
              f"scene_objects={extract_field(rp.stdout, 'scene_objects')})")
    pause_draws = _num(rp.stdout, "draw_calls")
    pause_tris = _num(rp.stdout, "triangles")
    chk.check(pause_draws is not None and pause_tris is not None and
              (flight_draws or 0) > pause_draws and
              (flight_tris or 0) > pause_tris,
              f"gl menu-pause: draw_calls/triangles not reduced "
              f"(pause={pause_draws}/{pause_tris} flight={flight_draws}/{flight_tris})")
    okp, wp, hp, sp = check_png(pause_png)
    chk.check(okp, f"gl menu-pause: invalid PNG {pause_png}")
    chk.check(okp and wp == 640 and hp == 360, f"gl menu-pause: PNG size {wp}x{hp}")
    chk.check(okp and sp > 1000, f"gl menu-pause: PNG too small ({sp} bytes)")
    if okp:
        try:
            _, _, pix = parse_png_rgb(pause_png)
            n_ui = sum(1 for i in range(0, len(pix), 3)
                       if pix[i] + pix[i + 1] + pix[i + 2] > 90)
            chk.check(n_ui > 200,
                      f"gl menu-pause: UI pixels={n_ui} (menu UI not drawn?)")
        except Exception as exc:  # noqa: BLE001
            chk.check(False, f"gl menu-pause: pixel check failed: {exc}")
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


def flight_osd_ok(out: str, backend: str) -> bool:
    """Проверка непустого OSD в полёте с обоснованными порогами по бэкендам.

    cleanroom: телеметрия рисует 5 строк в 80% safe area -> 45..52 ячейки
    (наблюдалось 47..52 в stage4/stage4-bando, кадры 30..140); порог > 20.

    betaflight (T-090 / AUDIT-009 A-004): реальный OSD Betaflight 4.5.1 в
    полётных кадрах headless-сценариев stage4/stage4-bando (кадры 60..140,
    fc_armed=1) даёт 5, 9 или 17 непустых ячеек — набор строк растёт по мере
    телеметрии; в финальной сводке на кадре 140 — 9 ячеек в обоих сценариях.
    До взлёта (boot-сплэш Betaflight, fc_armed=0, кадры < ~55) — 101 ячейка.
    Порог 5..32 покрывает измеренный полётный диапазон с запасом на
    дополнительные строки телеметрии и исключает boot-сплэш (~101).
    Наблюдаемое значение логируется в check_osd().
    """
    cells = _num(out, "osd_cells") or 0
    if backend == "betaflight":
        return 5 <= cells <= 32
    return cells > 20


def log_osd(tag: str, out: str, backend: str) -> None:
    print(f"mt_app_test: {tag} osd_cells={extract_field(out, 'osd_cells')} "
          f"osd_hash={extract_field(out, 'osd_hash')} "
          f"osd_seq={extract_field(out, 'osd_seq')} "
          f"osd_frames={extract_field(out, 'osd_frames')} "
          f"osd={extract_field(out, 'osd')} backend={backend}")


def msp_v1_request(cmd: int) -> bytes:
    return bytes([0x24, 0x4D, 0x3C, 0, cmd & 0xFF, cmd & 0xFF])


class StreamProc:
    """Popen с построчным чтением stdout в фоне (без блокировки до выхода)."""

    def __init__(self, cmd: list[str], cwd: Path) -> None:
        self.p = subprocess.Popen(
            cmd,
            cwd=str(cwd),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        self.lines: list[str] = []
        self.q: queue.Queue[str | None] = queue.Queue()
        self.seen = ""
        self.t = threading.Thread(target=self._reader, daemon=True)
        self.t.start()

    def _reader(self) -> None:
        assert self.p.stdout is not None
        for line in self.p.stdout:
            self.lines.append(line)
            self.q.put(line)
        self.q.put(None)

    def wait_for(self, needle: str, timeout: float) -> bool:
        deadline = time.time() + timeout
        while True:
            if needle in self.seen:
                return True
            left = deadline - time.time()
            if left <= 0:
                return False
            try:
                item = self.q.get(timeout=min(0.1, left))
            except queue.Empty:
                continue
            if item is None:
                return needle in self.seen
            self.seen += item

    def finish(self, timeout: float = 30.0) -> tuple[int, str]:
        rc = self.p.wait(timeout=timeout)
        self.t.join(timeout=5.0)
        return rc, "".join(self.lines)


def msp_exchange(chk: Checker, sock: socket.socket, cmd: int, want: bytes,
                 tag: str) -> None:
    sock.sendall(msp_v1_request(cmd))
    deadline = time.time() + 4.0
    data = b""
    while time.time() < deadline:
        try:
            chunk = sock.recv(1024)
        except socket.timeout:
            continue
        if not chunk:
            break
        data += chunk
        if want in data:
            break
    chk.check(b"$M>" in data, f"{tag}: no MSP v1 reply (got {data[:24]!r})")
    chk.check(want in data, f"{tag}: expected {want!r} in reply (got {data[:48]!r})")


def sock_read_until(sock: socket.socket, needles: bytes | tuple[bytes, ...],
                    timeout: float = 4.0, start: bytes = b"") -> bytes:
    """Читает из сокета до появления одного из needles (или таймаута)."""
    if isinstance(needles, bytes):
        needles = (needles,)
    data = bytearray(start)
    deadline = time.time() + timeout
    while time.time() < deadline:
        if any(n in data for n in needles):
            break
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        data += chunk
    return bytes(data)


def msp_wait_reply(sock: socket.socket, cmd: int, timeout: float = 4.0) -> tuple[int, bytes] | None:
    """Отправляет MSP v1 запрос и ждёт ответ ($M> или $M!) на cmd."""
    sock.sendall(msp_v1_request(cmd))
    buf = bytearray()
    deadline = time.time() + timeout
    while time.time() < deadline:
        while len(buf) >= 6:
            idx = buf.find(b"$M")
            if idx < 0:
                buf.clear()
                break
            if idx > 0:
                del buf[:idx]
            if len(buf) < 6:
                break
            typ = buf[2]
            if typ not in (0x3E, 0x21):
                del buf[:1]
                continue
            n = buf[3]
            flen = 6 + n
            if len(buf) < flen:
                break
            frame = bytes(buf[:flen])
            del buf[:flen]
            rcmd = frame[4]
            payload = frame[5:5 + n]
            crc = 0
            for b in frame[3:5 + n]:
                crc ^= b
            if crc != frame[5 + n]:
                continue
            if rcmd == cmd:
                return typ, payload
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        buf += chunk
    return None


def msp_collect_burst(sock: socket.socket, cmds: list[int], timeout: float = 5.0) -> dict[int, tuple[int, bytes]]:
    """Отправляет пакет MSP-запросов (как вкладка Configurator) и собирает ответы."""
    sock.sendall(b"".join(msp_v1_request(c) for c in cmds))
    got: dict[int, tuple[int, bytes]] = {}
    buf = bytearray()
    deadline = time.time() + timeout
    while time.time() < deadline and len(got) < len(cmds):
        while len(buf) >= 6:
            idx = buf.find(b"$M")
            if idx < 0:
                buf.clear()
                break
            if idx > 0:
                del buf[:idx]
            if len(buf) < 6:
                break
            typ = buf[2]
            if typ not in (0x3E, 0x21):
                del buf[:1]
                continue
            n = buf[3]
            flen = 6 + n
            if len(buf) < flen:
                break
            frame = bytes(buf[:flen])
            del buf[:flen]
            rcmd = frame[4]
            payload = frame[5:5 + n]
            crc = 0
            for b in frame[3:5 + n]:
                crc ^= b
            if crc != frame[5 + n]:
                continue
            if rcmd not in got:
                got[rcmd] = (typ, payload)
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        buf += chunk
    return got


def bf_bridge_extract_port(out: str, timeout: float = 20.0, sp: StreamProc | None = None) -> int:
    if sp is not None:
        if not sp.wait_for("BF_BRIDGE_START host=127.0.0.1 port=", timeout):
            return 0
        out = sp.seen
    m = re.search(r"BF_BRIDGE_START host=127\.0\.0\.1 port=(\d+)", out)
    return int(m.group(1)) if m else 0


def run_bf_bridge_bg_e2e(chk: Checker, app: str, work: Path) -> None:
    """T-147: горячее подключение работает при неактивном/свёрнутом окне."""
    sub = work / "bf_bridge_bg"
    sub.mkdir(parents=True, exist_ok=True)
    sp = StreamProc([app, "--headless", "--scenario", "bf-bridge-bg",
                     "--width", "640", "--height", "360", "--no-save",
                     "--bf-bridge-port", "0"], sub)
    port = bf_bridge_extract_port("", 20.0, sp)
    chk.check(port > 0, f"bf-bridge-bg: start not logged (port={port})")
    if port <= 0:
        sp.finish(timeout=10.0)
        return
    try:
        sock = socket.create_connection(("127.0.0.1", port), timeout=3.0)
        sock.settimeout(0.2)
        r = msp_wait_reply(sock, 1)
        chk.check(r is not None and r[0] == 0x3E and r[1][:1] == b"\x00",
                  f"bf-bridge-bg active: no API reply ({r!r})")
        chk.check(sp.wait_for("WINDOW_STATE state=focus_lost", 8.0),
                  "bf-bridge-bg: focus_lost state not logged")
        r = msp_wait_reply(sock, 101)
        chk.check(r is not None and r[0] == 0x3E and len(r[1]) >= 8,
                  f"bf-bridge-bg focus_lost: MSP_STATUS failed/hung ({r!r})")
        r = msp_wait_reply(sock, 2)
        chk.check(r is not None and r[0] == 0x3E and r[1] == b"BTFL",
                  f"bf-bridge-bg focus_lost: MSP_FC_VARIANT failed/hung ({r!r})")
        chk.check(sp.wait_for("WINDOW_STATE state=minimized", 8.0),
                  "bf-bridge-bg: minimized state not logged")
        r = msp_wait_reply(sock, 105)
        chk.check(r is not None and r[0] == 0x3E and len(r[1]) >= 16,
                  f"bf-bridge-bg minimized: MSP_RC failed/hung ({r!r})")
        got = msp_collect_burst(sock, [1, 2, 101, 112], timeout=4.0)
        chk.check(all(c in got and got[c][0] == 0x3E for c in [1, 2, 101, 112]),
                  f"bf-bridge-bg minimized: burst MSP failed ({sorted(got)})")
        chk.check(sp.wait_for("WINDOW_STATE state=active", 8.0),
                  "bf-bridge-bg: active state not logged")
        r = msp_wait_reply(sock, 3)
        chk.check(r is not None and r[0] == 0x3E and r[1] == b"\x04\x05\x01",
                  f"bf-bridge-bg active restored: MSP_FC_VERSION failed ({r!r})")
        chk.check(sp.wait_for("BF_BRIDGE_STOP", 8.0),
                  "bf-bridge-bg: bridge stop not logged")
        closed = False
        deadline = time.time() + 4.0
        while time.time() < deadline:
            try:
                if not sock.recv(1024):
                    closed = True
                    break
            except socket.timeout:
                continue
        chk.check(closed, "bf-bridge-bg: client socket not closed on stop")
        sock.close()
    except OSError as exc:
        chk.check(False, f"bf-bridge-bg: TCP failed: {exc}")
    rc, out = sp.finish(timeout=30.0)
    chk.check(rc == 0, f"bf-bridge-bg rc={rc}")
    chk.check("SCENARIO name=bf-bridge-bg" in out, "bf-bridge-bg: scenario log missing")
    chk.check("BF_BRIDGE_ERROR" not in out, "bf-bridge-bg: unexpected bridge error")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "bf-bridge-bg: nan/dropped")
    chk.check(extract_field(out, "bf_bridge") == "stopped",
              f"bf-bridge-bg: bf_bridge={extract_field(out, 'bf_bridge')} (want stopped)")


def run_bf_bridge_tabs_e2e(chk: Checker, app: str, work: Path) -> None:
    """T-147: вкладки Configurator (режимы/моторы/приёмник/CLI) не зависают."""
    sub = work / "bf_bridge_tabs"
    sub.mkdir(parents=True, exist_ok=True)
    sp = StreamProc([app, "--headless", "--scenario", "bf-bridge-tabs",
                     "--width", "640", "--height", "360", "--no-save",
                     "--bf-bridge-port", "0"], sub)
    port = bf_bridge_extract_port("", 20.0, sp)
    chk.check(port > 0, f"bf-bridge-tabs: start not logged (port={port})")
    if port <= 0:
        sp.finish(timeout=10.0)
        return
    cmds = [1, 2, 3, 4, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
            113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,
            127, 128, 129, 130, 131, 132, 133]
    must_ok = [1, 2, 3, 4, 101, 104, 105, 111, 112, 116, 117, 119, 124, 125, 126, 128, 129, 130, 131]
    try:
        sock = socket.create_connection(("127.0.0.1", port), timeout=3.0)
        sock.settimeout(0.2)
        got = msp_collect_burst(sock, cmds, timeout=6.0)
        chk.check(len(got) >= len(cmds),
                  f"bf-bridge-tabs: not all tab requests answered ({len(got)}/{len(cmds)})")
        missing = [c for c in cmds if c not in got]
        chk.check(not missing, f"bf-bridge-tabs: unanswered commands {missing}")
        bad = [c for c in must_ok if c not in got or got[c][0] != 0x3E]
        chk.check(not bad, f"bf-bridge-tabs: expected MSP replies missing/error {bad}")
        chk.check(101 in got and len(got[101][1]) >= 8, "bf-bridge-tabs: MSP_STATUS payload")
        # CLI-вкладка: вход, version, diff all (длинный ответ).
        sock.sendall(b"#")
        data = sock_read_until(sock, b"Entering CLI Mode", timeout=4.0)
        chk.check(b"Entering CLI Mode" in data, f"bf-bridge-tabs: CLI not entered ({data[:64]!r})")
        data = sock_read_until(sock, b"# ", timeout=4.0, start=data)
        chk.check(b"# " in data, f"bf-bridge-tabs: CLI prompt missing ({data[:120]!r})")
        sock.sendall(b"version\r\n")
        data = sock_read_until(sock, b"# ", timeout=4.0)
        chk.check(b"Betaflight" in data and b"4.5.1" in data,
                  f"bf-bridge-tabs: CLI version failed ({data[:120]!r})")
        sock.sendall(b"diff all\r\n")
        data = sock_read_until(sock, b"# ", timeout=6.0)
        chk.check(b"board_name SITL" in data and b"save" in data,
                  f"bf-bridge-tabs: CLI diff all failed ({data[:120]!r})")
        # Пока CLI активен, MSP-вкладки не должны блокировать процесс.
        sock.sendall(b"exit\r\n")
        data = sock_read_until(sock, b"Rebooting", timeout=4.0)
        chk.check(b"Rebooting" in data or sp.wait_for("BF_BRIDGE_REBOOT", 4.0),
                  "bf-bridge-tabs: CLI exit/reboot not acknowledged")
        chk.check(sp.wait_for("BF_BRIDGE_STOP", 10.0),
                  "bf-bridge-tabs: bridge stop not logged")
        sock.close()
    except OSError as exc:
        chk.check(False, f"bf-bridge-tabs: TCP failed: {exc}")
    rc, out = sp.finish(timeout=30.0)
    chk.check(rc == 0, f"bf-bridge-tabs rc={rc}")
    chk.check("SCENARIO name=bf-bridge-tabs" in out, "bf-bridge-tabs: scenario log missing")
    chk.check("BF_BRIDGE_ERROR" not in out, "bf-bridge-tabs: unexpected bridge error")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "bf-bridge-tabs: nan/dropped")


def bf_bridge_save_verify_pitch(chk: Checker, sock: socket.socket, tag: str) -> bytes:
    sock.sendall(b"#")
    data = sock_read_until(sock, b"Entering CLI Mode", timeout=4.0)
    chk.check(b"Entering CLI Mode" in data, f"{tag}: CLI not entered ({data[:64]!r})")
    data = sock_read_until(sock, b"# ", timeout=4.0, start=data)
    chk.check(b"# " in data, f"{tag}: CLI prompt missing ({data[:120]!r})")
    sock.sendall(b"get p_pitch\r\n")
    data = sock_read_until(sock, b"# ", timeout=4.0)
    chk.check(b"p_pitch" in data and b"77" in data,
              f"{tag}: p_pitch=77 not persisted ({data[:160]!r})")
    return data


def run_bf_bridge_save_e2e(chk: Checker, app: str, work: Path) -> None:
    """T-147: CLI set/save/reboot + NVM BF Configurator (reboot и restart)."""
    sub = work / "bf_bridge_save"
    sub.mkdir(parents=True, exist_ok=True)
    settings = sub / "settings_ui.json"
    nvm = sub / "settings_bf_nvm.bin"
    if nvm.exists():
        nvm.unlink()
    sp = StreamProc([app, "--headless", "--scenario", "bf-bridge-save",
                     "--width", "640", "--height", "360",
                     "--settings", str(settings), "--bf-bridge-port", "0"], sub)
    port = bf_bridge_extract_port("", 20.0, sp)
    chk.check(port > 0, f"bf-bridge-save: start not logged (port={port})")
    chk.check("BF_NVM path=" in sp.seen and "enabled=1" in sp.seen,
              f"bf-bridge-save: NVM not enabled in log: {sp.seen[:200]!r}")
    if port <= 0:
        sp.finish(timeout=10.0)
        return
    try:
        sock = socket.create_connection(("127.0.0.1", port), timeout=3.0)
        sock.settimeout(0.2)
        r = msp_wait_reply(sock, 1)
        chk.check(r is not None and r[0] == 0x3E, f"bf-bridge-save: API before save ({r!r})")
        sock.sendall(b"#")
        data = sock_read_until(sock, b"Entering CLI Mode", timeout=4.0)
        chk.check(b"Entering CLI Mode" in data, f"bf-bridge-save: CLI not entered ({data[:64]!r})")
        data = sock_read_until(sock, b"# ", timeout=4.0, start=data)
        chk.check(b"# " in data, f"bf-bridge-save: CLI prompt missing ({data[:120]!r})")
        sock.sendall(b"set p_pitch = 77\r\n")
        data = sock_read_until(sock, b"# ", timeout=4.0)
        chk.check(b"# " in data, f"bf-bridge-save: set not completed ({data[:120]!r})")
        sock.sendall(b"save\r\n")
        data = sock_read_until(sock, b"Rebooting", timeout=4.0)
        chk.check(b"Rebooting" in data or b"# saving" in data,
                  f"bf-bridge-save: save not acknowledged ({data[:160]!r})")
        chk.check(sp.wait_for("BF_BRIDGE_REBOOT requested=1", 6.0),
                  "bf-bridge-save: reboot not logged")
        chk.check(sp.wait_for("BF_NVM_SAVED", 6.0),
                  "bf-bridge-save: NVM snapshot not stored")
        chk.check(sp.wait_for("BF_NVM_LOAD", 6.0),
                  "bf-bridge-save: NVM not reloaded after reboot")
        time.sleep(0.2)
        r = msp_wait_reply(sock, 1, timeout=5.0)
        chk.check(r is not None and r[0] == 0x3E,
                  f"bf-bridge-save: no MSP reply after reboot (hang?) ({r!r})")
        bf_bridge_save_verify_pitch(chk, sock, "bf-bridge-save reboot")
        sock.close()
    except OSError as exc:
        chk.check(False, f"bf-bridge-save: TCP failed: {exc}")
    rc, out = sp.finish(timeout=30.0)
    chk.check(rc == 0, f"bf-bridge-save rc={rc}")
    chk.check("SCENARIO name=bf-bridge-save" in out, "bf-bridge-save: scenario log missing")
    chk.check("BF_BRIDGE_ERROR" not in out, "bf-bridge-save: unexpected bridge error")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "bf-bridge-save: nan/dropped")
    chk.check(nvm.is_file() and nvm.stat().st_size > 0,
              f"bf-bridge-save: NVM file missing/empty: {nvm}")

    # Второй запуск приложения с тем же workspace: настройки переживают restart.
    sp2 = StreamProc([app, "--headless", "--scenario", "bf-bridge-save", "--frames", "150",
                      "--width", "640", "--height", "360",
                      "--settings", str(settings), "--bf-bridge-port", "0"], sub)
    port2 = bf_bridge_extract_port("", 20.0, sp2)
    chk.check(port2 > 0, f"bf-bridge-save restart: start not logged (port={port2})")
    if port2 > 0:
        try:
            sock2 = socket.create_connection(("127.0.0.1", port2), timeout=3.0)
            sock2.settimeout(0.2)
            r = msp_wait_reply(sock2, 1)
            chk.check(r is not None and r[0] == 0x3E,
                      f"bf-bridge-save restart: API failed ({r!r})")
            bf_bridge_save_verify_pitch(chk, sock2, "bf-bridge-save restart")
            sock2.close()
        except OSError as exc:
            chk.check(False, f"bf-bridge-save restart: TCP failed: {exc}")
    rc2, out2 = sp2.finish(timeout=30.0)
    chk.check("BF_NVM_LOAD" in out2, "bf-bridge-save restart: NVM not loaded")
    chk.check(rc2 == 0, f"bf-bridge-save restart rc={rc2}")


def run_bf_bridge_e2e(chk: Checker, app: str, args: argparse.Namespace, work: Path) -> None:
    """T-102 (PP5, Q9): кнопка «Подключить/Отключить» Betaflight Configurator."""
    backend = args.fc_backend
    if backend != "betaflight":
        r = run([app, "--headless", "--scenario", "bf-bridge", "--frames", "60",
                 "--no-save"], work, timeout=60)
        out = r.stdout
        chk.check(r.returncode == 0, f"bf-bridge {backend} rc={r.returncode}: {r.stderr.strip()}")
        chk.check("SCENARIO name=bf-bridge frames=180" in out or
                  "SCENARIO name=bf-bridge" in out,
                  "bf-bridge cleanroom: scenario log missing")
        chk.check("SCREEN from=main to=settings" in out,
                  "bf-bridge cleanroom: settings screen not opened")
        chk.check(extract_field(out, "bf_bridge") == "unavailable",
                  f"bf-bridge cleanroom: bf_bridge={extract_field(out, 'bf_bridge')} "
                  "(want unavailable)")
        chk.check("BF_BRIDGE_START" not in out, "bf-bridge cleanroom: bridge must not start")
        chk.check(_num(out, "bf_bridge_starts") == 0 and
                  _num(out, "bf_bridge_errors") == 0,
                  "bf-bridge cleanroom: unexpected start/error counters")
        chk.check(extract_field(out, "ui_focus") == "8",
                  f"bf-bridge cleanroom: focus={extract_field(out, 'ui_focus')} (want row 8)")
        return

    # betaflight: реальный loopback TCP к живому SITL через кнопку UI.
    sp = StreamProc([app, "--headless", "--scenario", "bf-bridge", "--frames", "180",
                     "--width", "640", "--height", "360", "--no-save",
                     "--bf-bridge-port", "0"], work)
    ok_start = sp.wait_for("BF_BRIDGE_START host=127.0.0.1 port=", 20.0)
    out_now = "".join(sp.lines)
    m = re.search(r"BF_BRIDGE_START host=127\.0\.0\.1 port=(\d+)", out_now)
    port = int(m.group(1)) if m else 0
    chk.check(ok_start and port > 0, f"bf-bridge bf: start not logged (port={port})")
    connected = False
    if port > 0:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=3.0)
            sock.settimeout(0.2)
            connected = True
            msp_exchange(chk, sock, 1, b"$M>\x03\x01", "bf-bridge bf API")
            api_ok = False
            sock.sendall(msp_v1_request(2))
            deadline = time.time() + 4.0
            data = b""
            while time.time() < deadline:
                try:
                    chunk = sock.recv(1024)
                except socket.timeout:
                    continue
                if not chunk:
                    break
                data += chunk
                if b"BTFL" in data:
                    api_ok = True
                    break
            chk.check(api_ok, f"bf-bridge bf variant BTFL (got {data[:48]!r})")
            # мост останавливается по второму CONFIRM (кадр 160) -> соединение закрывается
            chk.check(sp.wait_for("BF_BRIDGE_STOP", 8.0),
                      "bf-bridge bf: stop not logged by button")
            closed = False
            deadline = time.time() + 4.0
            while time.time() < deadline:
                try:
                    chunk = sock.recv(1024)
                except socket.timeout:
                    continue
                if not chunk:
                    closed = True
                    break
            chk.check(closed, "bf-bridge bf: client socket not closed on stop")
            sock.close()
        except OSError as exc:
            chk.check(False, f"bf-bridge bf: TCP connect/exchange failed: {exc}")
    rc, out = sp.finish(timeout=30.0)
    chk.check(rc == 0, f"bf-bridge bf rc={rc}")
    chk.check(connected, "bf-bridge bf: client was not connected")
    chk.check("BF_BRIDGE_CLIENT connected=1" in out, "bf-bridge bf: client connect log missing")
    chk.check("BF_BRIDGE_CLIENT connected=0" in out, "bf-bridge bf: client disconnect log missing")
    chk.check("BF_BRIDGE_ERROR" not in out, "bf-bridge bf: unexpected bridge error")
    chk.check(extract_field(out, "bf_bridge") == "stopped",
              f"bf-bridge bf: summary bf_bridge={extract_field(out, 'bf_bridge')} (want stopped)")
    chk.check(_num(out, "bf_bridge_starts") == 1 and _num(out, "bf_bridge_stops") == 1,
              f"bf-bridge bf: starts={extract_field(out, 'bf_bridge_starts')} "
              f"stops={extract_field(out, 'bf_bridge_stops')} (want 1/1)")
    chk.check((_num(out, "bf_bridge_clients") or 0) >= 1,
              f"bf-bridge bf: clients={extract_field(out, 'bf_bridge_clients')}")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "bf-bridge bf: nan/dropped")

    # Порт занят: Python-слушатель занимает порт -> ошибка и уведомление.
    busy = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    busy.bind(("127.0.0.1", 0))
    busy.listen(1)
    busy_port = busy.getsockname()[1]
    try:
        r = run([app, "--headless", "--scenario", "bf-bridge", "--frames", "60",
                 "--no-save", "--bf-bridge-port", str(busy_port)], work, timeout=60)
    finally:
        busy.close()
    out = r.stdout
    chk.check(r.returncode == 0, f"bf-bridge busy rc={r.returncode}: {r.stderr.strip()}")
    chk.check("BF_BRIDGE_ERROR reason=port_busy" in out,
              f"bf-bridge busy: expected port_busy log, got "
              f"{[ln for ln in out.splitlines() if 'BF_BRIDGE' in ln]}")
    chk.check("BF_BRIDGE_START" not in out, "bf-bridge busy: must not log start")
    chk.check(extract_field(out, "bf_bridge") == "error" and
              _num(out, "bf_bridge_errors") == 1 and
              _num(out, "bf_bridge_starts") == 0,
              f"bf-bridge busy: summary bf_bridge={extract_field(out, 'bf_bridge')} "
              f"errors={extract_field(out, 'bf_bridge_errors')} "
              f"starts={extract_field(out, 'bf_bridge_starts')} (want error/1/0)")

    run_bf_bridge_bg_e2e(chk, app, work)
    run_bf_bridge_tabs_e2e(chk, app, work)
    run_bf_bridge_save_e2e(chk, app, work)


def run_e2e(chk: Checker, args: argparse.Namespace, work: Path) -> int:
    app = str(Path(args.app))
    work.mkdir(parents=True, exist_ok=True)
    for stale in ("settings_ui.json", "settings_graphics.json", "settings_hid.json"):
        if (work / stale).exists():
            (work / stale).unlink()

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
    # T-148: в меню (MAIN/LEVELS/PAUSE/модалка) сцена не рендерится и полёт не
    # тикает; в FLIGHT — рендер/тик/управление возобновляются.
    chk.check(extract_field(out, "frame_scene") == "0" and
              (_num(out, "menu_frames") or 0) > 0 and
              (_num(out, "scene_frames") or 0) > 0,
              f"e2e stage4: scene/menu frames wrong "
              f"(frame_scene={extract_field(out, 'frame_scene')} "
              f"scene_frames={extract_field(out, 'scene_frames')} "
              f"menu_frames={extract_field(out, 'menu_frames')})")
    st_ticks = _num(out, "ticks")
    st_fticks = _num(out, "flight_ticks")
    chk.check((st_ticks or 0) > 0 and st_ticks == st_fticks and
              st_ticks == _num(out, "hid_ticks") and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              f"e2e stage4: ticks={st_ticks} flight_ticks={st_fticks} "
              f"hid_ticks={_num(out, 'hid_ticks')} "
              f"menu_skip={_num(out, 'menu_skip_ticks')}")
    for need in ("RENDER_MODE scene=0 menu=1 screen=main modal=0",
                 "RENDER_MODE scene=0 menu=1 screen=levels modal=0",
                 "RENDER_MODE scene=1 menu=0 screen=flight modal=0",
                 "RENDER_MODE scene=0 menu=1 screen=pause modal=0",
                 "RENDER_MODE scene=0 menu=1 screen=pause modal=2",
                 "RENDER_MODE scene=0 menu=1 screen=main modal=0"):
        chk.check(need in out, f"e2e stage4: missing '{need}'")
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
    chk.check("cal_required=0" in out and "cal_blocked=0" in out,
              "e2e stage4: T-144 blocked synthetic/test input")
    chk.check(_num(out, "flight_starts") == 1, "e2e stage4: flight_starts != 1")
    chk.check(_num(out, "respawns") == 0, "e2e stage4: respawn happened")
    log_osd("e2e stage4", out, args.fc_backend)
    chk.check(flight_osd_ok(out, args.fc_backend),
              f"e2e stage4: osd_cells={extract_field(out, 'osd_cells')} invalid in flight")
    chk.check(extract_field(out, "osd_hash") not in (None, "0x0000000000000000"),
              "e2e stage4: osd_hash missing/zero")
    chk.check((_num(out, "osd_frames") or 0) > 0, "e2e stage4: osd_frames=0 (OSD not rendered)")
    chk.check((_num(out, "osd_seq") or 0) > 0, "e2e stage4: osd_seq=0 (no OSD telemetry)")
    chk.check(extract_field(out, "osd") == "1", "e2e stage4: osd flag != 1")
    chk.check(extract_field(out, "snr_db") == "40.00" and
              extract_field(out, "snr_fixed") == "1" and
              _num(out, "snr_manual") == 0,
              f"e2e stage4: snr_db={extract_field(out, 'snr_db')} "
              f"snr_fixed={extract_field(out, 'snr_fixed')} "
              f"snr_manual={extract_field(out, 'snr_manual')} (want 40.00/1/0)")
    chk.check("SPAWN " in out and "grounded=1" in out, "e2e stage4: no grounded SPAWN log")
    chk.check("COLLIDERS count=43" in out, "e2e stage4: race_ring colliders not in physics")
    # T-134: единый профиль ADR-040 (FC/RC/IMU/tune=0) и проверочные сценарии
    # без демо-стиков.
    chk.check(extract_field(out, "fc_gyro_model") == "1" and
              extract_field(out, "fc_imu_mode") == "1" and
              extract_field(out, "fc_loop_hz") == "8000" and
              extract_field(out, "fc_tune_zero") == "1",
              "e2e stage4: FC parity defaults wrong "
              f"(gyro={extract_field(out, 'fc_gyro_model')} "
              f"imu={extract_field(out, 'fc_imu_mode')} "
              f"loop={extract_field(out, 'fc_loop_hz')} "
              f"tune_zero={extract_field(out, 'fc_tune_zero')})")
    chk.check(extract_field(out, "demo_sticks") == "0",
              "e2e stage4: demo_sticks marker != 0")
    # T-149: загрузка уровня показывает реальные этапы/прогресс 0->100% и завершается полётом.
    validate_load_progress(chk, out, "e2e stage4")

    # 1a2) T-134: проверочный сценарий в полёте (кадр 100) — стики по центру,
    #      газ висения единый (1234 мкс), без демо-стиков; --demo-sticks явно
    #      помечает демо-режим.
    r = run([app, "--headless", "--scenario", "stage4", "--frames", "100",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e stage4-flight rc={r.returncode}: {r.stderr.strip()}")
    chk.check("ui_screen=flight" in out, "e2e stage4-flight: not in FLIGHT at frame 100")
    chk.check(extract_field(out, "frame_scene") == "1" and
              (_num(out, "scene_frames") or 0) > 0 and
              (_num(out, "menu_frames") or 0) > 0 and
              (_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "hid_ticks") or 0) > 0 and
              _num(out, "ticks") == _num(out, "flight_ticks") and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              "e2e stage4-flight: scene/tick mode wrong "
              f"(frame_scene={extract_field(out, 'frame_scene')} "
              f"flight_ticks={_num(out, 'flight_ticks')} "
              f"ticks={_num(out, 'ticks')})")
    chk.check("RENDER_MODE scene=1 menu=0 screen=flight modal=0" in out,
              "e2e stage4-flight: flight render mode log missing")
    chk.check(_num(out, "fc_armed") == 1, "e2e stage4-flight: FC not armed")
    chk.check(extract_field(out, "rc_roll_us") == "1500" and
              extract_field(out, "rc_pitch_us") == "1500" and
              extract_field(out, "rc_yaw_us") == "1500",
              f"e2e stage4-flight: demo sticks present "
              f"(roll={extract_field(out, 'rc_roll_us')} "
              f"pitch={extract_field(out, 'rc_pitch_us')} "
              f"yaw={extract_field(out, 'rc_yaw_us')})")
    chk.check(extract_field(out, "demo_sticks") == "0",
              "e2e stage4-flight: demo_sticks != 0")
    chk.check(extract_field(out, "rc_thr_us") == "1242",
              f"e2e stage4-flight: rc_thr_us={extract_field(out, 'rc_thr_us')} "
              "(want unified hover 1242)")
    chk.check(extract_field(out, "fc_gyro_model") == "1" and
              extract_field(out, "fc_imu_mode") == "1" and
              extract_field(out, "fc_loop_hz") == "8000" and
              extract_field(out, "fc_tune_zero") == "1",
              "e2e stage4-flight: FC parity defaults wrong")
    rd = run([app, "--headless", "--scenario", "stage4", "--frames", "100",
              "--width", "1280", "--height", "720", "--no-save", "--demo-sticks"],
             work, timeout=120)
    outd = rd.stdout
    chk.check(rd.returncode == 0, f"e2e stage4-demo rc={rd.returncode}: {rd.stderr.strip()}")
    chk.check(extract_field(outd, "demo_sticks") == "1",
              "e2e stage4-demo: demo_sticks != 1")
    chk.check(extract_field(outd, "rc_roll_us") != "1500" or
              extract_field(outd, "rc_pitch_us") != "1500" or
              extract_field(outd, "rc_yaw_us") != "1500",
              "e2e stage4-demo: --demo-sticks did not apply demo sticks")

    # 1a3) T-149: выделенная e2e-проверка реального прогресса загрузки уровня:
    #      не константа-заглушка, этапы read/parse/upload/preset/physics/rebind/ready
    #      по порядку, строго растущие проценты, 100% -> FLIGHT_START -> полёт;
    #      повторный запуск даёт идентичную последовательность (детерминизм).
    r = run([app, "--headless", "--scenario", "loading", "--frames", "40",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e loading rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=loading frames=40" in out, "e2e loading: scenario/frames")
    chk.check("SCREEN from=main to=levels" in out, "e2e loading: main->levels")
    chk.check("SCREEN from=levels to=flight" in out, "e2e loading: levels->flight")
    chk.check("ui_screen=flight" in out, "e2e loading: not in FLIGHT after loading")
    chk.check("FLIGHT_START" in out and _num(out, "flight_starts") == 1,
              "e2e loading: flight_start count != 1")
    chk.check((_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "scene_frames") or 0) > 0,
              f"e2e loading: flight did not continue (ticks={_num(out, 'flight_ticks')} "
              f"scene_frames={_num(out, 'scene_frames')})")
    chk.check("nan=0" in out and "ui_dropped=0" in out,
              "e2e loading: nan/dropped")
    validate_load_progress(chk, out, "e2e loading", expect_skipped=True)
    prog1 = parse_load_progress(out)
    r2 = run([app, "--headless", "--scenario", "loading", "--frames", "40",
              "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out2 = r2.stdout
    chk.check(r2.returncode == 0, f"e2e loading repeat rc={r2.returncode}: {r2.stderr.strip()}")
    prog2 = parse_load_progress(out2)
    chk.check(prog1 == prog2 and len(prog1) >= 8,
              f"e2e loading: non-deterministic progress {prog1} != {prog2}")
    chk.check(extract_field(out, "cp_hash") == extract_field(out2, "cp_hash") and
              extract_field(out, "fc_hash") == extract_field(out2, "fc_hash"),
              "e2e loading: final flight hashes differ between identical runs")

    # 1b) T-086 (HR-001-01): выбор пресета/уровня клавиатурой без старта полёта.
    r = run([app, "--headless", "--scenario", "select", "--frames", "40",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e select rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=select" in out, "e2e select: no scenario log")
    chk.check("SCREEN from=main to=levels" in out, "e2e select: main->levels")
    chk.check("SCREEN from=levels to=flight" not in out,
              "e2e select: selection started flight (levels->flight)")
    chk.check("FLIGHT_START" not in out, "e2e select: FLIGHT_START on selection")
    chk.check("REQUEST bits=" not in out, "e2e select: selection emitted start request")
    chk.check("ui_screen=levels" in out, "e2e select: left LEVELS screen")
    chk.check("ui_preset=2" in out and "ui_focus=1" in out,
              "e2e select: keyboard selection did not change preset/level")
    chk.check(_num(out, "flight_starts") == 0, "e2e select: flight_starts != 0")
    chk.check(_num(out, "ui_requests") == 0, "e2e select: ui_requests != 0")

    # 1c) явное подтверждение запускает полёт (bando + 7") и он не падает/респавнится.
    r = run([app, "--headless", "--scenario", "select", "--frames", "300",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=180)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e select-start rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCREEN from=levels to=flight" in out, "e2e select-start: no flight")
    chk.check(out.count("FLIGHT_START") == 1, "e2e select-start: FLIGHT_START count != 1")
    chk.check("bando.mtlvl" in out and "drone_7_longrange.json" in out,
              "e2e select-start: selected level/preset not applied")
    chk.check("ui_screen=flight" in out, "e2e select-start: not in FLIGHT")
    chk.check(_num(out, "respawns") == 0 and _num(out, "crashes") == 0,
              "e2e select-start: respawn/crash during flight")
    chk.check("nan=0" in out, "e2e select-start: nan != 0")
    sy = extract_float(out, "spawn_y")
    pos_y = extract_float(out, "pos_y")
    vel_y = extract_float(out, "vel_y")
    chk.check(sy is not None and abs(sy - 0.11) < 0.005,
              f"e2e select-start: spawn_y={sy} (want grounded ~0.11 for 7\")")
    chk.check(pos_y is not None and pos_y > 0.5,
              f"e2e select-start: pos_y={pos_y} did not take off / fell")
    chk.check(vel_y is not None and abs(vel_y) < 100.0,
              f"e2e select-start: vel_y={vel_y} non-finite")
    chk.check("COLLIDERS count=204" in out, "e2e select-start: bando colliders not in physics")

    # 1d) T-097 (PP2): одиночный клик по уровню выбирает, двойной — запускает полёт.
    #     Сценарий двойного клика кликает уровень 1 (bando) мышью: если бы одиночный
    #     клик стартовал полёт, загрузился бы уровень 0 (race_ring), а не bando.
    r = run([app, "--headless", "--scenario", "dblclick", "--frames", "160",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e dblclick rc={r.returncode}: {r.stderr.strip()}")
    chk.check("mt_app: OK" in out, "e2e dblclick: missing OK")
    chk.check("SCENARIO name=dblclick" in out, "e2e dblclick: no scenario log")
    chk.check("SCREEN from=main to=levels" in out, "e2e dblclick: main->levels")
    chk.check(out.count("SCREEN from=levels to=flight") == 1,
              "e2e dblclick: levels->flight count != 1")
    chk.check(out.count("FLIGHT_START") == 1, "e2e dblclick: FLIGHT_START count != 1")
    chk.check("FLIGHT_START" in out and "bando.mtlvl" in out,
              "e2e dblclick: double click did not start the selected level 1")
    chk.check("ui_screen=flight" in out, "e2e dblclick: not in FLIGHT")
    chk.check(_num(out, "flight_starts") == 1, "e2e dblclick: flight_starts != 1")
    chk.check(_num(out, "ui_requests") == 1, "e2e dblclick: ui_requests != 1")
    chk.check("nan=0" in out, "e2e dblclick: nan != 0")

    # 2) stage4-bando: выбор пресета 3" и уровня bando через UI; запуск БЕЗ
    #    --frames проверяет дефолтную длину сценария (T-090 / A-005: 140
    #    кадров, чтобы пройти паузу/модалку и вернуться в MAIN).
    r = run([app, "--headless", "--scenario", "stage4-bando",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e bando rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=stage4-bando frames=140" in out,
              f"e2e bando: default frames != 140 ({extract_field(out, 'frames')})")
    chk.check("bando.mtlvl" in out, "e2e bando: bando level not loaded")
    chk.check("drone_3_cinewhoop.json" in out, "e2e bando: 3in preset not applied")
    chk.check("COLLIDERS count=204" in out, "e2e bando: bando colliders not in physics")
    chk.check("SCREEN from=levels to=flight" in out, "e2e bando: no flight")
    chk.check("SCREEN from=flight to=pause" in out, "e2e bando: pause not reached by default")
    chk.check("MODAL_OPEN modal=2" in out, "e2e bando: exit modal not opened")
    chk.check("MODAL_CLOSE modal=2 choice=1" in out, "e2e bando: exit modal not confirmed")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e bando: nan/dropped")
    chk.check("ui_screen=main" in out, "e2e bando: did not return to MAIN")
    chk.check(extract_field(out, "frame_scene") == "0" and
              (_num(out, "scene_frames") or 0) > 0 and
              (_num(out, "menu_frames") or 0) > 0 and
              (_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              "e2e bando: T-148 menu/flight render/tick counters wrong")
    chk.check(_num(out, "flight_starts") == 1, "e2e bando: flight_starts != 1")
    chk.check(_num(out, "fc_armed") == 1, "e2e bando: FC not armed in flight")
    log_osd("e2e bando", out, args.fc_backend)
    chk.check(flight_osd_ok(out, args.fc_backend),
              f"e2e bando: osd_cells={extract_field(out, 'osd_cells')} invalid")
    chk.check(extract_field(out, "osd_hash") not in (None, "0x0000000000000000"),
              "e2e bando: osd_hash missing/zero")
    chk.check((_num(out, "osd_frames") or 0) > 0, "e2e bando: osd_frames=0 (OSD not rendered)")
    chk.check((_num(out, "osd_seq") or 0) > 0, "e2e bando: osd_seq=0 (no OSD telemetry)")
    chk.check(extract_field(out, "osd") == "1", "e2e bando: osd flag != 1")
    chk.check(extract_field(out, "snr_db") == "40.00" and
              extract_field(out, "snr_fixed") == "1",
              f"e2e bando: snr_db={extract_field(out, 'snr_db')} "
              f"snr_fixed={extract_field(out, 'snr_fixed')} (want constant 40.00)")
    chk.check(extract_field(out, "demo_sticks") == "0" and
              extract_field(out, "fc_gyro_model") == "1" and
              extract_field(out, "fc_imu_mode") == "1" and
              extract_field(out, "fc_loop_hz") == "8000" and
              extract_field(out, "fc_tune_zero") == "1",
              "e2e bando: parity defaults/demo marker wrong")

    # 2b) T-096 (HR-002-2c, Q3): вариант C — постоянный SNR и ручное изменение
    #     прямо в полёте: сценарий snr жмёт -1 дБ (50), -1 дБ (54), +1 дБ (70).
    r = run([app, "--headless", "--scenario", "snr", "--frames", "100",
             "--width", "1280", "--height", "720", "--no-save"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e snr rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=snr frames=100" in out,
              f"e2e snr: scenario/default frames wrong ({extract_field(out, 'frames')})")
    chk.check("SCREEN from=levels to=flight" in out, "e2e snr: no flight")
    chk.check(out.count("SNR_MANUAL") == 3,
              f"e2e snr: SNR_MANUAL count={out.count('SNR_MANUAL')} (want 3)")
    chk.check("SNR_MANUAL snr_db=38.00" in out and "SNR_MANUAL snr_db=39.00" in out and
              "screen=flight" in out,
              "e2e snr: manual SNR logs missing (want 38.00/39.00 in flight)")
    chk.check(extract_field(out, "snr_db") == "39.00" and
              extract_field(out, "snr_set_db") == "39.00",
              f"e2e snr: summary snr_db={extract_field(out, 'snr_db')} "
              f"snr_set_db={extract_field(out, 'snr_set_db')} (want 39.00)")
    chk.check(extract_field(out, "snr_fixed") == "1" and _num(out, "snr_manual") == 3,
              f"e2e snr: snr_fixed={extract_field(out, 'snr_fixed')} "
              f"snr_manual={extract_field(out, 'snr_manual')}")
    chk.check(_num(out, "fc_armed") == 1 and _num(out, "flight_starts") == 1,
              "e2e snr: not in armed flight")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e snr: nan/dropped")

    # 2c) CLI --snr задаёт стартовый постоянный SNR (в т.ч. низкий => шум).
    r = run([app, "--headless", "--frames", "30", "--width", "640", "--height", "360",
             "--level", str(Path(args.level_bando)), "--preset",
             str(Path(args.presets_dir) / "drone_3_cinewhoop.json"),
             "--no-save", "--snr", "25"], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e snr-cli rc={r.returncode}: {r.stderr.strip()}")
    chk.check(extract_field(out, "snr_db") == "25.00" and
              extract_field(out, "snr_set_db") == "25.00" and
              extract_field(out, "snr_fixed") == "1",
              f"e2e snr-cli: snr_db={extract_field(out, 'snr_db')} "
              f"snr_set_db={extract_field(out, 'snr_set_db')} (want 25.00)")
    chk.check(_num(out, "snr_manual") == 0 and "nan=0" in out, "e2e snr-cli: manual/nan")

    # 3) settings: settings_ui.json (UI-only) + settings_graphics.json (T-114).
    sdir = work / "settings_basic"
    sdir.mkdir(parents=True, exist_ok=True)
    settings = sdir / "settings_ui.json"
    gfx_file = sdir / "settings_graphics.json"
    for p in (settings, gfx_file, sdir / "settings_hid.json"):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "settings", "--frames", "70",
             "--settings", str(settings)], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e settings save rc={r.returncode}: {r.stderr.strip()}")
    # T-148: все кадры сценария — в меню настроек: без рендера сцены и тика.
    chk.check("RENDER_MODE scene=0 menu=1 screen=settings modal=0" in out and
              "RENDER_MODE scene=1" not in out,
              "e2e settings: menu render mode log wrong")
    chk.check(extract_field(out, "ticks") == "0" and
              extract_field(out, "flight_ticks") == "0" and
              extract_field(out, "hid_ticks") == "0" and
              extract_field(out, "scene_frames") == "0" and
              extract_field(out, "menu_frames") == "70" and
              extract_field(out, "frame_scene") == "0" and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              "e2e settings: menu scene render/flight tick not disabled "
              f"(ticks={extract_field(out, 'ticks')} "
              f"scene_frames={extract_field(out, 'scene_frames')})")
    chk.check("SETTINGS_SAVED" in out and "ok=1" in out, "e2e settings: save not ok")
    chk.check("GFX_SAVED path=" in out and "ok=1" in out and "preset=performance" in out,
              "e2e settings: graphics save not ok")
    chk.check(settings.exists(), "e2e settings: settings_ui.json not created")
    chk.check(gfx_file.exists(), "e2e settings: settings_graphics.json not created")
    content = settings.read_text(encoding="utf-8") if settings.exists() else ""
    for needle in ('"lang": "en"', '"units": 1', '"show_fps": 1', '"stick_mode": 1',
                   '"show_stick_indicators": 0', '"a11y_flicker_reduce": 1',
                   '"a11y_flashes": 1', '"drone": {', '"vtx_power_override": 0'):
        chk.check(needle in content, f"e2e settings: missing {needle}")
    for banned in ('"graphics"', '"hud_scale_pct"', '"osd_alpha_pct"',
                   '"internal_scale_pct"', '"resolution"', '"window_mode"', '"quality"'):
        chk.check(banned not in content,
                  f"e2e settings: graphics field {banned} leaked into settings_ui.json")
    gcontent = gfx_file.read_text(encoding="utf-8") if gfx_file.exists() else ""
    try:
        gj = json.loads(gcontent)
    except Exception as exc:  # noqa: BLE001
        gj = {}
        chk.check(False, f"e2e settings: settings_graphics.json invalid: {exc}")
    gs = gj.get("settings", {}) if isinstance(gj, dict) else {}
    chk.check(gj.get("$schema") == "urn:fuckpv:schema:settings_graphics:v1" and
              gj.get("format_version") == 1 and
              gj.get("preset") == "performance" and gj.get("base_preset") == "performance",
              f"e2e settings: graphics header wrong ({gj.get('preset')}/{gj.get('base_preset')})")
    for key, want in (("internal_scale_pct", 25), ("quality", "medium"),
                      ("post_enabled", True), ("post_optics", True), ("post_vtx", False),
                      ("post_grade", True), ("fx_agc", False), ("fx_crt", False),
                      ("fx_vignette", False), ("fx_dither", False),
                      ("fx_saturation", False), ("fx_ca", False),
                      ("visibility_mode", "contrast_presharp"),
                      ("visibility_contrast_strength", 1.5),
                      ("visibility_presharp_strength", 1.0),
                      ("osd", True), ("hud", True), ("osd_mode", "readable"),
                      ("hud_scale_pct", 100), ("osd_alpha_pct", 80),
                      ("camera_profile", 0), ("resolution", "1280x720"),
                      ("resolution_idx", 0), ("window_mode", "window"), ("vsync", True)):
        chk.check(gs.get(key) == want,
                  f"e2e settings: graphics {key}={gs.get(key)!r} (want {want!r})")
    chk.check("settings_saved=1" in out and "gfx_saves=1" in out and
              "gfx_preset=performance" in out and "gfx_loaded=0" in out and
              "gfx_first_run=1" in out and "gfx_corrupt=0" in out,
              "e2e settings: summary save/first-run wrong")
    chk.check("settings_lang=1" in out and "settings_units=1" in out and
              "settings_hud=100" in out and "settings_osd=80" in out and
              "settings_stick_mode=1" in out and "settings_indicators=0" in out,
              "e2e settings: mirror values wrong")

    r = run([app, "--headless", "--frames", "5", "--settings", str(settings)],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e settings load rc={r.returncode}: {r.stderr.strip()}")
    chk.check("settings_source=loaded" in out, "e2e settings: not loaded")
    chk.check("settings_lang=1" in out and "settings_units=1" in out and
              "settings_hud=100" in out and "settings_stick_mode=1" in out and
              "settings_indicators=0" in out,
              "e2e settings: loaded values wrong")
    chk.check("gfx_loaded=1" in out and "gfx_migrated=0" in out and
              "gfx_preset=performance" in out and "gfx_scale=25" in out,
              "e2e settings: graphics not loaded from settings_graphics.json")

    bad_dir = work / "bad_settings"
    bad_dir.mkdir(parents=True, exist_ok=True)
    bad_settings = bad_dir / "settings_ui.json"
    bad_gfx = bad_dir / "settings_graphics.json"
    for p in (bad_settings, bad_gfx):
        if p.exists():
            p.unlink()
    bad_settings.write_text("{not a settings json", encoding="utf-8")
    r = run([app, "--headless", "--frames", "5", "--settings", str(bad_settings)],
            work, timeout=60)
    chk.check(r.returncode == 0, f"e2e settings corrupt rc={r.returncode}: {r.stderr.strip()}")
    chk.check("settings_lang=0" in r.stdout and "nan=0" in r.stdout and
              "gfx_quality=1" in r.stdout and "gfx_res=1280x720" in r.stdout and
              "gfx_preset=performance" in r.stdout and "gfx_corrupt=0" in r.stdout,
              "e2e settings: corrupt fallback failed")
    chk.check(not bad_gfx.exists(),
              "e2e settings: corrupt settings_ui.json created settings_graphics.json")

    # 3b) T-114: «Графика/Видео» — 7 пресетов, Custom, тонкие настройки,
    #     settings_graphics.json, независимость окна/разрешения/VSync, VTX.
    gfxdir = work / "gfx_settings"
    gfxdir.mkdir(parents=True, exist_ok=True)
    gsettings = gfxdir / "settings_ui.json"
    ggfx = gfxdir / "settings_graphics.json"
    for p in (gsettings, ggfx, gfxdir / "settings_hid.json"):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "settings-gfx", "--frames", "160",
             "--settings", str(gsettings)], work, timeout=90)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e gfx save rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SETTINGS_SAVED" in out and "ok=1" in out, "e2e gfx: save not ok")
    chk.check("GFX_SAVED" in out and "ok=1" in out and "preset=custom" in out,
              "e2e gfx: graphics save not ok")
    chk.check(gsettings.exists(), "e2e gfx: settings_ui.json not created")
    chk.check(ggfx.exists(), "e2e gfx: settings_graphics.json not created")
    gcontent = ggfx.read_text(encoding="utf-8") if ggfx.exists() else ""
    try:
        gj = json.loads(gcontent)
    except Exception as exc:  # noqa: BLE001
        gj = {}
        chk.check(False, f"e2e gfx: settings_graphics.json invalid: {exc}")
    gs = gj.get("settings", {}) if isinstance(gj, dict) else {}
    chk.check(gj.get("format_version") == 1 and
              gj.get("$schema") == "urn:fuckpv:schema:settings_graphics:v1" and
              gj.get("preset") == "custom" and gj.get("base_preset") == "competitive",
              f"e2e gfx: preset/base={gj.get('preset')}/{gj.get('base_preset')}")
    for key, want in (("internal_scale_pct", 35), ("quality", "medium"),
                      ("post_enabled", True), ("post_optics", True), ("post_vtx", True),
                      ("post_grade", True), ("fx_agc", True), ("fx_crt", False),
                      ("fx_vignette", True), ("fx_dither", False),
                      ("fx_saturation", False), ("fx_ca", False),
                      ("visibility_mode", "contrast_presharp"),
                      ("osd", False), ("hud", False), ("osd_mode", "realistic"),
                      ("hud_scale_pct", 125), ("osd_alpha_pct", 85),
                      ("resolution", "1600x900"), ("resolution_idx", 1),
                      ("window_mode", "borderless"), ("vsync", False)):
        chk.check(gs.get(key) == want,
                  f"e2e gfx: graphics {key}={gs.get(key)!r} (want {want!r})")
    chk.check("settings_saved=1" in out and "settings_indicators=0" in out and
              "gfx_preset=custom" in out and "gfx_base=competitive" in out and
              "gfx_custom=1" in out and "GFX_CUSTOM base=competitive" in out,
              "e2e gfx: custom summary wrong")
    chk.check("gfx_quality=1" in out and "gfx_vsync=0" in out and "gfx_hud=0" in out and
              "gfx_osd=0" in out and "gfx_osd_mode=0" in out and "gfx_fps=1" in out and
              "gfx_window_mode=borderless" in out and "gfx_res=1600x900" in out and
              "gfx_scale=35" in out and "gfx_passes=7" in out and "gfx_effects=5" in out and
              "gfx_hud_scale=125" in out and "gfx_osd_alpha=85" in out and
              "gfx_scanlines=0" in out and "gfx_crt=0" in out,
              "e2e gfx: live summary gfx fields wrong")
    chk.check("osd_visible=0" in out, "e2e gfx: OSD off not applied in frame")
    chk.check("GFX_APPLIED reason=ui preset=competitive base=competitive custom=0 scale=30 "
              in out and
              "GFX_APPLIED reason=ui preset=custom base=competitive custom=1 scale=35 " in out,
              "e2e gfx: preset/Custom transitions missing")

    r = run([app, "--headless", "--frames", "5", "--settings", str(gsettings)],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e gfx load rc={r.returncode}: {r.stderr.strip()}")
    chk.check("settings_source=loaded" in out and "gfx_loaded=1" in out and
              "gfx_migrated=0" in out and "gfx_corrupt=0" in out,
              "e2e gfx load: graphics file not loaded")
    chk.check(extract_field(out, "width") == "1600" and extract_field(out, "height") == "900",
              f"e2e gfx load: resolution {extract_field(out, 'width')}x"
              f"{extract_field(out, 'height')} (want 1600x900)")
    chk.check(extract_field(out, "window_mode") == "borderless" and
              extract_field(out, "internal_scale_pct") == "35",
              f"e2e gfx load: window_mode={extract_field(out, 'window_mode')} "
              f"scale={extract_field(out, 'internal_scale_pct')}")
    for field, want in (("gfx_preset", "custom"), ("gfx_base", "competitive"),
                        ("gfx_custom", "1"), ("gfx_quality", "1"), ("gfx_vsync", "0"),
                        ("gfx_hud", "0"), ("gfx_osd", "0"), ("gfx_osd_mode", "0"),
                        ("gfx_fps", "1"), ("gfx_scanlines", "0"), ("gfx_crt", "0"),
                        ("gfx_window_mode", "borderless"), ("gfx_res", "1600x900"),
                        ("gfx_scale", "35"), ("gfx_passes", "7"), ("gfx_effects", "5"),
                        ("gfx_hud_scale", "125"), ("gfx_osd_alpha", "85"),
                        ("settings_indicators", "0"), ("osd_visible", "0")):
        chk.check(extract_field(out, field) == want,
                  f"e2e gfx load: {field}={extract_field(out, field)} (want {want})")

    # Явные CLI-опции имеют приоритет над settings_graphics.json (T-117 не сломан).
    r = run([app, "--headless", "--frames", "3", "--width", "640", "--height", "360",
             "--window-mode", "full", "--internal-scale", "30", "--settings", str(gsettings)],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e gfx cli rc={r.returncode}: {r.stderr.strip()}")
    chk.check(extract_field(out, "width") == "640" and extract_field(out, "height") == "360" and
              extract_field(out, "window_mode") == "fullscreen" and
              extract_field(out, "internal_scale_pct") == "30",
              f"e2e gfx cli: w={extract_field(out, 'width')} h={extract_field(out, 'height')} "
              f"mode={extract_field(out, 'window_mode')} "
              f"scale={extract_field(out, 'internal_scale_pct')}")

    # VTX-мощность читается из пресета (3" = 23 dBm), без override (чистый cwd).
    run_dir = work / "vtx_default"
    run_dir.mkdir(parents=True, exist_ok=True)
    for p in run_dir.glob("settings*"):
        p.unlink()
    r = run([app, "--headless", "--frames", "3", "--no-save", "--width", "640",
             "--height", "360", "--level", str(Path(args.level)),
             "--preset", str(Path(args.presets_dir) / "drone_3_cinewhoop.json")],
            run_dir, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0 and extract_field(out, "vtx_preset_dbm") == "23.0" and
              extract_field(out, "vtx_power_dbm") == "23.0",
              f"e2e gfx: 3in VTX preset={extract_field(out, 'vtx_preset_dbm')} "
              f"power={extract_field(out, 'vtx_power_dbm')} (want 23.0)")

    # 3c) T-114: сценарий gfx-presets — 7 пресетов, сброс к пресету, Custom,
    #     предупреждения High/Ultra/True на слабом GPU, сохранение.
    pdir = work / "gfx_presets"
    pdir.mkdir(parents=True, exist_ok=True)
    psettings = pdir / "settings_ui.json"
    pgfx = pdir / "settings_graphics.json"
    for p in (psettings, pgfx):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "gfx-presets", "--frames", "100",
             "--settings", str(psettings)], work, timeout=90)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e gfx-presets rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=gfx-presets frames=100" in out, "e2e gfx-presets: scenario/frames")
    chk.check("GFX_APPLIED reason=ui preset=competitive base=competitive custom=0 scale=30 "
              "quality=medium post=1 passes=7 effects=5 " in out,
              "e2e gfx-presets: Competitive preset not applied (30%, passes 7, effects 5)")
    chk.check("GFX_APPLIED reason=ui preset=custom base=competitive custom=1 scale=35 " in out and
              "GFX_CUSTOM base=competitive" in out,
              "e2e gfx-presets: edit -> Custom (base Competitive) missing")
    ui_lines = [ln for ln in out.splitlines() if "GFX_APPLIED reason=ui " in ln]
    chk.check(sum(1 for ln in ui_lines if "preset=competitive base=competitive custom=0 scale=30 "
                in ln) >= 2,
              "e2e gfx-presets: reset to preset Competitive missing")
    for needle, desc in (
        ("preset=balanced base=balanced custom=0 scale=35 quality=medium post=1 passes=7 "
         "effects=29", "Balanced 35%/effects 29"),
        ("preset=quality base=quality custom=0 scale=40 quality=medium post=1 passes=7 "
         "effects=29", "Quality 40%/effects 29"),
        ("preset=high base=high custom=0 scale=50 quality=high post=1 passes=7 effects=61",
         "High 50%/effects 61/quality high"),
        ("preset=ultra base=ultra custom=0 scale=100 quality=high post=1 passes=7 effects=63 "
         "visibility=off", "Ultra 100%/effects 63/vis off"),
        ("preset=custom base=ultra custom=1 scale=105 quality=high post=1 passes=7 effects=63 "
         "visibility=off", "Custom base Ultra 105%"),
    ):
        chk.check(needle in out, f"e2e gfx-presets: missing {desc}")
    chk.check("GFX_WARNING preset=high gpu=unknown manual=1" in out and
              "GFX_WARNING preset=ultra gpu=unknown manual=1" in out,
              "e2e gfx-presets: High/Ultra warnings missing")
    chk.check("GFX_NOTE key=gfx.warn_gpu_depends" in out and
              "GFX_NOTE key=gfx.warn_ssaa" in out,
              "e2e gfx-presets: GPU-depends/SSAA notes missing")
    chk.check("GFX_SAVED path=" in out and "preset=custom" in out,
              "e2e gfx-presets: not saved")
    chk.check("gfx_preset=custom" in out and "gfx_base=ultra" in out and
              "gfx_custom=1" in out and "gfx_scale=105" in out and
              "gfx_quality=2" in out and "gfx_passes=7" in out and
              "gfx_effects=63" in out and "gfx_visibility=off" in out and
              "gfx_scanlines=1" in out and "gfx_crt=1" in out and
              "gfx_saves=1" in out,
              "e2e gfx-presets: final summary wrong")
    pcontent = pgfx.read_text(encoding="utf-8") if pgfx.exists() else ""
    try:
        pj = json.loads(pcontent)
    except Exception as exc:  # noqa: BLE001
        pj = {}
        chk.check(False, f"e2e gfx-presets: settings_graphics.json invalid: {exc}")
    ps = pj.get("settings", {}) if isinstance(pj, dict) else {}
    chk.check(pj.get("preset") == "custom" and pj.get("base_preset") == "ultra" and
              ps.get("internal_scale_pct") == 105 and ps.get("quality") == "high" and
              ps.get("visibility_mode") == "off" and ps.get("fx_crt") is True,
              f"e2e gfx-presets: saved graphics mismatch preset={pj.get('preset')}/"
              f"{pj.get('base_preset')} scale={ps.get('internal_scale_pct')} "
              f"quality={ps.get('quality')} vis={ps.get('visibility_mode')} "
              f"crt={ps.get('fx_crt')}")

    # 3d) T-114: ручной True (SSAA 125%, предупреждение), неизвестные поля
    #     игнорируются, несовпадение preset+настройки -> Custom, битый файл -> дефолты
    #     в памяти без перезаписи, legacy-миграция из settings_ui.json.
    tdir = work / "gfx_true"
    tdir.mkdir(parents=True, exist_ok=True)
    (tdir / "settings_ui.json").write_text('{"format_version": 1}', encoding="utf-8")
    (tdir / "settings_graphics.json").write_text(
        '{"format_version": 1, "preset": "true", "unknown_field": 123}\n', encoding="utf-8")
    r = run([app, "--headless", "--frames", "3", "--settings", str(tdir / "settings_ui.json")],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0 and "gfx_loaded=1" in out and "gfx_corrupt=0" in out and
              "gfx_preset=true" in out and "gfx_custom=0" in out and
              "gfx_scale=125" in out and "gfx_quality=2" in out and
              "gfx_effects=63" in out and "gfx_visibility=off" in out and
              "GFX_WARNING preset=true gpu=unknown manual=1" in out,
              f"e2e gfx true: preset true not applied/warned "
              f"(preset={extract_field(out, 'gfx_preset')} "
              f"scale={extract_field(out, 'gfx_scale')})")

    mdir = work / "gfx_mismatch"
    mdir.mkdir(parents=True, exist_ok=True)
    (mdir / "settings_ui.json").write_text('{"format_version": 1}', encoding="utf-8")
    (mdir / "settings_graphics.json").write_text(
        '{"format_version": 1, "preset": "ultra", "settings": {"internal_scale_pct": 40}}\n',
        encoding="utf-8")
    r = run([app, "--headless", "--frames", "3", "--settings", str(mdir / "settings_ui.json")],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0 and "gfx_loaded=1" in out and "gfx_preset=custom" in out and
              "gfx_base=ultra" in out and "gfx_custom=1" in out and
              "gfx_scale=40" in out and "gfx_effects=63" in out and
              "gfx_visibility=off" in out and "GFX_CUSTOM base=ultra" in out,
              f"e2e gfx mismatch: preset mismatch did not become Custom base Ultra "
              f"(preset={extract_field(out, 'gfx_preset')} "
              f"base={extract_field(out, 'gfx_base')} scale={extract_field(out, 'gfx_scale')})")

    cdir = work / "gfx_corrupt"
    cdir.mkdir(parents=True, exist_ok=True)
    (cdir / "settings_ui.json").write_text('{"format_version": 1}', encoding="utf-8")
    cgfx = cdir / "settings_graphics.json"
    cgfx.write_text("{broken gfx json\n", encoding="utf-8")
    r = run([app, "--headless", "--frames", "3", "--settings", str(cdir / "settings_ui.json")],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0 and "nan=0" in out and "gfx_corrupt=1" in out and
              "gfx_loaded=0" in out and "gfx_preset=performance" in out and
              "gfx_scale=25" in out and "GFX_WARN_LOAD text=" in out,
              f"e2e gfx corrupt: corrupt file fallback wrong "
              f"(corrupt={extract_field(out, 'gfx_corrupt')} "
              f"preset={extract_field(out, 'gfx_preset')})")
    chk.check(cgfx.read_text(encoding="utf-8") == "{broken gfx json\n",
              "e2e gfx corrupt: corrupt file was overwritten")

    # Legacy settings_ui.json с секцией graphics (T-098) мигрирует один раз.
    ldir = work / "gfx_legacy"
    ldir.mkdir(parents=True, exist_ok=True)
    if (ldir / "settings_graphics.json").exists():
        (ldir / "settings_graphics.json").unlink()
    lsettings = ldir / "settings_ui.json"
    lsettings.write_text(
        '{"format_version": 1, "lang": "ru", "graphics": {"osd": 0, "hud": 0, '
        '"osd_mode": "realistic", "scanlines": 1, "crt": 0}, '
        '"drone": {"vtx_power_override": 0}}\n', encoding="utf-8")
    r = run([app, "--headless", "--frames", "5", "--settings", str(lsettings),
             "--width", "640", "--height", "360"], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0 and "settings_source=loaded" in out and
              "gfx_migrated=1" in out and "gfx_loaded=1" in out and
              "gfx_preset=custom" in out and "gfx_base=performance" in out and
              "gfx_osd=0" in out and "gfx_hud=0" in out and "gfx_osd_mode=0" in out and
              "gfx_visibility=off" in out and "gfx_passes=7" in out and
              "gfx_effects=63" in out and "gfx_scale=25" in out and
              "gfx_quality=2" in out and "gfx_scanlines=1" in out and
              "gfx_crt=1" in out and "osd_visible=0" in out,
              "e2e gfx legacy: migration from settings_ui.json wrong")
    chk.check((ldir / "settings_graphics.json").exists(),
              "e2e gfx legacy: migrated settings_graphics.json not created")
    r2 = run([app, "--headless", "--frames", "3", "--settings", str(lsettings)],
             work, timeout=60)
    chk.check(r2.returncode == 0 and "gfx_migrated=0" in r2.stdout and
              "gfx_loaded=1" in r2.stdout and "gfx_preset=custom" in r2.stdout,
              "e2e gfx legacy: second run migrated again")

    # «Режим стиков» реально меняет оси полёта (Mode 2 vs Mode 1, Q12).
    sm1 = work / "settings_stick_mode1.json"
    if (work / "settings_graphics.json").exists():
        (work / "settings_graphics.json").unlink()
    sm1.write_text('{"format_version": 1, "stick_mode": 1}\n', encoding="utf-8")
    r0 = run([app, "--headless", "--scenario", "snr", "--frames", "100",
              "--width", "1280", "--height", "720", "--no-save"], work, timeout=90)
    r1 = run([app, "--headless", "--scenario", "snr", "--frames", "100",
              "--width", "1280", "--height", "720", "--settings", str(sm1)],
             work, timeout=90)
    t0 = extract_field(r0.stdout, "rc_thr_us")
    t1 = extract_field(r1.stdout, "rc_thr_us")
    chk.check(r0.returncode == 0 and r1.returncode == 0 and
              "settings_stick_mode=1" in r1.stdout and t0 is not None and
              t1 is not None and t0 != t1,
              f"e2e gfx: stick mode 1 did not remap flight axes "
              f"(thr mode2={t0}, mode1={t1})")

    # 4) input: клавиатурная навигация/пауза/возврат/язык/OSD.
    # T-149: события после старта полёта сдвинуты на +8 кадров под реальную
    # загрузку (7 этапов + кадр готовности); проверки ниже синхронизированы.
    r = run([app, "--headless", "--scenario", "input", "--frames", "90", "--no-save"],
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
    chk.check(out.count("RENDER_MODE scene=0 menu=1 screen=pause modal=0") >= 2 and
              "RENDER_MODE scene=1 menu=0 screen=flight modal=0" in out,
              "e2e input: T-148 pause/flight render mode transitions missing")
    chk.check(extract_field(out, "frame_scene") == "0" and
              (_num(out, "scene_frames") or 0) > 0 and
              (_num(out, "menu_frames") or 0) > 0 and
              (_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              "e2e input: T-148 counters wrong in pause")

    # 4b) T-148: в паузе нет полётного тика/управления и рендера сцены (два
    #     прогона в одной паузе: кадры 70 и 80 — состояние FC/физики неизменно,
    #     а меню/UI продолжает работать); после выхода из паузы полёт и рендер
    #     сцены возобновляются.
    rp70 = run([app, "--headless", "--scenario", "input", "--frames", "80",
                "--width", "640", "--height", "360", "--no-save"], work, timeout=120)
    out70 = rp70.stdout
    chk.check(rp70.returncode == 0, f"e2e input-pause70 rc={rp70.returncode}: {rp70.stderr.strip()}")
    chk.check("ui_screen=pause" in out70 and extract_field(out70, "frame_scene") == "0",
              "e2e input-pause70: not paused / scene rendered")
    for field in ("ticks", "flight_ticks", "hid_ticks", "cp_hash", "fc_hash",
                  "scene_frames"):
        chk.check(extract_field(out70, field) == extract_field(out, field),
                  f"e2e input-pause: {field} changed while paused "
                  f"({extract_field(out70, field)} != {extract_field(out, field)})")
    chk.check(_num(out, "menu_frames") == (_num(out70, "menu_frames") or 0) + 10 and
              (_num(out, "menu_skip_ticks") or 0) > (_num(out70, "menu_skip_ticks") or 0) and
              _num(out, "ui_frames") == (_num(out70, "ui_frames") or 0) + 10,
              "e2e input-pause: menu frames/skips/UI frames did not advance while paused")
    rp56 = run([app, "--headless", "--scenario", "input", "--frames", "64",
                "--width", "640", "--height", "360", "--no-save"], work, timeout=120)
    out56 = rp56.stdout
    rp62 = run([app, "--headless", "--scenario", "input", "--frames", "70",
                "--width", "640", "--height", "360", "--no-save"], work, timeout=120)
    out62 = rp62.stdout
    chk.check(rp56.returncode == 0 and rp62.returncode == 0,
              f"e2e input-resume rc={rp56.returncode}/{rp62.returncode}")
    chk.check("ui_screen=pause" in out56 and extract_field(out56, "frame_scene") == "0",
              "e2e input-resume: frame 64 not paused")
    chk.check("ui_screen=flight" in out62 and extract_field(out62, "frame_scene") == "1" and
              "SCREEN from=pause to=flight" in out62 and "RESUME" in out62,
              "e2e input-resume: flight did not resume at frame 70")
    chk.check((_num(out62, "ticks") or 0) > (_num(out56, "ticks") or 0) and
              (_num(out62, "flight_ticks") or 0) > (_num(out56, "flight_ticks") or 0) and
              (_num(out62, "hid_ticks") or 0) > (_num(out56, "hid_ticks") or 0) and
              (_num(out62, "scene_frames") or 0) > (_num(out56, "scene_frames") or 0) and
              extract_field(out62, "cp_hash") != extract_field(out56, "cp_hash") and
              extract_field(out62, "fc_hash") != extract_field(out56, "fc_hash"),
              "e2e input-resume: flight tick/render/hashes did not resume")
    chk.check(_num(out62, "fc_armed") == 1 and "nan=0" in out62,
              "e2e input-resume: FC not armed or nan after resume")

    # 5) T-099 calib: 6 шагов, удержание краёв, 4 направления (в т.ч. инверсия),
    #    deadzone/trim per-axis, сохранение settings_calibration.json отдельно от
    #    settings_ui.json и профиля HID; профиль и калибровка читаются обратно.
    cal_settings = work / "cal_settings.json"
    hid_out = work / "input_profile_custom.json"
    cal_file = work / "settings_calibration.json"
    for p in (cal_settings, hid_out, cal_file):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "calib", "--frames", "200",
             "--settings", str(cal_settings), "--hid-profile-out", str(hid_out)],
            work, timeout=180)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e calib rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=calib frames=200" in out, "e2e calib: scenario/frames")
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
    chk.check("CAL_STEP step=2 status=2" not in out, "e2e calib: step 2 error")
    chk.check("CAL_STEP step=5 status=2" not in out, "e2e calib: finish error")
    chk.check("CAL_STATE required=1 valid=0 blocked=1" in out,
              "e2e calib: T-144 uncalibrated state not reported (must block)")
    chk.check("CAL_STATE required=1 valid=1 blocked=0" in out,
              "e2e calib: T-144 calibration did not unblock without restart")
    chk.check("CAL_COMPLETED result=0" in out, "e2e calib: wizard did not complete ok")
    chk.check("REQUEST bits=0x000a0000" in out, "e2e calib: SAVE|SAVE_HID_PROFILE req")
    chk.check("HID_PROFILE_SAVED" in out and "ok=1" in out, "e2e calib: profile save failed")
    chk.check("CALIBRATION_SAVED path=settings_calibration.json ok=1" in out,
              "e2e calib: calibration save failed")
    chk.check("SCREEN from=settings to=calibration" in out, "e2e calib: calibration not opened")
    chk.check("SCREEN from=calibration to=settings" in out, "e2e calib: calibration back")
    chk.check("SCREEN from=settings to=bindings" in out, "e2e calib: bindings not opened")
    chk.check("SCREEN from=bindings to=settings" in out, "e2e calib: bindings back")
    chk.check("hid_profile_saved=1" in out, "e2e calib: summary profile saved != 1")
    chk.check("calibration_saved=1" in out, "e2e calib: summary calibration saved != 1")
    chk.check("cal_required=1" in out and "cal_valid=1" in out and "cal_blocked=0" in out and
              "cal_found=1" in out, "e2e calib: T-144 final calibration state wrong")
    chk.check("cal_center_warn=1" in out,
              "e2e calib: T-144 nonzero trim/center warning not reported")
    # T-148: калибровка/привязки — экраны меню: полётный тик/управление и
    # рендер сцены отключены, поэтому blocked-ticks именно полётного тика = 0
    # (блокировка подтверждена CAL_STATE/cal_blocked=1/FLIGHT_BLOCKED).
    chk.check(extract_field(out, "ticks") == "0" and
              extract_field(out, "flight_ticks") == "0" and
              extract_field(out, "hid_ticks") == "0" and
              extract_field(out, "scene_frames") == "0" and
              extract_field(out, "frame_scene") == "0" and
              "RENDER_MODE scene=0 menu=1 screen=calibration" in out and
              "RENDER_MODE scene=0 menu=1 screen=bindings" in out and
              "RENDER_MODE scene=1" not in out,
              "e2e calib: T-148 menu tick/render not disabled")
    chk.check(extract_field(out, "cal_blocked_ticks") == "0",
              "e2e calib: blocked flight ticks while only in menu")
    chk.check(hid_out.exists(), "e2e calib: HID profile file not created")
    chk.check(cal_file.exists(), "e2e calib: settings_calibration.json not created")
    chk.check(not (work / "calibration_settings.json").exists(),
              "e2e calib: wrong calibration filename created")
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
    by_ch = {c.get("channel"): c for c in chans}
    for c in chans:
        if c.get("channel", -1) not in (0, 1, 2, 3):
            continue
        chk.check(c.get("min", 1) <= 5 and c.get("max", -1) >= 2040,
                  f"e2e calib: channel {c.get('channel')} min/max not calibrated")
        chk.check(1015 <= c.get("center", -1) <= 1033,
                  f"e2e calib: channel {c.get('channel')} center not captured")
    chk.check(by_ch.get(0, {}).get("invert") is False and
              by_ch.get(1, {}).get("invert") is True and
              by_ch.get(2, {}).get("invert") is False and
              by_ch.get(3, {}).get("invert") is False,
              "e2e calib: per-axis inversion flags exported")
    chk.check(abs(float(by_ch.get(0, {}).get("deadband", 0)) - 0.02) < 1e-6 and
              abs(float(by_ch.get(0, {}).get("trim", 0)) - 0.01) < 1e-6,
              "e2e calib: step 4 deadzone/trim exported")
    cj = {}
    cdev = {}
    axes = {}
    try:
        cj = json.loads(cal_file.read_text(encoding="utf-8"))
        cdev = cj["devices"]
        centry = cdev.get("test:default") or next(iter(cdev.values()))
        axes = centry["axes"]
    except Exception as exc:  # noqa: BLE001
        axes = {}
        chk.check(False, f"e2e calib: calibration JSON invalid: {exc}")
    chk.check(isinstance(cj, dict) and cj.get("format_version") == 2,
              "e2e calib: calibration format_version (v2)")
    chk.check(isinstance(cdev, dict) and "test:default" in cdev and
              centry.get("kind") == "test" and centry.get("shared") is False,
              "e2e calib: T-144 device entry key/kind")
    for name, ch_idx, inv in (("roll", 0, False), ("pitch", 1, True),
                              ("yaw", 3, False), ("throttle", 2, False)):
        ax = axes.get(name, {})
        chk.check(ax.get("src_axis") == ch_idx and ax.get("invert") is inv,
                  f"e2e calib: axis {name} mapping/invert")
        chk.check(-1.001 <= float(ax.get("min", 0.0)) <= -0.999 and
                  0.999 <= float(ax.get("max", 0.0)) <= 1.001 and
                  abs(float(ax.get("center", 1.0))) < 0.01,
                  f"e2e calib: axis {name} min/center/max")
    chk.check(abs(float(axes.get("roll", {}).get("deadzone", 0)) - 0.02) < 1e-6 and
              abs(float(axes.get("roll", {}).get("trim", 0)) - 0.01) < 1e-6,
              "e2e calib: roll deadzone/trim in calibration file")
    r = run([app, "--headless", "--frames", "2", "--no-save",
             "--hid-profile", str(hid_out)], work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: profile reload rc={r.returncode}: {r.stderr.strip()}")
    chk.check("hid_profile_loaded=1" in r.stdout, "e2e calib: profile not reloaded")
    # calibration applied on load (with explicit settings path enabling disk reads)
    r = run([app, "--headless", "--frames", "2", "--settings", str(cal_settings),
             "--hid-profile", str(hid_out)], work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: calibration load rc={r.returncode}: {r.stderr.strip()}")
    chk.check("CALIBRATION_LOADED path=settings_calibration.json ok=1 migrated=0 skipped=0"
              in r.stdout, "e2e calib: calibration not loaded")
    chk.check("calibration_loaded=1" in r.stdout, "e2e calib: summary calibration_loaded")
    # corrupt calibration is validated/ignored without breaking startup
    bad_cal = work / "bad_calibration.json"
    bad_cal.write_text("{not a calibration json", encoding="utf-8")
    r = run([app, "--headless", "--frames", "2", "--settings", str(cal_settings),
             "--calibration", str(bad_cal), "--hid-profile", str(hid_out)],
            work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: corrupt calibration rc={r.returncode}")
    chk.check("CALIBRATION_LOADED path=" in r.stdout and "ok=0" in r.stdout,
              "e2e calib: corrupt calibration not reported")
    chk.check("calibration ignored" in r.stderr, "e2e calib: corrupt calibration no warning")
    chk.check("calibration_loaded=0" in r.stdout, "e2e calib: corrupt calibration loaded")
    # legacy filename migration calibration_settings.json -> settings_calibration.json
    leg_dir = work / "legacy_cal"
    leg_dir.mkdir(parents=True, exist_ok=True)
    leg_new = leg_dir / "settings_calibration.json"
    leg_old = leg_dir / "calibration_settings.json"
    if leg_new.exists():
        leg_new.unlink()
    leg_old.write_text(cal_file.read_text(encoding="utf-8"), encoding="utf-8")
    r = run([app, "--headless", "--frames", "2", "--settings", str(cal_settings),
             "--calibration", str(leg_new), "--hid-profile", str(hid_out)],
            work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: legacy migration rc={r.returncode}: {r.stderr.strip()}")
    chk.check("ok=1 migrated=1" in r.stdout, "e2e calib: legacy migration not logged")
    chk.check(leg_new.exists(), "e2e calib: migrated settings_calibration.json missing")
    # T-144: миграция старого одиночного JSON v1 -> v2 по ключу устройства.
    v1_dir = work / "v1_migrate"
    v1_dir.mkdir(parents=True, exist_ok=True)
    v1_file = v1_dir / "settings_calibration.json"
    v1_file.write_text(json.dumps({
        "format_version": 1,
        "axes": {
            "roll": {"src_axis": 0, "invert": False, "min": -1.0, "center": 0.0, "max": 1.0,
                     "deadzone": 0.01, "trim": 0.0},
            "pitch": {"src_axis": 1, "invert": False, "min": -1.0, "center": 0.0, "max": 1.0,
                      "deadzone": 0.01, "trim": 0.0},
            "yaw": {"src_axis": 3, "invert": False, "min": -1.0, "center": 0.0, "max": 1.0,
                    "deadzone": 0.01, "trim": 0.0},
            "throttle": {"src_axis": 2, "invert": False, "min": -1.0, "center": 0.0, "max": 1.0,
                         "deadzone": 0.01, "trim": 0.0},
        },
    }), encoding="utf-8")
    r = run([app, "--headless", "--frames", "2", "--settings", str(v1_dir / "settings_ui.json"),
             "--calibration", str(v1_file), "--hid-profile", str(hid_out)], work, timeout=60)
    chk.check(r.returncode == 0, f"e2e calib: v1 migration rc={r.returncode}: {r.stderr.strip()}")
    chk.check("ok=1 migrated=1" in r.stdout, "e2e calib: v1 JSON migration not logged")
    try:
        vj = json.loads(v1_file.read_text(encoding="utf-8"))
    except Exception as exc:  # noqa: BLE001
        vj = {}
        chk.check(False, f"e2e calib: migrated v1 JSON invalid: {exc}")
    chk.check(vj.get("format_version") == 2 and
              "test:default" in vj.get("devices", {}),
              "e2e calib: v1 calibration not migrated to v2 device entry")
    chk.check("calibration_loaded=1" in r.stdout,
              "e2e calib: v1 calibration not applied")
    # T-144: блокировка неоткалиброванного пульта и разрешение после калибровки.
    cb_dir = work / "calblock_fresh"
    cb_dir.mkdir(parents=True, exist_ok=True)
    r = run([app, "--headless", "--scenario", "calblock", "--frames", "60",
             "--settings", str(cb_dir / "settings_ui.json"),
             "--calibration", str(cb_dir / "settings_calibration.json")],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e calblock fresh rc={r.returncode}: {r.stderr.strip()}")
    chk.check("CAL_STATE required=1 valid=0 blocked=1" in out,
              "e2e calblock: uncalibrated device not blocked")
    chk.check("FLIGHT_BLOCKED reason=calibration_required" in out,
              "e2e calblock: flight start not blocked")
    chk.check("FLIGHT_START" not in out, "e2e calblock: flight started while blocked")
    chk.check("cal_required=1" in out and "cal_blocked=1" in out and
              "cal_found=0" in out and "flight_starts=0" in out,
              "e2e calblock: summary blocked state wrong")
    chk.check((_num(out, "cal_flight_blocked") or 0) >= 1,
              "e2e calblock: blocked flight counter not set")
    chk.check(extract_field(out, "flight_ticks") == "0" and
              extract_field(out, "hid_ticks") == "0" and
              extract_field(out, "scene_frames") == "0" and
              "RENDER_MODE scene=1" not in out,
              "e2e calblock: T-148 menu tick/render active while blocked")
    # после калибровки (cal_file от сценария calib, test:default) полёт разрешён
    r = run([app, "--headless", "--scenario", "calblock", "--frames", "60",
             "--settings", str(cal_settings), "--calibration", str(cal_file)],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e calblock cal rc={r.returncode}: {r.stderr.strip()}")
    chk.check("CAL_STATE required=1 valid=1 blocked=0" in out,
              "e2e calblock: calibrated device still blocked")
    chk.check("FLIGHT_START" in out and "flight_starts=1" in out,
              "e2e calblock: flight not allowed after calibration")
    chk.check("cal_blocked=0" in out and "cal_found=1" in out and "cal_valid=1" in out,
              "e2e calblock: calibrated summary state wrong")
    # Исключения T-144: клавиатура/виртуальный/тестовый ввод не блокируются.
    r = run([app, "--headless", "--frames", "2", "--input", "keyboard", "--no-save"],
            work, timeout=60)
    chk.check(r.returncode == 0, f"e2e keyboard exception rc={r.returncode}: {r.stderr.strip()}")
    chk.check("cal_required=0" in r.stdout and "cal_blocked=0" in r.stdout,
              "e2e keyboard: T-144 blocked keyboard input")
    # separate reset of calibration (settings_calibration.json) vs settings_ui.json
    reset_out = work / "input_profile_reset.json"
    if reset_out.exists():
        reset_out.unlink()
    settings_before = settings.read_text(encoding="utf-8")
    r = run([app, "--headless", "--scenario", "calreset", "--frames", "80",
             "--settings", str(settings), "--hid-profile", str(hid_out),
             "--hid-profile-out", str(reset_out)], work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e calreset rc={r.returncode}: {r.stderr.strip()}")
    chk.check("REQUEST bits=0x000a0000" in out, "e2e calreset: SAVE|SAVE_HID_PROFILE req")
    chk.check("CALIBRATION_SAVED path=settings_calibration.json ok=1" in out,
              "e2e calreset: calibration save failed")
    chk.check("HID_PROFILE_SAVED path=" in out and "ok=1" in out,
              "e2e calreset: profile save failed")
    chk.check(settings.read_text(encoding="utf-8") == settings_before,
              "e2e calreset: settings_ui.json changed by calibration reset")
    cj = json.loads(cal_file.read_text(encoding="utf-8"))
    cdev = cj.get("devices", {})
    centry = cdev.get("test:default") or next(iter(cdev.values()), {})
    caxes = centry.get("axes", {})
    for name in ("roll", "pitch", "yaw", "throttle"):
        ax = caxes.get(name, {})
        chk.check(ax.get("invert") is False and float(ax.get("min", 1)) == 0.0 and
                  float(ax.get("center", 1)) == 0.0 and float(ax.get("max", 1)) == 0.0 and
                  float(ax.get("deadzone", 1)) == 0.0 and float(ax.get("trim", 1)) == 0.0,
                  f"e2e calreset: axis {name} not reset")
    chk.check(reset_out.exists(), "e2e calreset: reset profile not written")
    rj = json.loads(reset_out.read_text(encoding="utf-8"))
    rch = {c.get("channel"): c for c in rj["profile"]["channels"]}
    for idx in (0, 1, 2, 3):
        c = rch.get(idx, {})
        chk.check(c.get("invert") is False and float(c.get("deadband", 1)) == 0.0 and
                  float(c.get("trim", 1)) == 0.0,
                  f"e2e calreset: profile channel {idx} not reset")

    # 5c) T-100 (HR-002-8j1..8j4): bindings — фронт AUX4 вверх привязывает FREE AUX,
    #     нисходящий фронт AUX2 игнорируется, диапазон правится стрелками и
    #     сохраняется/читается обратно из HID-профиля.
    bind_settings = work / "bind_settings.json"
    bind_out = work / "input_profile_bindings.json"
    for p in (bind_settings, bind_out):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "bindings", "--frames", "160",
             "--settings", str(bind_settings), "--hid-profile-out", str(bind_out)],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e bindings rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=bindings frames=160" in out, "e2e bindings: scenario/frames")
    chk.check("SCREEN from=settings to=bindings" in out, "e2e bindings: bindings not opened")
    chk.check("SCREEN from=bindings to=settings" in out, "e2e bindings: bindings back")
    chk.check("HID_PROFILE_SAVED" in out and "ok=1" in out,
              "e2e bindings: profile save failed")
    chk.check((_num(out, "hid_profile_saved") or 0) >= 1,
              "e2e bindings: summary profile saved < 1")
    chk.check(bind_out.exists(), "e2e bindings: HID profile file not created")
    bcontent = bind_out.read_text(encoding="utf-8") if bind_out.exists() else ""
    try:
        bj = json.loads(bcontent)
        bsw = bj["profile"]["switches"]
    except Exception as exc:  # noqa: BLE001
        bsw = []
        chk.check(False, f"e2e bindings: profile JSON invalid: {exc}")
    free_sw = next((s for s in bsw if s.get("name") == "free_aux"), None)
    chk.check(free_sw is not None, "e2e bindings: free_aux switch not saved")
    if free_sw is not None:
        chk.check(free_sw.get("aux_channel") == 3,
                  f"e2e bindings: free_aux aux_channel={free_sw.get('aux_channel')} (want 3)")
        chk.check(free_sw.get("source") == "axis" and free_sw.get("index") == 7,
                  "e2e bindings: free_aux source/index != axis/7")
        chk.check(free_sw.get("positions") == 2, "e2e bindings: free_aux positions != 2")
        th = free_sw.get("threshold_milli", [])
        chk.check(len(th) == 2 and th[0] == 364 and th[1] == 955,
                  f"e2e bindings: free_aux threshold_milli={th} (want [364, 955])")
    arm_sw = next((s for s in bsw if s.get("name") == "arm"), None)
    chk.check(arm_sw is not None and arm_sw.get("aux_channel") == 0,
              "e2e bindings: arm binding changed unexpectedly")
    r = run([app, "--headless", "--frames", "2", "--no-save",
             "--hid-profile", str(bind_out)], work, timeout=60)
    chk.check(r.returncode == 0,
              f"e2e bindings: profile reload rc={r.returncode}: {r.stderr.strip()}")
    chk.check("hid_profile_loaded=1" in r.stdout, "e2e bindings: profile not reloaded")

    # 5b) T-094 (HR-002-2g): R в полёте после 3 с (раньше модалка не открывалась
    #     над FLIGHT и R молчал) и R в паузе (раньше UI игнорировал R в PAUSE).
    r = run([app, "--headless", "--scenario", "restart", "--no-save"], work, timeout=180)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e restart rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=restart frames=230" in out, "e2e restart: scenario/frames")
    chk.check(out.count("RESTART quick=1") == 2,
              f"e2e restart: RESTART quick count={out.count('RESTART quick=1')} (want 2)")
    chk.check("SCREEN from=flight to=pause" in out, "e2e restart: pause not reached")
    chk.check("SCREEN from=pause to=flight" in out, "e2e restart: R in pause did not resume")
    chk.check("ui_screen=flight" in out, "e2e restart: final screen != flight")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e restart: nan/dropped")

    # 5c) T-101 (PP3): hot-plug HID и выбор устройства при нескольких HID
    #     (виртуальные устройства через внутренний тестовый хук; e2e/headless).
    hp_dir = work / "hotplug"
    hp_dir.mkdir(parents=True, exist_ok=True)
    hp_settings = hp_dir / "settings_ui.json"
    hp_hid = hp_dir / "settings_hid.json"
    for p in (hp_settings, hp_hid):
        if p.exists():
            p.unlink()
    r = run([app, "--headless", "--scenario", "hotplug", "--settings", str(hp_settings)],
            work, timeout=120)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e hotplug rc={r.returncode}: {r.stderr.strip()}")
    chk.check("mt_app: OK" in out, "e2e hotplug: missing OK")
    chk.check("SCENARIO name=hotplug frames=190" in out, "e2e hotplug: scenario/frames")
    chk.check("SCREEN from=main to=settings" in out, "e2e hotplug: settings not opened")
    chk.check("HID_DEVICE_SETTINGS" in out and "loaded=0" in out,
              "e2e hotplug: fresh settings not reported")
    chk.check('evt=attached devices=2 active=0 selected=0 backend=replay '
              'keyboard_fallback=0 manual_keyboard=0 path=virtual://hp-a' in out,
              "e2e hotplug: second device attach/active A wrong")
    chk.check("HID_DEVICE_SELECT source=key slot=1 index=1 path=virtual://hp-b ok=1" in out,
              "e2e hotplug: select B key did not switch")
    chk.check("HID_DEVICE_SAVED" in out and "ok=1" in out,
              "e2e hotplug: selection not saved")
    chk.check(out.count("HID_DEVICE_SAVED") >= 3, "e2e hotplug: expected >=3 saves")
    chk.check('evt=switched devices=2 active=0 selected=0 backend=replay '
              'keyboard_fallback=0 manual_keyboard=0 path=virtual://hp-b '
              'product="Virtual Pocket B"' in out,
              "e2e hotplug: switch to B not logged")
    chk.check('evt=detached devices=1 active=0 selected=0' in out and
              'path=virtual://hp-b' in out,
              "e2e hotplug: detach A / keep B not logged")
    chk.check("HID_DEVICE_SELECT source=key slot=1 index=-1 path=keyboard ok=1" in out,
              "e2e hotplug: keyboard selection via UI keys failed")
    chk.check('evt=switched+keyboard_fallback devices=1 active=-1 selected=-1 '
              'backend=keyboard keyboard_fallback=1 manual_keyboard=1' in out,
              "e2e hotplug: manual keyboard fallback not logged")
    chk.check('evt=attached devices=2 active=-1 selected=-1 backend=keyboard '
              'keyboard_fallback=1 manual_keyboard=1' in out,
              "e2e hotplug: manual keyboard overridden by attach")
    chk.check("HID_DEVICE_SELECT source=key slot=0 index=0 path=virtual://hp-b ok=1" in out,
              "e2e hotplug: leaving manual keyboard failed")
    chk.check('evt=switched+keyboard_left devices=2 active=0 selected=0' in out,
              "e2e hotplug: keyboard->device switch not logged")
    chk.check('evt=detached+switched devices=1' in out and
              'path=virtual://hp-a' in out,
              "e2e hotplug: active B detach did not switch to A")
    chk.check(out.count('evt=detached+switched+keyboard_fallback devices=0') >= 2,
              "e2e hotplug: last-device detach did not fall back to keyboard")
    chk.check('evt=attached+switched+keyboard_left devices=1' in out and
              'path=virtual://hp-b' in out,
              "e2e hotplug: reattach did not leave keyboard")
    chk.check("hid_hotplug_devices=0" in out and "hid_hotplug_selected=-1" in out and
              "hid_hotplug_keyboard=1" in out and "hid_hotplug_manual_kb=0" in out,
              "e2e hotplug: final hotplug summary wrong")
    chk.check(_num(out, "hid_hotplug_switches") == 7,
              f"e2e hotplug: switches={_num(out, 'hid_hotplug_switches')}")
    chk.check(_num(out, "hid_hotplug_events") == 10,
              f"e2e hotplug: events={_num(out, 'hid_hotplug_events')}")
    chk.check("hid_device_loaded=0" in out and "hid_device_saved=3" in out,
              "e2e hotplug: device settings summary wrong")
    chk.check("hid_mode=keyboard" in out, "e2e hotplug: final HID mode != keyboard")
    chk.check("cal_required=0" in out and "cal_blocked=0" in out,
              "e2e hotplug: T-144 blocked virtual HID input")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e hotplug: nan/dropped")
    chk.check(hp_hid.exists(), "e2e hotplug: settings_hid.json not created")
    hcontent = hp_hid.read_text(encoding="utf-8") if hp_hid.exists() else ""
    try:
        hj = json.loads(hcontent)
    except Exception as exc:  # noqa: BLE001
        hj = {}
        chk.check(False, f"e2e hotplug: settings_hid.json invalid: {exc}")
    chk.check(hj.get("format_version") == 1, "e2e hotplug: hid settings version")
    chk.check(hj.get("device_path") == "virtual://hp-b",
              f"e2e hotplug: saved device_path={hj.get('device_path')}")
    chk.check(hj.get("prefer_keyboard") is False, "e2e hotplug: saved prefer_keyboard != false")
    # Сохранённый выбор читается обратно.
    r = run([app, "--headless", "--frames", "5", "--settings", str(hp_settings)],
            work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e hotplug reload rc={r.returncode}: {r.stderr.strip()}")
    chk.check("HID_DEVICE_SETTINGS" in out and "loaded=1" in out and
              "device_path=virtual://hp-b" in out,
              "e2e hotplug: saved device_path not reloaded")
    chk.check("hid_device_loaded=1" in out and "hid_device_saved=0" in out,
              "e2e hotplug: reload summary wrong")
    # Сохранённый выбор клавиатуры: устройство не перехватывает ввод даже при attach.
    hp_hid.write_text('{"format_version": 1, "device_path": "", "prefer_keyboard": true}\n',
                      encoding="utf-8")
    r = run([app, "--headless", "--scenario", "hotplug", "--frames", "3",
             "--settings", str(hp_settings)], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e hotplug kbpref rc={r.returncode}: {r.stderr.strip()}")
    chk.check("HID_DEVICE_SETTINGS" in out and "loaded=1" in out and
              "pref_keyboard=1" in out,
              "e2e hotplug: saved keyboard preference not loaded")
    chk.check("hid_hotplug_manual_kb=1" in out and "hid_hotplug_keyboard=1" in out,
              "e2e hotplug: saved keyboard preference not applied")
    chk.check("HID mode=keyboard" in out, "e2e hotplug: keyboard preference mode != keyboard")

    # 5d) T-145: hot-plug с per-device калибровкой по ключу T-144, блокировкой
    #     неоткалиброванного пульта, безопасным RC при отключении, сменой порта
    #     и исключением для клавиатуры (сценарий hotplugcal).
    hpc_dir = work / "hotplugcal"
    hpc_dir.mkdir(parents=True, exist_ok=True)
    hpc_settings = hpc_dir / "settings_ui.json"
    hpc_hid = hpc_dir / "settings_hid.json"
    hpc_cal = hpc_dir / "settings_calibration.json"

    def _hpc_entry(serial, label, path):
        axes = {}
        for name, ch in (("roll", 0), ("pitch", 1), ("yaw", 3), ("throttle", 2)):
            axes[name] = {"src_axis": ch, "invert": False, "min": -1.0, "center": 0.0,
                          "max": 1.0, "deadzone": 0.01, "trim": 0.0}
        return {"kind": "serial", "shared": False, "label": label, "serial": serial,
                "vendor_id": 0x1209, "product_id": 0x4F54, "usage_page": 1, "usage": 5,
                "descriptor_hash": "0x0000000000000000", "path": path, "axes": axes}

    def _hpc_write_cal(keys):
        devices = {f"serial:{s}": _hpc_entry(s, l, p) for (s, l, p) in keys}
        hpc_cal.write_text(json.dumps({
            "$schema": "urn:fuckpv:schema:settings_calibration:v2",
            "format_version": 2, "devices": devices}), encoding="utf-8")

    for p in (hpc_settings, hpc_hid, hpc_cal):
        if p.exists():
            p.unlink()
    # A откалиброван, B — новый неоткалиброванный пульт.
    _hpc_write_cal([("HP-A", "Pocket A", "usb://hp-a")])
    r = run([app, "--headless", "--scenario", "hotplugcal", "--settings", str(hpc_settings),
             "--calibration", str(hpc_cal)], work, timeout=180)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e hotplugcal rc={r.returncode}: {r.stderr.strip()}")
    chk.check("SCENARIO name=hotplugcal frames=220" in out,
              "e2e hotplugcal: scenario/frames")
    chk.check("CAL_STATE required=1 valid=0 blocked=1" in out and
              "key=serial:HP-B" in out,
              "e2e hotplugcal: uncalibrated B not blocked")
    chk.check("FLIGHT_BLOCKED reason=calibration_required key=serial:HP-B" in out,
              "e2e hotplugcal: flight start not blocked for B")
    chk.check("CALIBRATION_SWITCHED key=serial:HP-A kind=serial complete=1 found=1 blocked=0 "
              "path=usb://hp-a" in out,
              "e2e hotplugcal: calibration A not picked on attach")
    chk.check("FLIGHT_START" in out and _num(out, "flight_starts") == 1,
              "e2e hotplugcal: flight not started after A calibration picked")
    chk.check("CALIBRATION_SWITCHED key=serial:HP-A kind=serial complete=1 found=1 blocked=0 "
              "path=usb://hp-a2" in out,
              "e2e hotplugcal: USB port change lost A calibration")
    chk.check("CALIBRATION_SWITCHED key=serial:HP-B kind=serial complete=1 found=0 blocked=1 "
              "path=usb://hp-b" in out,
              "e2e hotplugcal: uncalibrated B switch not blocked")
    chk.check("CAL_STATE required=0 valid=1 blocked=0" in out and
              "key=test:default" in out,
              "e2e hotplugcal: keyboard fallback blocked by T-144")
    chk.check("CALIBRATION_SWITCHED key=test:default kind=test complete=1 found=0 blocked=0 "
              "path=-" in out,
              "e2e hotplugcal: keyboard fallback calibration state wrong")
    chk.check("HID_HOTPLUG evt=detached+switched+keyboard_fallback devices=0" in out,
              "e2e hotplugcal: keyboard fallback event missing")
    chk.check("CAL_STATE required=1 valid=1 blocked=0" in out and
              "key=serial:HP-A" in out,
              "e2e hotplugcal: A reconnect not restored")
    chk.check("cal_required=1" in out and "cal_valid=0" in out and "cal_blocked=1" in out and
              "cal_found=0" in out and "cal_key=serial:HP-B" in out and
              "cal_kind=serial" in out,
              "e2e hotplugcal: final blocked summary wrong")
    chk.check((_num(out, "cal_blocked_ticks") or 0) > 0 and
              (_num(out, "cal_flight_blocked") or 0) >= 1,
              "e2e hotplugcal: blocked counters not set")
    chk.check((_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "scene_frames") or 0) > 0 and
              (_num(out, "menu_skip_ticks") or 0) > 0,
              "e2e hotplugcal: T-148 flight/menu tick split wrong")
    chk.check(extract_field(out, "rc_roll_us") == "1500" and
              extract_field(out, "rc_pitch_us") == "1500" and
              extract_field(out, "rc_yaw_us") == "1500" and
              extract_field(out, "rc_thr_us") == "1000",
              "e2e hotplugcal: safe neutral RC not applied while blocked")
    chk.check("hid_hotplug_devices=1" in out and "hid_device_path=usb://hp-b" in out,
              "e2e hotplugcal: final hotplug device state wrong")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e hotplugcal: nan/dropped")
    # После сохранения калибровки B (запись serial:HP-B в файле) новый пульт
    # освобождается без перезапуска; в кадре 100 (B) блокировки нет.
    _hpc_write_cal([("HP-A", "Pocket A", "usb://hp-a"),
                    ("HP-B", "Pocket B", "usb://hp-b")])
    r = run([app, "--headless", "--scenario", "hotplugcal", "--settings", str(hpc_settings),
             "--calibration", str(hpc_cal)], work, timeout=180)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e hotplugcal cal rc={r.returncode}: {r.stderr.strip()}")
    chk.check("FLIGHT_BLOCKED" not in out,
              "e2e hotplugcal cal: calibrated devices still blocked")
    chk.check("CALIBRATION_SWITCHED key=serial:HP-B kind=serial complete=1 found=1 blocked=0 "
              "path=usb://hp-b" in out,
              "e2e hotplugcal cal: B calibration not picked after save")
    chk.check("FLIGHT_START" in out and (_num(out, "flight_starts") or 0) >= 1,
              "e2e hotplugcal cal: flight not allowed for calibrated B")
    chk.check("cal_required=1" in out and "cal_valid=1" in out and "cal_blocked=0" in out and
              "cal_found=1" in out and "cal_key=serial:HP-B" in out,
              "e2e hotplugcal cal: final calibrated summary wrong")
    chk.check("cal_blocked_ticks=0" in out, "e2e hotplugcal cal: blocked ticks > 0")
    chk.check(extract_field(out, "frame_scene") == "1" and
              (_num(out, "flight_ticks") or 0) > 0 and
              (_num(out, "scene_frames") or 0) > 0,
              "e2e hotplugcal cal: flight tick/render not active after calibration")
    chk.check("nan=0" in out and "ui_dropped=0" in out, "e2e hotplugcal cal: nan/dropped")

    # 6) quit: Esc -> модалка CONFIRM_QUIT_APP -> подтверждение -> UI_REQ_QUIT_APP.
    r = run([app, "--headless", "--scenario", "quit", "--no-save"], work, timeout=60)
    out = r.stdout
    chk.check(r.returncode == 0, f"e2e quit rc={r.returncode}: {r.stderr.strip()}")
    chk.check("MODAL_OPEN modal=4" in out, "e2e quit: quit modal not opened")
    chk.check("REQUEST bits=0x00000020" in out, "e2e quit: QUIT_APP req missing")
    chk.check("ui_quits=1" in out, "e2e quit: ui_quits != 1")

    # 7) T-102 (PP5, Q9): горячее подключение/отключение Betaflight Configurator
    #    на вкладке «Дрон/VTX» (cleanroom — недоступно; betaflight — реальный TCP/MSP).
    run_bf_bridge_e2e(chk, app, args, work)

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
    ap.add_argument("--fc-backend", choices=("cleanroom", "betaflight", "stub"),
                    default="cleanroom")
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
