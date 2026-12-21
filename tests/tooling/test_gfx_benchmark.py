#!/usr/bin/env python3
"""test_gfx_benchmark.py — unit/CLI-тесты бенчмарка настроек графики (T-137).

Проверяет: матрицу/план и покрытие всех пунктов и значений, парсинг реального
вывода mt_app (PROFILE/OK/WINDOW, старый формат без p99/min), timestamp с
миллисекундами в каждой записи, метаинформацию только в заголовке, обработку
ошибок/таймаутов/пропусков, форматы JSONL/CSV, отсутствие сетевых/ИИ-импортов
(AST), упаковку комплекта. Только stdlib; сетевых вызовов нет.
"""
from __future__ import annotations

import argparse
import ast
import calendar
import csv
import datetime
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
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


def run_cmd(cmd: list[str], cwd: Path | None = None, timeout: int = 120) -> subprocess.CompletedProcess:
    try:
        return subprocess.run(
            cmd,
            cwd=str(cwd) if cwd else None,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as exc:
        return subprocess.CompletedProcess(cmd, 124, exc.stdout or "", exc.stderr or "timeout")


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, str(path))
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load module {path}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def iso_ms_regex() -> str:
    return r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z$"


def iso_to_ms(iso: str) -> int:
    dt = datetime.datetime.strptime(iso, "%Y-%m-%dT%H:%M:%S.%fZ")
    dt = dt.replace(tzinfo=datetime.timezone.utc)
    return calendar.timegm(dt.utctimetuple()) * 1000 + dt.microsecond // 1000


SAMPLE_PROFILE = (
    "mt_app: PROFILE frames=140 mean_ms=10.560 median_ms=9.100 p95_ms=14.720 "
    "p99_ms=18.500 min_ms=7.100 max_ms=33.000 stalls_50ms=0 stalls_100ms=0 "
    "stalls_250ms=0 window_mode=borderless internal_scale_pct=25 "
    "visibility=contrast_presharp visibility_strength=1.500"
)

SAMPLE_OK = (
    "mt_app: OK mode=window window_mode=borderless internal_scale_pct=25 "
    "visibility=contrast_presharp visibility_strength=1.500 "
    "visibility_contrast_strength=1.500 visibility_presharp_strength=1.000 "
    "level=C:/data/levels/bando/bando.mtlvl preset=C:/data/presets/drone_3_cinewhoop.json "
    "width=1920 height=1080 frames=140 ticks=1120 sim_time_s=9.333 "
    "cp_hash=0x1111111111111111 fc_hash=0x2222222222222222 snr_db=40.00 snr_fixed=1 "
    "snr_set_db=40.00 snr_manual=0 osd_font_rev=0 osd_font_loads=1 osd=1 osd_cells=47 "
    "osd_hash=0x3333333333333333 osd_seq=140 osd_frames=140 spawn_y=0.0850 pos_x=1.0 "
    "pos_y=0.0850 pos_z=2.0 vel_y=0.0000 flight_starts=1 respawns=0 crashes=0 nan=0 "
    "vsync=0 draw_calls=66 triangles=12345 vram_kb=2048 fps=94.70 frame_ms=10.560 "
    "scenario=stage4-bando ui_screen=main ui_dropped=0 ui_overflows=0 "
    "gfx_quality=1 gfx_vsync=0 gfx_hud=1 gfx_osd=1 gfx_osd_mode=1 gfx_scanlines=0 "
    "gfx_crt=0 gfx_fps=0 gfx_window_mode=borderless gfx_res=1920x1080 "
    "gfx_preset=custom gfx_base=performance gfx_custom=1 gfx_scale=25 gfx_post=1 "
    "gfx_passes=5 gfx_effects=0 gfx_visibility=contrast_presharp "
    "gfx_vis_contrast=1.500 gfx_vis_presharp=1.000 gfx_hud_scale=100 gfx_osd_alpha=80 "
    "gfx_camera=0 gfx_camera_hfov=131.00 gfx_gpu_tier=geforce_9600_gt gfx_first_run=0 "
    "gfx_loaded=1 gfx_migrated=0 gfx_corrupt=0 gfx_saves=0"
)

FAKE_MT_APP = r'''#!/usr/bin/env python3
import json
import sys
from pathlib import Path

MARKER = Path(r"__MARKER__")

def main():
    with open(MARKER, "a", encoding="utf-8") as fh:
        fh.write("called " + " ".join(sys.argv[1:]) + "\n")
    args = sys.argv[1:]
    kv = {}
    i = 0
    while i < len(args):
        a = args[i]
        if a.startswith("--") and i + 1 < len(args) and not args[i + 1].startswith("--"):
            kv[a[2:]] = args[i + 1]
            i += 2
        else:
            kv[a.lstrip("-").replace("-", "_")] = "1"
            i += 1
    settings_path = Path(kv.get("settings", "settings_ui.json"))
    gfx_path = settings_path.with_name("settings_graphics.json")
    doc = json.loads(gfx_path.read_text(encoding="utf-8"))
    s = doc["settings"]
    scale = int(s["internal_scale_pct"])
    if scale == 50:
        sys.stderr.write("error: MT-E-GL-UNAVAILABLE: simulated failure\n")
        return 2
    wm = s["window_mode"]
    w = int(kv.get("width", 1280))
    h = int(kv.get("height", 720))
    frames = int(kv.get("frames", 140))
    scenario = kv.get("scenario", "none")
    vis = s["visibility_mode"]
    vc = float(s["visibility_contrast_strength"])
    vp = float(s["visibility_presharp_strength"])
    mean_ms = 1000.0 / (20.0 + scale * 0.5)
    median_ms = mean_ms * 0.9
    p95_ms = mean_ms * 1.4
    p99_ms = mean_ms * 1.8
    min_ms = mean_ms * 0.75
    max_ms = mean_ms * 2.5
    fps = 1000.0 / mean_ms
    passes = (1 if s["post_optics"] else 0) | (2 if s["post_vtx"] else 0) | (4 if s["post_grade"] else 0)
    effects = (
        (1 if s["fx_agc"] else 0)
        | (2 if s["fx_crt"] else 0)
        | (4 if s["fx_vignette"] else 0)
        | (8 if s["fx_dither"] else 0)
        | (16 if s["fx_saturation"] else 0)
        | (32 if s["fx_ca"] else 0)
    )
    qmap = {"low": 0, "medium": 1, "high": 2}
    print(f"mt_app: SCENARIO name={scenario} frames={frames}")
    print(f"mt_app: WINDOW mode={wm} requested={w}x{h} drawable={w}x{h}")
    print(
        f"mt_app: PROFILE frames={frames} mean_ms={mean_ms:.3f} median_ms={median_ms:.3f} "
        f"p95_ms={p95_ms:.3f} p99_ms={p99_ms:.3f} min_ms={min_ms:.3f} max_ms={max_ms:.3f} "
        f"stalls_50ms=0 stalls_100ms=0 stalls_250ms=0 window_mode={wm} "
        f"internal_scale_pct={scale} visibility={vis} visibility_strength={vc:.3f}"
    )
    print(
        f"mt_app: OK mode=window window_mode={wm} internal_scale_pct={scale} visibility={vis} "
        f"visibility_strength={vc:.3f} visibility_contrast_strength={vc:.3f} "
        f"visibility_presharp_strength={vp:.3f} level=x preset=y width={w} height={h} "
        f"frames={frames} ticks=100 nan=0 respawns=0 crashes=0 flight_starts=1 fc_armed=1 "
        f"scenario={scenario} ui_screen=main vsync=0 draw_calls=66 triangles=12345 "
        f"vram_kb=2048 fps={fps:.2f} frame_ms={mean_ms:.3f} "
        f"gfx_quality={qmap[s['quality']]} gfx_vsync=0 gfx_hud={1 if s['hud'] else 0} "
        f"gfx_osd={1 if s['osd'] else 0} gfx_osd_mode={1 if s['osd_mode'] == 'readable' else 0} "
        f"gfx_window_mode={wm} gfx_res={s['resolution']} gfx_preset=custom "
        f"gfx_base=performance gfx_custom=1 gfx_scale={scale} "
        f"gfx_post={1 if s['post_enabled'] else 0} gfx_passes={passes} "
        f"gfx_effects={effects} gfx_visibility={vis} gfx_vis_contrast={vc:.3f} "
        f"gfx_vis_presharp={vp:.3f} gfx_hud_scale={s['hud_scale_pct']} "
        f"gfx_osd_alpha={s['osd_alpha_pct']} gfx_camera={s['camera_profile']}"
    )
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
'''


def make_mini_data(root: Path) -> Path:
    data = root / "data"
    files = [
        "levels/race_ring/race_ring.mtlvl",
        "levels/bando/bando.mtlvl",
        "presets/drone_5_freestyle.json",
        "presets/drone_3_cinewhoop.json",
        "presets/input_profile_elrs.json",
        "assets/ui/manifest.json",
    ]
    for rel in files:
        p = data / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("{}" if rel.endswith(".json") else "dummy", encoding="utf-8")
    return data


def make_fake_exe(work: Path, tag: str) -> tuple[Path, Path]:
    fake_py = work / f"fake_mt_app_{tag}.py"
    marker = work / f"marker_{tag}.txt"
    fake_py.write_text(FAKE_MT_APP.replace("__MARKER__", str(marker)), encoding="utf-8")
    if sys.platform == "win32":
        exe = work / f"fake_mt_app_{tag}.cmd"
        exe.write_text(
            f'@echo off\r\n"{sys.executable}" "{fake_py}" %*\r\n', encoding="utf-8"
        )
    else:
        exe = work / f"fake_mt_app_{tag}.sh"
        exe.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{fake_py}" "$@"\n', encoding="utf-8")
        exe.chmod(0o755)
    return exe, marker


def fake_ok_run_dict(cmd: list[str], cwd: Path, timeout: float) -> dict:
    stdout = (
        "mt_app: SCENARIO name=stage4-bando frames=7\n"
        "mt_app: WINDOW mode=window requested=1920x1080 drawable=1920x1080\n"
        + SAMPLE_PROFILE.replace("frames=140", "frames=7")
        + "\n"
        + SAMPLE_OK.replace("frames=140", "frames=7")
        + "\n"
    )
    return {
        "stdout": stdout,
        "stderr": "",
        "returncode": 0,
        "timed_out": False,
        "launch_error": None,
        "duration_ms": 12.5,
    }


def test_ast_imports(chk: Checker, tool: Path, core_path: Path, package: Path) -> None:
    forbidden = {
        "socket",
        "ssl",
        "http",
        "urllib",
        "urllib2",
        "ftplib",
        "smtplib",
        "poplib",
        "imaplib",
        "telnetlib",
        "xmlrpc",
        "webbrowser",
        "asyncio",
        "requests",
        "httpx",
        "aiohttp",
        "openai",
        "anthropic",
        "transformers",
        "torch",
        "tensorflow",
        "gigachat",
        "yandexgpt",
    }
    allowed_local = {"__future__", "bench_core"}
    stdlib = set(getattr(sys, "stdlib_module_names", ()))
    for path in (tool, core_path, package):
        src = path.read_text(encoding="utf-8")
        tree = ast.parse(src, filename=str(path))
        imports = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    imports.add(alias.name.split(".")[0])
            elif isinstance(node, ast.ImportFrom):
                if node.level == 0 and node.module:
                    imports.add(node.module.split(".")[0])
        chk.check(bool(imports), f"AST: no imports found in {path.name}")
        for mod in sorted(imports):
            chk.check(
                mod in allowed_local or (mod in stdlib and mod not in forbidden),
                f"AST: forbidden/non-stdlib import {mod!r} in {path.name}",
            )
            chk.check(mod not in forbidden, f"AST: network/AI import {mod!r} in {path.name}")
        shell_true = False
        for node in ast.walk(tree):
            if isinstance(node, ast.Call):
                for kw in node.keywords:
                    if kw.arg == "shell" and isinstance(kw.value, ast.Constant) and kw.value.value:
                        shell_true = True
        chk.check(not shell_true, f"AST: shell=True found in {path.name}")
        for token in ("http://", "https://", "urllib", "socket", "requests", "openai", "anthropic"):
            chk.check(token not in src, f"AST: token {token!r} in {path.name}")


def test_timestamps(chk: Checker, core) -> None:
    iso_re = re.compile(iso_ms_regex())
    for ms in (0, 1, 999, 1760000000123, 1766289600999):
        iso = core.timestamp_from_ms(ms)
        chk.check(bool(iso_re.match(iso)), f"timestamp format {iso}")
        chk.check(iso_to_ms(iso) == ms, f"timestamp roundtrip {ms} -> {iso}")
    ts1, ms1 = core.now_timestamp()
    ts2, ms2 = core.now_timestamp()
    chk.check(bool(iso_re.match(ts1)) and bool(iso_re.match(ts2)), "now_timestamp format")
    chk.check(isinstance(ms1, int) and ms2 >= ms1, "now_timestamp monotonic epoch_ms")
    chk.check(iso_to_ms(ts1) == ms1, "now_timestamp iso/epoch consistent")


def test_plan(chk: Checker, core, tools_dir: Path) -> None:
    default = core.build_plan("default")
    full = core.build_plan("full")
    chk.check(default["config_count"] == 48, f"default config_count={default['config_count']}")
    chk.check(full["config_count"] == 264, f"full config_count={full['config_count']}")
    chk.check(not default["missing_coverage"], f"default missing {default['missing_coverage']}")
    chk.check(not full["missing_coverage"], f"full missing {full['missing_coverage']}")
    chk.check(not default["missing_minor_bundles"], f"default missing bundles "
              f"{default['missing_minor_bundles']}")
    chk.check(not full["missing_minor_bundles"], f"full missing bundles "
              f"{full['missing_minor_bundles']}")
    chk.check(len(core.DIMENSIONS) == 10, f"major dimensions={len(core.DIMENSIONS)}")
    chk.check(len(core.MINOR_SETTING_NAMES) == 13,
              f"minor Setting count={len(core.MINOR_SETTING_NAMES)}")
    chk.check(len(core.MINOR_BUNDLES) == 3, f"minor bundles={len(core.MINOR_BUNDLES)}")
    chk.check(core.MINOR_BUNDLE_ORDER == ("light", "medium", "heavy"),
              f"bundle order={core.MINOR_BUNDLE_ORDER}")
    expected_major = {
        "internal_scale_pct", "quality", "resolution", "window_mode",
        "post_enabled", "post_optics", "post_vtx", "post_grade",
        "visibility_mode", "fx_crt",
    }
    chk.check(set(core.DIMENSION_NAMES) == expected_major,
              f"major names={set(core.DIMENSION_NAMES)}")
    expected_minor = {
        "fx_agc", "fx_vignette", "fx_dither", "fx_saturation", "fx_ca",
        "visibility_contrast_strength", "visibility_presharp_strength",
        "osd", "hud", "osd_mode", "hud_scale_pct", "osd_alpha_pct", "camera_profile",
    }
    chk.check(set(core.MINOR_SETTING_NAMES) == expected_minor,
              f"minor names={set(core.MINOR_SETTING_NAMES)}")
    chk.check(set(core.DIMENSION_NAMES) | set(core.MINOR_SETTING_NAMES) | {"vsync"}
              == set(core.SNAPSHOT_FIELDS), "23 settings partition mismatch")

    for bundle in core.MINOR_BUNDLE_ORDER:
        info = core.MINOR_BUNDLES[bundle]
        chk.check(set(info["values"].keys()) == set(core.MINOR_SETTING_NAMES),
                  f"bundle {bundle} fields mismatch")
        chk.check(bool(info.get("description")) and bool(info.get("expected_fps_impact")),
                  f"bundle {bundle} description/impact missing")
        applied = core.apply_minor_bundle(core.normalize_settings(), bundle)
        chk.check(core.match_minor_bundle(applied) == bundle, f"bundle {bundle} roundtrip")
        for key, val in info["values"].items():
            chk.check(core._value_eq(applied[key], val), f"bundle {bundle} applied {key}")

    chk.check(default["configs"][0]["config_name"] == "base@light", "default base config first")
    chk.check(default["configs"][0]["minor_bundle"] == "light", "default base bundle light")
    chk.check(
        default["configs"][0]["settings"] == core.apply_minor_bundle(core.normalize_settings(), "light"),
        "base snapshot with light bundle",
    )
    medium_base = core.apply_minor_bundle(core.normalize_settings(), "medium")
    chk.check(core.match_minor_bundle(medium_base) == "medium", "medium matches Performance base")

    per_bundle_expected = {"default": 16, "full": 88}
    for plan_name, plan in (("default", default), ("full", full)):
        for cfg in plan["configs"]:
            chk.check(cfg["settings"]["vsync"] is False, f"{plan_name}: vsync must be false")
            chk.check(cfg["settings"]["resolution"] in core.RESOLUTIONS,
                      f"{plan_name}: bad resolution {cfg['settings']['resolution']}")
            bundle = cfg.get("minor_bundle")
            chk.check(bundle in core.MINOR_BUNDLES, f"{plan_name}: bad minor_bundle {bundle}")
            if bundle in core.MINOR_BUNDLES:
                for key, val in core.MINOR_BUNDLES[bundle]["values"].items():
                    chk.check(
                        core._value_eq(cfg["settings"][key], val),
                        f"{plan_name}: {cfg['config_name']} minor field {key} != {bundle}",
                    )
        keys = [json.dumps(c["settings"], sort_keys=True) for c in plan["configs"]]
        chk.check(len(keys) == len(set(keys)), f"{plan_name}: duplicate config snapshots")
        ids = [c["config_id"] for c in plan["configs"]]
        names = [c["config_name"] for c in plan["configs"]]
        chk.check(len(ids) == len(set(ids)), f"{plan_name}: duplicate config ids")
        chk.check(len(names) == len(set(names)), f"{plan_name}: duplicate config names")
        chk.check(sum(plan["minor_bundle_counts"].values()) == plan["config_count"],
                  f"{plan_name}: bundle counts sum")
        for bundle in core.MINOR_BUNDLE_ORDER:
            chk.check(plan["minor_bundle_counts"].get(bundle) == per_bundle_expected[plan_name],
                      f"{plan_name}: {bundle} count={plan['minor_bundle_counts'].get(bundle)}")
            cfgs = [c for c in plan["configs"] if c["minor_bundle"] == bundle]
            bundle_base = core.apply_minor_bundle(plan["base_settings"], bundle)
            # Покрытие всех 10 важных настроек и их значений внутри каждого minor-набора.
            for dim in core.DIMENSIONS:
                name = dim["name"]
                vals = dim["values"]
                chk.check(
                    len(vals) in (2, 3),
                    f"{plan_name}: dimension {name} has {len(vals)} values (want 2 or 3)",
                )
                if all(isinstance(v, bool) for v in vals):
                    chk.check(set(vals) == {True, False}, f"bool dimension {name} values {vals}")
                for val in vals:
                    count = sum(1 for c in cfgs if core._value_eq(c["settings"][name], val))
                    chk.check(count > 0, f"{plan_name}/{bundle}: {name}={val} not covered")
            # Факторные комбинации (для full — 81 на каждый набор).
            if plan["factorial"]:
                expected_combos = 1
                for d in plan["factorial"]:
                    expected_combos *= len(plan["dimensions"][d])
                combos = {
                    tuple(core._fmt_value(c["settings"][d]) for d in plan["factorial"])
                    for c in cfgs
                }
                chk.check(
                    len(combos) == expected_combos,
                    f"{plan_name}/{bundle}: factorial combos {len(combos)} != {expected_combos}",
                )
            # OAT-вариации: конфигурация отличается от base+bundle только одним пунктом.
            for dim in core.DIMENSION_NAMES:
                if dim in plan["factorial"]:
                    continue
                for val in plan["dimensions"][dim]:
                    if core._value_eq(val, bundle_base[dim]):
                        continue
                    found = False
                    for cfg in cfgs:
                        s = cfg["settings"]
                        diff = [
                            k for k in core.SNAPSHOT_FIELDS
                            if not core._value_eq(s[k], bundle_base[k])
                        ]
                        if diff == [dim] and core._value_eq(s[dim], val):
                            found = True
                            break
                    chk.check(
                        found,
                        f"{plan_name}/{bundle}: no isolated sweep config for {dim}={val}",
                    )
        for dim_value in plan["dimensions"]["visibility_mode"]:
            chk.check(
                dim_value in core.VISIBILITY_VALUES,
                f"{plan_name}: bad visibility value {dim_value}",
            )

    # Пользовательский план: только major-размерности и выбор minor-наборов.
    custom_spec = {
        "plan_id": "unit-custom",
        "description": "unit",
        "base": {"resolution": "1920x1080"},
        "dimensions": {"internal_scale_pct": [25, 50, 100]},
        "bundles": ["light", "heavy"],
        "factorial": ["internal_scale_pct"],
        "sweep_rest": False,
    }
    custom = core._plan_from_spec(custom_spec)
    chk.check(custom["config_count"] == 6, f"custom config_count={custom['config_count']}")
    chk.check(custom["minor_bundle_counts"] == {"light": 3, "heavy": 3},
              f"custom bundle counts={custom['minor_bundle_counts']}")
    for bundle in ("light", "heavy"):
        vals = sorted(
            c["settings"]["internal_scale_pct"]
            for c in custom["configs"]
            if c["minor_bundle"] == bundle
        )
        chk.check(vals == [25, 50, 100], f"custom {bundle} values={vals}")

    example_path = tools_dir / "plan.example.json"
    example = core.build_plan(plan_file=example_path)
    chk.check(example["config_count"] >= 9, f"example plan configs={example['config_count']}")
    chk.check(not example["missing_coverage"], f"example missing {example['missing_coverage']}")
    chk.check(all(example["minor_bundle_counts"].get(b, 0) > 0
                  for b in core.MINOR_BUNDLE_ORDER), "example must include all 3 bundles")

    explicit = core._plan_from_spec(
        {
            "plan_id": "explicit",
            "configs": [
                {"config_id": "X1", "config_name": "one", "minor_bundle": "heavy",
                 "settings": {"internal_scale_pct": 50}},
                {"config_id": "X2", "settings": {"window_mode": "borderless"}},
                {"config_id": "X3", "settings": {"fx_vignette": True}},
                {"config_id": "X4", "minor_bundle": "light"},
            ],
        }
    )
    chk.check(explicit["config_count"] == 4, "explicit plan config count")
    chk.check(explicit["configs"][0]["config_id"] == "X1", "explicit config id")
    chk.check(explicit["configs"][0]["minor_bundle"] == "heavy", "explicit heavy bundle")
    chk.check(
        explicit["configs"][0]["settings"]["internal_scale_pct"] == 50
        and explicit["configs"][0]["settings"]["fx_ca"] is True,
        "explicit bundle + settings override",
    )
    chk.check(explicit["configs"][1]["settings"]["window_mode"] == "borderless", "explicit window")
    chk.check(explicit["configs"][1]["minor_bundle"] == "medium",
              "explicit default minor bundle medium")
    chk.check(explicit["configs"][2]["minor_bundle"] == "custom", "explicit custom minor bundle")
    chk.check(explicit["configs"][3]["minor_bundle"] == "light", "explicit light bundle")

    limited = core.slice_plan(default, 5)
    chk.check(limited["config_count"] == 5, "limit config count")
    chk.check(limited["minor_bundle_counts"].get("light") == 5, "limited light count")
    chk.check(limited["minor_bundle_counts"].get("medium") == 0, "limited medium count 0")
    chk.check("medium" in limited["missing_minor_bundles"]
              and "heavy" in limited["missing_minor_bundles"], "limited missing bundles")
    chk.check(bool(limited["missing_coverage"]), "limited plan should miss coverage")

    raised_msg = ""
    try:
        core._plan_from_spec({"plan_id": "bad", "dimensions": {"fx_agc": [True]}})
    except ValueError as exc:
        raised_msg = str(exc)
    chk.check("minor" in raised_msg.lower(), f"minor dimension must raise: {raised_msg}")
    raised_msg = ""
    try:
        core._plan_from_spec({"plan_id": "bad2", "factorial": ["fx_vignette"]})
    except ValueError as exc:
        raised_msg = str(exc)
    chk.check("minor" in raised_msg.lower(), f"minor factorial must raise: {raised_msg}")
    raised_msg = ""
    try:
        core._plan_from_spec({"plan_id": "bad3", "bundles": ["ultra"]})
    except ValueError as exc:
        raised_msg = str(exc)
    chk.check("bundle" in raised_msg.lower(), f"unknown bundle must raise: {raised_msg}")
    raised_msg = ""
    try:
        core._plan_from_spec({"plan_id": "huge", "factorial": "all", "sweep_rest": True})
    except ValueError as exc:
        raised_msg = str(exc)
    chk.check("too large" in raised_msg.lower() and str(core.MAX_PLAN_CONFIGS) in raised_msg,
              f"huge factorial plan must raise with limit: {raised_msg}")
    raised_msg = ""
    try:
        core._plan_from_spec(
            {"plan_id": "too-many-explicit",
             "configs": [{"settings": {"internal_scale_pct": 25}}] * (core.MAX_PLAN_CONFIGS + 1)}
        )
    except ValueError as exc:
        raised_msg = str(exc)
    chk.check("too large" in raised_msg.lower(), f"explicit over-limit must raise: {raised_msg}")
    raised = False
    try:
        core._plan_from_spec({"plan_id": "bad", "dimensions": {"bogus": [1]}})
    except ValueError:
        raised = True
    chk.check(raised, "unknown dimension must raise")
    raised = False
    try:
        core.build_plan("nope")
    except ValueError:
        raised = True
    chk.check(raised, "unknown plan must raise")

    # settings_graphics.json и командная строка.
    base_cfg = default["configs"][0]
    doc = core.settings_graphics_document(base_cfg["settings"])
    chk.check(doc["format_version"] == 1, "settings format_version")
    chk.check(doc["preset"] == "custom" and doc["base_preset"] == "performance", "settings preset")
    chk.check(doc["settings"]["vsync"] is False, "settings vsync false")
    chk.check(doc["settings"]["resolution_idx"] == 2, "settings resolution_idx")
    chk.check(core.post_passes_mask(base_cfg["settings"]) == 5, "base passes mask 5")
    chk.check(core.post_effects_mask(base_cfg["settings"]) == 0, "base effects mask 0")
    border = next(
        c
        for c in default["configs"]
        if c["settings"]["window_mode"] == "borderless"
        and c["settings"]["resolution"] == "1920x1080"
        and c["minor_bundle"] == "medium"
    )
    doc2 = core.settings_graphics_document(border["settings"])
    chk.check(doc2["settings"]["window_mode"] == "borderless", "settings window_mode")
    work = Path("C:/bench/work")
    cmd = core.build_run_command(
        Path("C:/bench/mt_app.exe"), Path("C:/bench/data"), work, border, "stage4-bando", 140,
        ["--headless"],
    )
    joined = " ".join(cmd)
    for token in (
        "--scenario stage4-bando",
        "--frames 140",
        "--vsync 0",
        "--window-mode borderless",
        "--internal-scale 25",
        "--visibility contrast_presharp",
        "--visibility-contrast-strength 1.500",
        "--visibility-presharp-strength 1.000",
        "--profile",
        "--headless",
    ):
        chk.check(token in joined, f"command missing {token}")
    chk.check("--no-save" not in cmd, "command must not use --no-save")
    chk.check("--width 1920 --height 1080" in joined, "command resolution mismatch")


def test_parser(chk: Checker, core) -> None:
    out = (
        "mt_app: SCENARIO name=stage4-bando frames=140\n"
        "mt_app: WINDOW mode=borderless requested=1920x1080 drawable=1920x1080\n"
        "GL_VENDOR=NVIDIA Corporation\n"
        "GL_RENDERER=GeForce 9600 GT/PCIe/SSE2\n"
        "mt_app: GFX_GPU vendor=NVIDIA Corporation renderer=GeForce 9600 GT/PCIe/SSE2 "
        "tier=geforce_9600_gt\n"
        + SAMPLE_PROFILE
        + "\n"
        + "mt_app: PROFILE_STALL frame=20 ms=101.00\n"
        + SAMPLE_OK
        + "\n"
    )
    parsed = core.parse_mt_app_output(out, "", 0, False)
    chk.check(parsed["status"] == "ok", f"parse status={parsed['status']}")
    m = parsed["metrics"]
    chk.check(m["frames"] == 140 and m["profile_frames"] == 140, "parsed frames")
    chk.check(m["mean_ms"] == 10.56, f"mean_ms={m['mean_ms']}")
    chk.check(m["median_ms"] == 9.1, f"median_ms={m['median_ms']}")
    chk.check(m["p95_ms"] == 14.72, f"p95_ms={m['p95_ms']}")
    chk.check(m["p99_ms"] == 18.5, f"p99_ms={m['p99_ms']}")
    chk.check(m["min_ms"] == 7.1, f"min_ms={m['min_ms']}")
    chk.check(m["max_ms"] == 33.0, f"max_ms={m['max_ms']}")
    chk.check(abs(m["fps_mean"] - 94.697) < 0.01, f"fps_mean={m['fps_mean']}")
    chk.check(abs(m["fps_median"] - 109.89) < 0.01, f"fps_median={m['fps_median']}")
    chk.check(abs(m["fps_p95"] - 67.935) < 0.02, f"fps_p95={m['fps_p95']}")
    chk.check(abs(m["fps_p99"] - 54.054) < 0.02, f"fps_p99={m['fps_p99']}")
    chk.check(abs(m["fps_min"] - 30.303) < 0.01, f"fps_min={m['fps_min']}")
    chk.check(abs(m["fps_max"] - 140.845) < 0.02, f"fps_max={m['fps_max']}")
    chk.check(m["ok_fps"] == 94.7 and m["ok_frame_ms"] == 10.56, "ok fps/frame_ms")
    chk.check(m["draw_calls"] == 66 and m["triangles"] == 12345 and m["vram_kb"] == 2048,
              "draw_calls/triangles/vram")
    chk.check(m["width"] == 1920 and m["height"] == 1080, "ok width/height")
    chk.check(m["window_requested"] == "1920x1080" and m["window_drawable"] == "1920x1080",
              "window drawable")
    chk.check(m["stalls_50ms"] == 0 and m["stalls_250ms"] == 0, "stalls parsed")
    chk.check(m["nan"] == 0 and m["crashes"] == 0 and m["respawns"] == 0, "stability fields")
    chk.check(m["stable"] is True, "stable flag")
    rep = parsed["reported"]
    chk.check(rep["gfx_scale"] == 25 and rep["gfx_visibility"] == "contrast_presharp",
              "reported gfx fields")
    chk.check(rep["gfx_passes"] == 5 and rep["gfx_effects"] == 0, "reported masks")
    chk.check(rep["window_mode"] == "borderless" and rep["vsync"] == 0, "reported window/vsync")
    chk.check(rep["gfx_res"] == "1920x1080", "reported res")

    # Старый формат PROFILE без p99_ms/min_ms.
    old = (
        "mt_app: PROFILE frames=10 mean_ms=16.000 median_ms=15.000 p95_ms=20.000 "
        "max_ms=25.000 stalls_50ms=0 stalls_100ms=0 stalls_250ms=0 window_mode=window "
        "internal_scale_pct=25 visibility=off visibility_strength=0.000\n"
        "mt_app: OK mode=window window_mode=window internal_scale_pct=25 width=640 height=360 "
        "frames=10 nan=0 crashes=0 respawns=0 vsync=0 draw_calls=2 triangles=3 vram_kb=4 "
        "fps=60.00 frame_ms=16.666 scenario=stage4-bando ui_screen=main\n"
    )
    parsed_old = core.parse_mt_app_output(old, "", 0, False)
    chk.check(parsed_old["status"] == "ok", "old profile status")
    mo = parsed_old["metrics"]
    chk.check(mo["p99_ms"] is None and mo["min_ms"] is None, "old profile p99/min None")
    chk.check(mo["fps_p99"] is None and mo["fps_max"] is None, "old profile fps p99/max None")
    chk.check(abs(mo["fps_min"] - 40.0) < 0.01, f"old fps_min={mo['fps_min']}")

    # Ошибка/таймаут/без профиля.
    err = core.parse_mt_app_output(
        "", "error: MT-E-GL-UNAVAILABLE: SDL init failed: no display\n", 2, False
    )
    chk.check(err["status"] == "nonzero_exit", f"error status={err['status']}")
    chk.check(err["error_tag"] == "MT-E-GL-UNAVAILABLE", f"error_tag={err['error_tag']}")
    chk.check("SDL init failed" in (err["error"] or ""), "error text")
    chk.check(err["metrics"]["stable"] is False, "error not stable")
    to = core.parse_mt_app_output("", "", None, True)
    chk.check(to["status"] == "timeout" and to["error"], "timeout status")
    nop = core.parse_mt_app_output("mt_app: OK mode=headless frames=5 nan=0\n", "", 0, False)
    chk.check(nop["status"] == "no_profile", f"no_profile status={nop['status']}")
    # Хедлес без FPS/DC: значения None, стабильность ok.
    chk.check(nop["metrics"]["fps_mean"] is None and nop["metrics"]["draw_calls"] is None,
              "headless metrics None")
    chk.check(nop["metrics"]["stable"] is False, "headless no_profile not stable")


def test_metadata(chk: Checker, core, work: Path) -> None:
    exe = work / "fake_exe.bin"
    exe.write_bytes(b"fake-exe-content")
    probe_sample = {
        "available": True,
        "method": "powershell-cim",
        "gpus": [
            {
                "Name": "GeForce 9600 GT",
                "DriverVersion": "9.18.13.4201",
                "AdapterRAM": 536870912,
                "VideoProcessor": "GeForce 9600 GT",
                "CurrentHorizontalResolution": 1920,
                "CurrentVerticalResolution": 1080,
                "CurrentRefreshRate": 60,
            }
        ],
        "cpus": [
            {
                "Name": "AMD Ryzen 5 3600 6-Core Processor",
                "NumberOfCores": 6,
                "NumberOfLogicalProcessors": 12,
                "MaxClockSpeed": 3600,
            }
        ],
        "os": {
            "Caption": "Microsoft Windows 10 Pro",
            "Version": "10.0.19045",
            "BuildNumber": "19045",
            "OSArchitecture": "64-bit",
        },
        "computer": {"TotalPhysicalMemory": 17179869184, "Model": "PC", "Manufacturer": "X"},
        "monitors": [{"Name": "Generic PnP Monitor", "ScreenWidth": 1920, "ScreenHeight": 1080}],
        "errors": [],
    }
    git_sample = {"available": True, "commit": "a" * 40, "short": "aaaaaaaaaaaa",
                  "branch": "main", "dirty": False}
    orig_probe = core.probe_windows_system
    orig_git = core.git_info
    try:
        core.probe_windows_system = lambda timeout=15.0, run_cmd=None: probe_sample
        core.git_info = lambda repo_root, timeout=8.0, run_cmd=None: git_sample
        header = core.collect_metadata(
            exe, work, probe=True, build_version="v-test", commit=None
        )
    finally:
        core.probe_windows_system = orig_probe
        core.git_info = orig_git
    chk.check(bool(re.match(iso_ms_regex(), header["timestamp_iso"])), "header timestamp iso")
    chk.check(isinstance(header["epoch_ms"], int), "header epoch_ms")
    chk.check(header["record"] == "header", "header record")
    chk.check(header["gpus"][0]["name"] == "GeForce 9600 GT", "gpu name")
    chk.check(header["gpus"][0]["driver_version"] == "9.18.13.4201", "driver version")
    chk.check(header["os"]["name"] == "Microsoft Windows 10 Pro", "os name")
    chk.check(header["os"]["build"] == "19045", "os build")
    chk.check(header["cpu"]["model"].startswith("AMD Ryzen 5 3600"), "cpu model")
    chk.check(header["cpu"]["cores"] == 6 and header["cpu"]["logical_processors"] == 12,
              "cpu cores")
    chk.check(header["ram_bytes"] == 17179869184, "ram bytes")
    chk.check(header["display"]["width"] == 1920 and header["display"]["height"] == 1080,
              "display mode")
    chk.check(header["display"]["refresh_hz"] == 60, "display refresh")
    chk.check(header["display"]["monitors"][0]["name"] == "Generic PnP Monitor", "monitor")
    chk.check(header["build"]["version"] == "v-test", "build version")
    chk.check(header["build"]["git_commit"] == "a" * 40, "git commit")
    chk.check(header["build"]["exe_sha256"] == hashlib.sha256(b"fake-exe-content").hexdigest(),
              "exe sha256")
    chk.check(header["probe"]["available"] is True, "probe available")
    chk.check(header["tool"]["name"] == core.TOOL_NAME, "tool name in header")

    # Недоступность опроса: unknown, но заголовок собирается.
    orig_probe = core.probe_windows_system
    orig_git = core.git_info
    try:
        core.probe_windows_system = lambda timeout=15.0, run_cmd=None: core._empty_probe("no wmi")
        core.git_info = lambda repo_root, timeout=8.0, run_cmd=None: {
            "available": False, "commit": "unknown", "short": "unknown",
            "branch": "unknown", "dirty": None,
        }
        header2 = core.collect_metadata(exe, work, probe=True)
    finally:
        core.probe_windows_system = orig_probe
        core.git_info = orig_git
    chk.check(header2["gpus"][0]["name"] == "unknown", "unknown gpu on probe failure")
    chk.check(header2["gpus"][0]["driver_version"] == "unknown", "unknown driver on failure")
    chk.check(header2["probe"]["available"] is False, "probe unavailable flag")
    chk.check(header2["build"]["git_commit"] == "unknown", "unknown commit on failure")

    # Сам probe_windows_system: разбор JSON, ошибка запуска, bad JSON.
    sample_json = json.dumps(
        {
            "gpus": [{"Name": "GT", "DriverVersion": "1.2", "CurrentHorizontalResolution": 1280,
                      "CurrentVerticalResolution": 720, "CurrentRefreshRate": 75}],
            "cpus": [{"Name": "CPU", "NumberOfCores": 2, "NumberOfLogicalProcessors": 4}],
            "os": {"Caption": "Win", "BuildNumber": "1"},
            "computer": {"TotalPhysicalMemory": 1024},
            "monitors": [{"Name": "M", "ScreenWidth": 1280, "ScreenHeight": 720}],
        }
    )
    cp = subprocess.CompletedProcess(["powershell"], 0, sample_json, "")
    res = core.probe_windows_system(
        platform_name="win32", which=lambda name: "powershell.exe",
        run_cmd=lambda cmd, timeout=15.0: cp,
    )
    chk.check(res["available"] is True and res["gpus"][0]["Name"] == "GT", "probe parse JSON")
    cp_fail = subprocess.CompletedProcess(["powershell"], 1, "", "boom")
    res_fail = core.probe_windows_system(
        platform_name="win32", which=lambda name: "powershell.exe",
        run_cmd=lambda cmd, timeout=15.0: cp_fail,
    )
    chk.check(res_fail["available"] is False and res_fail["errors"], "probe rc failure")
    cp_bad = subprocess.CompletedProcess(["powershell"], 0, "not json", "")
    res_bad = core.probe_windows_system(
        platform_name="win32", which=lambda name: "powershell.exe",
        run_cmd=lambda cmd, timeout=15.0: cp_bad,
    )
    chk.check(res_bad["available"] is False, "probe bad JSON")
    res_none = core.probe_windows_system(
        platform_name="win32", which=lambda name: None,
        run_cmd=lambda cmd, timeout=15.0: cp,
    )
    chk.check(res_none["available"] is False, "probe no powershell")
    res_nonwin = core.probe_windows_system(platform_name="linux")
    chk.check(res_nonwin["available"] is False, "probe non-windows")


def test_cli_and_logs(chk: Checker, tool: Path, work: Path, core) -> None:
    mini_data = make_mini_data(work)
    fake_exe, marker = make_fake_exe(work, "main")
    out_dir = work / "logs"

    # --list
    r = run_cmd([sys.executable, str(tool), "--list", "--plan", "default"])
    chk.check(r.returncode == 0, f"--list rc={r.returncode}: {r.stderr}")
    chk.check("configs=48" in r.stdout, "--list default configs=48")
    chk.check("major_settings=10 minor_settings=13" in r.stdout, "--list 10+13 header")
    chk.check("dimension internal_scale_pct" in r.stdout, "--list dimension line")
    chk.check("minor_bundle light configs=16" in r.stdout, "--list light bundle line")
    chk.check("minor_bundle medium impact:" in r.stdout, "--list bundle impact line")
    chk.check("C0001 base@light minor_bundle=light" in r.stdout, "--list C0001 base@light")
    chk.check(not marker.exists(), "--list must not launch exe")
    rfull = run_cmd([sys.executable, str(tool), "--list", "--plan", "full"])
    chk.check(rfull.returncode == 0 and "configs=264" in rfull.stdout, "--list full 264")
    chk.check("minor_bundle heavy configs=88" in rfull.stdout, "--list full heavy 88")

    # --dry-run
    r = run_cmd(
        [
            sys.executable, str(tool), "--dry-run", "--exe", str(fake_exe),
            "--data-dir", str(mini_data), "--out-dir", str(out_dir),
            "--no-meta-probe", "--session-id", "dry-sess",
        ]
    )
    chk.check(r.returncode == 0, f"--dry-run rc={r.returncode}: {r.stderr}")
    chk.check("dry_run: no process launched" in r.stdout, "--dry-run message")
    chk.check("plan=default v1 configs=48" in r.stdout, "--dry-run default configs=48")
    chk.check("total_runs=145" in r.stdout, "--dry-run total runs 145")
    chk.check("major_settings=10 minor_bundles=light,medium,heavy" in r.stdout,
              "--dry-run major/bundles line")
    chk.check('"light":16' in r.stdout or '"light": 16' in r.stdout,
              "--dry-run minor bundle counts")
    sample_line = next(
        (ln for ln in r.stdout.splitlines() if ln.startswith("sample_command=")), ""
    )
    sample_cmd = json.loads(sample_line[len("sample_command="):]) if sample_line else []
    chk.check(
        "--vsync" in sample_cmd and "0" in sample_cmd and "--profile" in sample_cmd,
        "--dry-run sample cmd",
    )
    chk.check(not marker.exists(), "--dry-run must not launch exe")
    chk.check(not (out_dir / "dry-sess").exists(), "--dry-run must not create session dir")

    # Полная сессия: прогрев + успех/ошибка/успех, формат логов.
    plan_file = work / "plan_cli.json"
    plan_file.write_text(
        json.dumps(
            {
                "plan_id": "cli-test",
                "description": "cli test plan",
                "configs": [
                    {"config_id": "A", "config_name": "ok-25", "minor_bundle": "light",
                     "settings": {"internal_scale_pct": 25}},
                    {"config_id": "B", "config_name": "fail-50", "minor_bundle": "heavy",
                     "settings": {"internal_scale_pct": 50}},
                    {"config_id": "C", "config_name": "ok-25b",
                     "settings": {"internal_scale_pct": 25, "window_mode": "borderless"}},
                ],
            }
        ),
        encoding="utf-8",
    )
    r = run_cmd(
        [
            sys.executable, str(tool), "--plan-file", str(plan_file),
            "--exe", str(fake_exe), "--data-dir", str(mini_data),
            "--out-dir", str(out_dir), "--session-id", "sess1",
            "--repeats", "1", "--warmup", "1", "--frames", "7",
            "--scenario", "stage4-bando", "--timeout", "10",
            "--no-meta-probe", "--build-version", "test-build",
        ]
    )
    chk.check(r.returncode == 0, f"session rc={r.returncode}: {r.stderr}\n{r.stdout}")
    sess = out_dir / "sess1"
    for rel in ("metadata.json", "plan.json", "runs.jsonl", "runs.csv", "configs/A.json",
                "configs/B.json", "configs/C.json", "configs/WARMUP.json", "raw/R0001.txt"):
        chk.check((sess / rel).is_file(), f"session missing {rel}")
    header = json.loads((sess / "metadata.json").read_text(encoding="utf-8"))
    chk.check(header["build"]["version"] == "test-build", "header build version")
    chk.check(header["session"]["run_protocol"]["vsync"] == 0, "header vsync 0")
    chk.check(header["session"]["run_protocol"]["frames"] == 7, "header frames 7")
    chk.check(header["session"]["run_protocol"]["scenario"] == "stage4-bando", "header scenario")
    chk.check(header["session"]["plan"]["config_count"] == 3, "header plan count")
    chk.check(header["session"]["plan"]["missing_coverage"], "custom plan reports missing coverage")
    chk.check(header["session"]["plan"]["minor_bundle_counts"] ==
              {"light": 1, "medium": 1, "heavy": 1, "custom": 0} or
              header["session"]["plan"]["minor_bundle_counts"].get("light") == 1,
              f"header minor bundle counts {header['session']['plan']['minor_bundle_counts']}")
    chk.check(set(header["session"]["plan"]["minor_bundle_order"]) == {"light", "medium", "heavy"},
              "header minor bundle order")
    chk.check(len(header["session"]["plan"]["minor_setting_names"]) == 13,
              "header minor settings")
    chk.check("light" in header["session"]["plan"]["minor_bundles"] and
              len(header["session"]["plan"]["minor_bundles"]["light"]["values"]) == 13,
              "header minor bundle definitions")
    chk.check(bool(re.match(iso_ms_regex(), header["timestamp_iso"])), "header ts ms")
    chk.check(isinstance(header["epoch_ms"], int), "header epoch int")
    chk.check("gpus" in header and "os" in header and "cpu" in header and "display" in header,
              "header metadata sections")
    chk.check(header["probe"]["available"] is False, "no-meta-probe flag")

    lines = (sess / "runs.jsonl").read_text(encoding="utf-8").splitlines()
    chk.check(len(lines) == 5, f"jsonl lines={len(lines)} (header+4 runs)")
    hdr_line = json.loads(lines[0])
    chk.check(hdr_line["record"] == "header" and hdr_line["session"]["session_id"] == "sess1",
              "jsonl header line")
    chk.check("gpus" in hdr_line and "display" in hdr_line, "jsonl header metadata")
    records = [json.loads(line) for line in lines[1:]]
    for rec in records:
        chk.check(rec["record"] == "run", "run record type")
        chk.check(bool(re.match(iso_ms_regex(), rec["timestamp_iso"])), "run ts ms format")
        chk.check(iso_to_ms(rec["timestamp_iso"]) == rec["epoch_ms"], "run ts epoch match")
        for key in ("gpus", "display", "host", "os", "cpu", "probe", "build"):
            chk.check(key not in rec, f"metadata key {key} duplicated in run record")
        chk.check("settings" in rec and "command" in rec and "metrics" in rec, "run sections")
        chk.check("minor_bundle" in rec and rec["minor_bundle"] in
                  ("light", "medium", "heavy", "custom"), "run minor_bundle field")
        chk.check(rec["settings"]["vsync"] is False, "run settings vsync false")
        chk.check(rec["cli_overrides"]["vsync"] == 0, "run cli vsync 0")
        chk.check(rec["metrics"]["frames"] == 7 or rec["status"] != "ok",
                  "run frames or failed")
    chk.check([x["kind"] for x in records] == ["warmup", "measure", "measure", "measure"],
              "run kinds/order")
    chk.check(records[0]["config_id"] == "WARMUP" and records[0]["repeat"] == 0, "warmup row")
    chk.check(records[0]["minor_bundle"] == "medium", "warmup minor bundle medium")
    chk.check([x["minor_bundle"] for x in records] == ["medium", "light", "heavy", "medium"],
              f"run minor bundles {[x['minor_bundle'] for x in records]}")
    chk.check(records[1]["settings"]["osd"] is False and records[1]["settings"]["fx_ca"] is False,
              "light bundle values in snapshot")
    chk.check(records[2]["settings"]["fx_ca"] is True and records[2]["settings"]["fx_ca"] is True
              and records[2]["settings"]["hud_scale_pct"] == 125,
              "heavy bundle values in snapshot")
    chk.check(records[3]["settings"]["fx_ca"] is False and
              records[3]["settings"]["visibility_contrast_strength"] == 1.5,
              "medium bundle values in snapshot")
    chk.check([x["status"] for x in records] == ["ok", "ok", "nonzero_exit", "ok"],
              f"run statuses {[x['status'] for x in records]}")
    chk.check(records[2]["error_tag"] == "MT-E-GL-UNAVAILABLE" and records[2]["exit_code"] == 2,
              "error row fields")
    chk.check(records[2]["metrics"]["stable"] is False, "error row not stable")
    ok_row = records[1]
    m = ok_row["metrics"]
    chk.check(m["p99_ms"] is not None and m["min_ms"] is not None, "ok row p99/min parsed")
    chk.check(m["fps_mean"] is not None and m["draw_calls"] == 66 and m["triangles"] == 12345,
              "ok row fps/dc/tris")
    chk.check(m["vram_kb"] == 2048 and m["stable"] is True, "ok row vram/stable")
    chk.check(ok_row["config_id"] == "A" and ok_row["repeat"] == 1, "ok row cfg/repeat")
    chk.check(ok_row["settings"]["internal_scale_pct"] == 25, "ok row settings snapshot")
    chk.check("--window-mode window" in " ".join(ok_row["command"]), "ok row command window")
    chk.check("--window-mode borderless" in " ".join(records[3]["command"]),
              "borderless row command")
    chk.check("--vsync 0" in " ".join(ok_row["command"]), "command vsync 0")
    chk.check("--profile" in ok_row["command"], "command profile flag")
    chk.check(ok_row["cli_overrides"]["visibility_contrast_strength"] == "0.000",
              "cli strength format light")
    chk.check(records[3]["cli_overrides"]["visibility_contrast_strength"] == "1.500",
              "cli strength format medium")
    # configs/A.json == фактически записанный settings_graphics.json.
    doc_a = json.loads((sess / "configs" / "A.json").read_text(encoding="utf-8"))
    chk.check(doc_a["format_version"] == 1 and doc_a["settings"]["internal_scale_pct"] == 25,
              "configs/A.json content")
    chk.check(doc_a["settings"]["vsync"] is False, "configs/A.json vsync false")
    raw = (sess / "raw" / "R0002.txt").read_text(encoding="utf-8")
    chk.check("timestamp_iso=" in raw and "epoch_ms=" in raw and "mt_app: PROFILE" in raw,
              "raw log content")
    chk.check("# command=" in raw, "raw command line")
    chk.check("minor_bundle=light" in raw, "raw minor_bundle line")
    plan_doc = json.loads((sess / "plan.json").read_text(encoding="utf-8"))
    chk.check(len(plan_doc["configs"]) == 3, "plan.json configs")
    chk.check(bool(re.match(iso_ms_regex(), plan_doc["generated_at_iso"])), "plan.json timestamp")
    chk.check(plan_doc["configs"][0]["settings"]["internal_scale_pct"] == 25, "plan.json settings")
    chk.check([c["minor_bundle"] for c in plan_doc["configs"]] == ["light", "heavy", "medium"],
              "plan.json minor_bundle per config")
    chk.check("light" in plan_doc["minor_bundles"] and
              len(plan_doc["minor_bundles"]["light"]["values"]) == 13,
              "plan.json minor bundle definitions")
    chk.check(plan_doc["minor_bundle_counts"].get("light") == 1 and
              plan_doc["minor_bundle_counts"].get("heavy") == 1 and
              plan_doc["minor_bundle_counts"].get("medium") == 1,
              "plan.json minor bundle counts")

    # CSV
    with open(sess / "runs.csv", newline="", encoding="utf-8") as fh:
        reader = csv.DictReader(fh)
        fieldnames = list(reader.fieldnames or [])
        rows = list(reader)
    chk.check(len(rows) == 4, f"csv rows={len(rows)}")
    for bad in ("gpus", "hostname", "provider", "driver", "display"):
        chk.check(bad not in fieldnames, f"csv metadata column {bad} present")
    for col in ("timestamp_iso", "epoch_ms", "config_id", "minor_bundle", "settings_json",
                "fps_mean", "p99_ms", "min_ms", "stable", "command_json", "reported_json"):
        chk.check(col in fieldnames, f"csv missing column {col}")
    for row in rows:
        chk.check(bool(re.match(iso_ms_regex(), row["timestamp_iso"])), "csv ts ms")
        chk.check(row["epoch_ms"].isdigit(), "csv epoch_ms")
        sjson = json.loads(row["settings_json"])
        chk.check(sjson["vsync"] is False, "csv settings vsync false")
        chk.check(row["minor_bundle"] in ("light", "medium", "heavy", "custom"),
                  "csv minor_bundle value")
        chk.check("gfx_scale" in json.loads(row["reported_json"]) or row["status"] != "ok",
                  "csv reported_json")
    chk.check([r["minor_bundle"] for r in rows] == ["medium", "light", "heavy", "medium"],
              "csv minor_bundle sequence")
    chk.check(rows[2]["status"] == "nonzero_exit" and rows[2]["error_tag"] == "MT-E-GL-UNAVAILABLE",
              "csv error row")
    chk.check(rows[1]["stable"] == "true" and rows[1]["p99_ms"] != "", "csv ok row values")
    # Повтор с тем же session-id в непустой каталог отклоняется.
    r2 = run_cmd(
        [
            sys.executable, str(tool), "--plan-file", str(plan_file),
            "--exe", str(fake_exe), "--data-dir", str(mini_data),
            "--out-dir", str(out_dir), "--session-id", "sess1", "--no-meta-probe",
        ]
    )
    chk.check(r2.returncode == 2 and "exists" in r2.stderr, "existing session dir rejected")

    # --limit и порядок повторов (repeat outer, configs inner).
    r = run_cmd(
        [
            sys.executable, str(tool), "--exe", str(fake_exe), "--data-dir", str(mini_data),
            "--out-dir", str(out_dir), "--session-id", "sess_limit", "--limit", "2",
            "--repeats", "2", "--warmup", "0", "--frames", "5",
            "--timeout", "10", "--no-meta-probe",
        ]
    )
    chk.check(r.returncode == 0, f"limit session rc={r.returncode}: {r.stderr}")
    lim_lines = (out_dir / "sess_limit" / "runs.jsonl").read_text(encoding="utf-8").splitlines()
    lim_recs = [json.loads(x) for x in lim_lines[1:]]
    chk.check([x["kind"] for x in lim_recs] == ["measure"] * 4, "limit kinds")
    chk.check([x["repeat"] for x in lim_recs] == [1, 1, 2, 2],
              f"repeat order {[x['repeat'] for x in lim_recs]}")
    chk.check([x["config_id"] for x in lim_recs] == ["C0001", "C0002", "C0001", "C0002"],
              "config repeat order")
    chk.check(lim_recs[1]["settings"]["internal_scale_pct"] == 50, "C0002 internal_scale 50")
    chk.check(lim_recs[1]["settings"]["resolution"] == "1920x1080", "C0002 resolution 1080p")
    chk.check(lim_recs[1]["minor_bundle"] == "light", "C0002 bundle light")


def test_timeout_and_launch_error(chk: Checker, tool: Path, work: Path, core, main_mod) -> None:
    mini_data = make_mini_data(work / "timeout_case")
    dummy_exe = work / "timeout_case" / "dummy_mt_app.exe"
    dummy_exe.parent.mkdir(parents=True, exist_ok=True)
    dummy_exe.write_bytes(b"dummy")
    plan_file = work / "timeout_case" / "plan.json"
    plan_file.write_text(
        json.dumps(
            {
                "plan_id": "timeout-test",
                "configs": [
                    {"config_id": "K1", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K2", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K3", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K4", "settings": {"internal_scale_pct": 25}},
                ],
            }
        ),
        encoding="utf-8",
    )
    out_dir = work / "timeout_case" / "logs"
    calls = {"n": 0}
    orig = main_mod.run_mt_app

    def fake_run(cmd, cwd, timeout):
        calls["n"] += 1
        n = calls["n"]
        if n == 2:
            return {
                "stdout": "",
                "stderr": "",
                "returncode": None,
                "timed_out": True,
                "launch_error": None,
                "duration_ms": 10.0,
            }
        if n == 3:
            return {
                "stdout": "",
                "stderr": "",
                "returncode": None,
                "timed_out": False,
                "launch_error": "simulated launch error",
                "duration_ms": 1.0,
            }
        return fake_ok_run_dict(cmd, cwd, timeout)

    try:
        main_mod.run_mt_app = fake_run
        rc = main_mod.main(
            [
                "--plan-file", str(plan_file), "--exe", str(dummy_exe),
                "--data-dir", str(mini_data), "--out-dir", str(out_dir),
                "--session-id", "sess_timeout", "--repeats", "1", "--warmup", "0",
                "--frames", "7", "--timeout", "0.1", "--no-meta-probe",
            ]
        )
    finally:
        main_mod.run_mt_app = orig
    chk.check(rc == 0, f"timeout session rc={rc}")
    sess = out_dir / "sess_timeout"
    lines = (sess / "runs.jsonl").read_text(encoding="utf-8").splitlines()
    chk.check(len(lines) == 5, f"timeout jsonl lines={len(lines)}")
    recs = [json.loads(x) for x in lines[1:]]
    chk.check([r["status"] for r in recs] == ["ok", "timeout", "launch_error", "ok"],
              f"timeout statuses {[r['status'] for r in recs]}")
    chk.check(recs[1]["timed_out"] is True and recs[1]["exit_code"] is None, "timeout row fields")
    chk.check("timeout" in (recs[1]["error"] or "").lower(), "timeout error text")
    chk.check("simulated launch error" in (recs[2]["error"] or ""), "launch error row text")
    chk.check(all(re.match(iso_ms_regex(), r["timestamp_iso"]) for r in recs),
              "timeout rows timestamp ms")
    with open(sess / "runs.csv", newline="", encoding="utf-8") as fh:
        rows = list(csv.DictReader(fh))
    chk.check(len(rows) == 4, "timeout csv rows")
    chk.check([row["status"] for row in rows] == ["ok", "timeout", "launch_error", "ok"],
              "timeout csv statuses")
    chk.check(rows[1]["timed_out"] == "true", "timeout csv flag")
    chk.check(all(r.get("minor_bundle") == "medium" for r in recs),
              "timeout rows default minor bundle medium")
    chk.check("minor_bundle" in rows[0], "timeout csv minor_bundle column")


def test_short(chk: Checker, tool: Path, work: Path, core, main_mod) -> None:
    case = work / "short_case"
    case.mkdir(parents=True, exist_ok=True)
    mini_data = make_mini_data(case)
    fake_exe, marker = make_fake_exe(case, "short")
    out_dir = case / "short_logs"
    plan_file = case / "plan_short.json"
    plan_file.write_text(
        json.dumps(
            {
                "plan_id": "short-test",
                "configs": [
                    {"config_id": "A", "config_name": "ok-25", "minor_bundle": "light",
                     "settings": {"internal_scale_pct": 25}},
                    {"config_id": "B", "config_name": "fail-50", "minor_bundle": "heavy",
                     "settings": {"internal_scale_pct": 50}},
                    {"config_id": "C", "config_name": "ok-25b", "minor_bundle": "medium",
                     "settings": {"internal_scale_pct": 25, "window_mode": "borderless"}},
                ],
            }
        ),
        encoding="utf-8",
    )
    expected_header = list(core.SHORT_COLUMNS)
    chk.check(len(expected_header) == 28, f"short header columns={len(expected_header)}")
    chk.check(expected_header == list(core.SHORT_SETTING_FIELDS) + list(core.SHORT_METRIC_FIELDS),
              "short columns = 23 settings + metrics")
    chk.check(core.SHORT_METRIC_FIELDS == ("fps", "mean_ms", "p95_ms", "p99_ms", "max_ms"),
              f"short metric fields={core.SHORT_METRIC_FIELDS}")
    chk.check("vsync" not in core.SHORT_SETTING_FIELDS, "short must not include vsync")
    chk.check(len(core.SHORT_SETTING_FIELDS) == 23, "short settings count 23")

    # Первый short-прогон: прогрев + 3 измеренных (один с ошибкой).
    r = run_cmd(
        [
            sys.executable, str(tool), "--short", "--plan-file", str(plan_file),
            "--exe", str(fake_exe), "--data-dir", str(mini_data),
            "--out-dir", str(out_dir), "--repeats", "1", "--warmup", "1",
            "--frames", "5", "--scenario", "stage4-bando", "--timeout", "10",
            "--no-meta-probe",
        ]
    )
    chk.check(r.returncode == 0, f"short rc={r.returncode}: {r.stderr}\n{r.stdout}")
    entries = sorted(p.name for p in out_dir.iterdir())
    chk.check(entries == ["runs_short.csv"], f"short out-dir entries={entries}")
    chk.check(all(p.is_file() for p in out_dir.iterdir()), "short out-dir only files")
    short_path = out_dir / "runs_short.csv"
    raw_text = short_path.read_text(encoding="utf-8")
    lines = raw_text.splitlines()
    chk.check(len(lines) == 4, f"short lines={len(lines)} (header+3 measured, no warmup)")
    with open(short_path, newline="", encoding="utf-8") as fh:
        reader = csv.reader(fh)
        all_rows = list(reader)
    chk.check(all_rows[0] == expected_header, f"short header mismatch: {all_rows[0]}")
    data_rows = all_rows[1:]
    chk.check(len(data_rows) == 3, f"short data rows={len(data_rows)}")
    for row in data_rows:
        chk.check(len(row) == 28, f"short row width={len(row)}")
    hdr = all_rows[0]
    row_map = [dict(zip(hdr, row)) for row in data_rows]
    first = row_map[0]
    chk.check(first["internal_scale_pct"] == "25" and first["quality"] == "medium",
              "short row0 scale/quality")
    chk.check(first["osd"] == "false" and first["hud"] == "false"
              and first["hud_scale_pct"] == "75" and first["fx_crt"] == "false",
              f"short row0 light settings: {first}")
    chk.check(first["resolution"] == "1920x1080" and first["window_mode"] == "window",
              "short row0 resolution/window")
    chk.check(first["fps"] != "" and first["mean_ms"] != "" and first["p95_ms"] != ""
              and first["p99_ms"] != "" and first["max_ms"] != "", "short row0 metrics present")
    fps0 = float(first["fps"])
    mean0 = float(first["mean_ms"])
    chk.check(abs(fps0 - 32.5) < 0.05, f"short row0 fps={fps0}")
    chk.check(abs(mean0 - 30.769) < 0.01, f"short row0 mean_ms={mean0}")
    chk.check(float(first["p95_ms"]) > mean0 and float(first["p99_ms"]) >= float(first["p95_ms"])
              and float(first["max_ms"]) >= float(first["p99_ms"]), "short row0 metric order")
    second = row_map[1]
    chk.check(second["internal_scale_pct"] == "50" and second["fx_ca"] == "true"
              and second["hud_scale_pct"] == "125", "short row1 heavy failed settings")
    chk.check(second["fps"] == "" and second["mean_ms"] == "" and second["p95_ms"] == ""
              and second["p99_ms"] == "" and second["max_ms"] == "", "short failed row empty metrics")
    third = row_map[2]
    chk.check(third["window_mode"] == "borderless" and third["osd"] == "true"
              and third["visibility_contrast_strength"] == "1.5" and third["fps"] != "",
              "short row2 medium settings/metrics")
    for forbidden in (
        "mt_app:", "--", "#", "config", "timestamp", "epoch", "status", "error",
        "bundle", "light", "heavy", "WARMUP", "R000", "python", "cmd", "C:", "2026-",
    ):
        chk.check(forbidden not in raw_text, f"short csv contains forbidden token {forbidden!r}")
    chk.check(len(marker.read_text(encoding="utf-8").splitlines()) == 4,
              "short invoked fake exe 1 warmup + 3 measured")

    # Повторный запуск: append в тот же единственный файл, заголовок один раз.
    r2 = run_cmd(
        [
            sys.executable, str(tool), "--short", "--plan-file", str(plan_file),
            "--exe", str(fake_exe), "--data-dir", str(mini_data),
            "--out-dir", str(out_dir), "--limit", "1", "--repeats", "1",
            "--warmup", "0", "--frames", "5", "--timeout", "10", "--no-meta-probe",
        ]
    )
    chk.check(r2.returncode == 0, f"short append rc={r2.returncode}: {r2.stderr}")
    entries2 = sorted(p.name for p in out_dir.iterdir())
    chk.check(entries2 == ["runs_short.csv"], f"short append entries={entries2}")
    with open(short_path, newline="", encoding="utf-8") as fh:
        all_rows2 = list(csv.reader(fh))
    chk.check(len(all_rows2) == 5, f"short append rows total={len(all_rows2)}")
    chk.check(all_rows2[0] == expected_header, "short append header unchanged/once")
    chk.check(sum(1 for row in all_rows2 if row == expected_header) == 1,
              "short append header appears exactly once")
    chk.check(all_rows2[4][0] == "25", "short appended row settings")

    # dry-run / list в short-режиме не создают файлов.
    dry_dir = case / "short_dry"
    marker_before = len(marker.read_text(encoding="utf-8").splitlines())
    r3 = run_cmd(
        [
            sys.executable, str(tool), "--short", "--dry-run", "--exe", str(fake_exe),
            "--data-dir", str(mini_data), "--out-dir", str(dry_dir), "--no-meta-probe",
        ]
    )
    chk.check(r3.returncode == 0, f"short dry-run rc={r3.returncode}: {r3.stderr}")
    chk.check("short_log=" in r3.stdout and "runs_short.csv" in r3.stdout,
              "short dry-run prints short log path")
    chk.check("short_columns=" in r3.stdout and "max_ms" in r3.stdout,
              "short dry-run prints columns")
    chk.check("dry_run: no process launched" in r3.stdout, "short dry-run message")
    chk.check(not dry_dir.exists(), "short dry-run must not create out-dir")
    chk.check(len(marker.read_text(encoding="utf-8").splitlines()) == marker_before,
              "short dry-run must not launch exe")
    r4 = run_cmd([sys.executable, str(tool), "--short", "--list", "--plan", "default"])
    chk.check(r4.returncode == 0 and "configs=48" in r4.stdout, "short list default 48")

    # Ошибки/таймауты в short-режиме: строки пишутся, сессия продолжается.
    case2 = work / "short_timeout"
    mini2 = make_mini_data(case2)
    dummy_exe = case2 / "dummy_mt_app.exe"
    dummy_exe.write_bytes(b"dummy")
    plan4 = case2 / "plan4.json"
    plan4.write_text(
        json.dumps(
            {
                "plan_id": "short-timeout",
                "configs": [
                    {"config_id": "K1", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K2", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K3", "settings": {"internal_scale_pct": 25}},
                    {"config_id": "K4", "settings": {"internal_scale_pct": 25}},
                ],
            }
        ),
        encoding="utf-8",
    )
    short_out2 = case2 / "short_logs"
    calls = {"n": 0}
    orig = main_mod.run_mt_app

    def fake_run(cmd, cwd, timeout):
        calls["n"] += 1
        n = calls["n"]
        if n == 2:
            return {"stdout": "", "stderr": "", "returncode": None, "timed_out": True,
                    "launch_error": None, "duration_ms": 5.0}
        if n == 3:
            return {"stdout": "", "stderr": "", "returncode": None, "timed_out": False,
                    "launch_error": "simulated launch error", "duration_ms": 1.0}
        return fake_ok_run_dict(cmd, cwd, timeout)

    try:
        main_mod.run_mt_app = fake_run
        rc = main_mod.main(
            [
                "--short", "--plan-file", str(plan4), "--exe", str(dummy_exe),
                "--data-dir", str(mini2), "--out-dir", str(short_out2),
                "--repeats", "1", "--warmup", "0", "--frames", "7",
                "--timeout", "0.1", "--no-meta-probe",
            ]
        )
    finally:
        main_mod.run_mt_app = orig
    chk.check(rc == 0, f"short timeout rc={rc}")
    entries3 = sorted(p.name for p in short_out2.iterdir())
    chk.check(entries3 == ["runs_short.csv"], f"short timeout entries={entries3}")
    with open(short_out2 / "runs_short.csv", newline="", encoding="utf-8") as fh:
        rows3 = list(csv.reader(fh))
    chk.check(len(rows3) == 5, f"short timeout rows={len(rows3)}")
    chk.check(rows3[0] == expected_header, "short timeout header")
    rmap = [dict(zip(rows3[0], row)) for row in rows3[1:]]
    chk.check(rmap[0]["fps"] != "" and rmap[3]["fps"] != "", "short ok rows have fps")
    for idx in (1, 2):
        chk.check(rmap[idx]["fps"] == "" and rmap[idx]["mean_ms"] == ""
                  and rmap[idx]["p95_ms"] == "" and rmap[idx]["p99_ms"] == ""
                  and rmap[idx]["max_ms"] == "", f"short failed row {idx} empty metrics")
        chk.check(rmap[idx]["internal_scale_pct"] == "25"
                  and rmap[idx]["quality"] == "medium", f"short failed row {idx} settings")
    chk.check(all(len(row) == 28 for row in rows3), "short timeout row width")


def test_package(chk: Checker, package: Path, work: Path) -> None:
    mini_repo = work / "mini_repo"
    for rel in (
        "levels/race_ring/race_ring.mtlvl",
        "levels/bando/bando.mtlvl",
        "presets/drone_5_freestyle.json",
        "presets/drone_3_cinewhoop.json",
        "presets/input_profile_elrs.json",
        "assets/ui/manifest.json",
    ):
        p = mini_repo / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("dummy", encoding="utf-8")
    fake_exe = work / "pkg_exe.bin"
    fake_exe.write_bytes(b"exe-bytes")

    # Фейковый минимальный layout Python runtime (без копирования реальных 14 МБ в ctest).
    runtime = work / "fake_python_runtime"
    runtime.mkdir(parents=True, exist_ok=True)
    for name in ("python.exe", "python312.dll", "python3.dll", "vcruntime140.dll"):
        (runtime / name).write_bytes(b"fake-" + name.encode("ascii"))
    (runtime / "LICENSE.txt").write_text("Python Software Foundation License", encoding="utf-8")
    (runtime / "Lib").mkdir()
    (runtime / "Lib" / "os.py").write_text("# fake os\n", encoding="utf-8")
    (runtime / "Lib" / "encodings").mkdir()
    (runtime / "Lib" / "encodings" / "__init__.py").write_text("# enc\n", encoding="utf-8")
    (runtime / "Lib" / "site-packages").mkdir()
    (runtime / "Lib" / "site-packages" / "big.py").write_text("x = 1\n", encoding="utf-8")
    (runtime / "Lib" / "test").mkdir()
    (runtime / "Lib" / "test" / "test_big.py").write_text("x = 1\n", encoding="utf-8")
    (runtime / "Lib" / "__pycache__").mkdir()
    (runtime / "Lib" / "__pycache__" / "os.cpython-312.pyc").write_bytes(b"pyc")

    dest = work / "bundle_out"
    base_cmd = [
        sys.executable, str(package), "--repo", str(mini_repo), "--dest", str(dest),
        "--exe", str(fake_exe), "--data-dir", str(mini_repo),
        "--python-dir", str(runtime),
    ]
    r = run_cmd(base_cmd)
    chk.check(r.returncode == 0, f"package rc={r.returncode}: {r.stderr}\n{r.stdout}")
    for rel in (
        "README.md",
        "run_gfx_bench.cmd",
        "run_gfx_bench_oneclick.cmd",
        "run_short.cmd",
        "run_oneclick_short.cmd",
        "mt_gfx_bench.py",
        "bench_core.py",
        "plan.example.json",
        "mt_app.exe",
        "python/python.exe",
        "python/python312.dll",
        "python/python3.dll",
        "python/vcruntime140.dll",
        "python/LICENSE.txt",
        "python/Lib/os.py",
        "python/Lib/encodings/__init__.py",
        "data/levels/race_ring/race_ring.mtlvl",
        "data/presets/drone_5_freestyle.json",
        "data/assets/ui/manifest.json",
        "MANIFEST.json",
    ):
        chk.check((dest / rel).is_file(), f"bundle missing {rel}")
    chk.check(not (dest / "python" / "Lib" / "site-packages").exists(),
              "bundle must exclude site-packages")
    chk.check(not (dest / "python" / "Lib" / "test").exists(), "bundle must exclude test")
    chk.check(not (dest / "python" / "Lib" / "__pycache__").exists(),
              "bundle must exclude __pycache__")
    wrapper = (dest / "run_gfx_bench.cmd").read_text(encoding="utf-8")
    oneclick = (dest / "run_gfx_bench_oneclick.cmd").read_text(encoding="utf-8")
    short_wrapper = (dest / "run_short.cmd").read_text(encoding="utf-8")
    short_oneclick = (dest / "run_oneclick_short.cmd").read_text(encoding="utf-8")
    readme = (dest / "README.md").read_text(encoding="utf-8")
    chk.check("python\\python.exe" in wrapper and "python" in wrapper,
              "wrapper must prefer embedded python")
    chk.check("python\\python.exe" in oneclick, "oneclick must prefer embedded python")
    chk.check("pause" in oneclick and "MT_GFX_BENCH_NO_PAUSE" in oneclick,
              "oneclick must pause and support no-pause env")
    chk.check("logs" in oneclick and "out-dir" in oneclick, "oneclick passes out-dir logs")
    chk.check("run_gfx_bench_oneclick.cmd" in readme and "python\\python.exe" in readme,
              "README documents embedded python and oneclick")
    chk.check("python\\python.exe" in short_wrapper and "--short" in short_wrapper,
              "run_short.cmd must prefer embedded python and pass --short")
    chk.check("python\\python.exe" in short_oneclick and "--short" in short_oneclick,
              "run_oneclick_short.cmd must prefer embedded python and pass --short")
    chk.check("runs_short.csv" in short_oneclick and "pause" in short_oneclick
              and "MT_GFX_BENCH_NO_PAUSE" in short_oneclick,
              "one-click short must show runs_short.csv path, pause and support no-pause env")
    chk.check("run_short.cmd" in readme and "run_oneclick_short.cmd" in readme
              and "runs_short.csv" in readme,
              "README documents short launchers and runs_short.csv")
    manifest = json.loads((dest / "MANIFEST.json").read_text(encoding="utf-8"))
    chk.check(bool(re.match(iso_ms_regex(), manifest["timestamp_iso"])), "manifest timestamp ms")
    paths = {item["path"]: item for item in manifest["files"]}
    chk.check("mt_app.exe" in paths, "manifest has exe")
    chk.check(paths["mt_app.exe"]["sha256"] == hashlib.sha256(b"exe-bytes").hexdigest(),
              "manifest exe sha256")
    py_info = manifest.get("python_runtime", {})
    chk.check(py_info.get("included") is True, "manifest python_runtime included")
    chk.check(py_info.get("exe") == "python/python.exe", "manifest python exe path")
    chk.check(py_info.get("version") == "3.12",
              f"manifest python version from dll layout: {py_info.get('version')}")
    chk.check("python312.dll" in py_info.get("dlls", []), "manifest python dlls")
    chk.check(py_info.get("license") == "python/LICENSE.txt", "manifest python license")
    chk.check("python/python.exe" in paths and "python/LICENSE.txt" in paths,
              "manifest files include python runtime")
    chk.check("run_short.cmd" in paths and "run_oneclick_short.cmd" in paths,
              "manifest files include short launchers")
    chk.check("python/Lib/site-packages/big.py" not in paths, "manifest excludes site-packages")
    chk.check(manifest.get("bundle_size_bytes", 0) > 0, "manifest bundle size")

    r2 = run_cmd(base_cmd)
    chk.check(r2.returncode == 2, "package existing dest requires --force")
    r3 = run_cmd(base_cmd + ["--force"])
    chk.check(r3.returncode == 0, "package --force")
    r4 = run_cmd(
        [
            sys.executable, str(package), "--repo", str(mini_repo),
            "--dest", str(work / "bundle_out2"), "--exe", str(work / "missing.exe"),
            "--data-dir", str(mini_repo), "--python-dir", str(runtime),
        ]
    )
    chk.check(r4.returncode == 2, "package missing exe rejected")
    r5 = run_cmd(
        [
            sys.executable, str(package), "--repo", str(mini_repo),
            "--dest", str(work / "bundle_out3"), "--exe", str(fake_exe),
            "--data-dir", str(mini_repo), "--python-dir", str(work / "missing_runtime"),
        ]
    )
    chk.check(r5.returncode == 2, "package missing python runtime rejected")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", type=Path, required=True)
    ap.add_argument("--core", type=Path, required=True)
    ap.add_argument("--package", type=Path, required=True)
    ap.add_argument("--repo", type=Path, required=True)
    ap.add_argument("--workdir", type=Path, default=None)
    args = ap.parse_args(argv)

    chk = Checker()
    work = Path(args.workdir) if args.workdir else Path(tempfile.mkdtemp(prefix="gfx_bench_test_"))
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, exist_ok=True)

    tools_dir = args.tool.parent
    sys.path.insert(0, str(tools_dir))
    import bench_core as core  # noqa: E402
    main_mod = load_module("mt_gfx_bench_under_test", args.tool)

    test_ast_imports(chk, args.tool, args.core, args.package)
    test_timestamps(chk, core)
    test_plan(chk, core, tools_dir)
    test_parser(chk, core)
    test_metadata(chk, core, work)
    test_cli_and_logs(chk, args.tool, work, core)
    test_timeout_and_launch_error(chk, args.tool, work, core, main_mod)
    test_short(chk, args.tool, work, core, main_mod)
    test_package(chk, args.package, work)

    if chk.failures:
        print(f"gfx_bench_test: FAIL ({len(chk.failures)}/{chk.checks})", file=sys.stderr)
        return 1
    print(f"gfx_bench_test: PASS ({chk.checks} проверок)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
