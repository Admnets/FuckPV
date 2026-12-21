#!/usr/bin/env python3
"""mt_gfx_bench.py — Windows-бенчмарк комбинаций настроек графики FuckPV (T-137).

Локальный инструмент: многократно запускает mt_app с каждой конфигурацией из
явного плана (сценарий stage4-bando, VSync 0, одинаковые прогрев/длительность/
повторы), пишет машиночитаемые логи сессии. Только stdlib Python 3.11+:
никакой сети, загрузок, телеметрии и ИИ-сервисов.
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import bench_core as core  # noqa: E402

CSV_COLUMNS = [
    "run_id",
    "kind",
    "config_id",
    "config_name",
    "minor_bundle",
    "repeat",
    "timestamp_iso",
    "epoch_ms",
    "duration_ms",
    "exit_code",
    "timed_out",
    "status",
    "error_tag",
    "error",
    "internal_scale_pct",
    "quality",
    "post_enabled",
    "post_passes",
    "post_optics",
    "post_vtx",
    "post_grade",
    "post_effects",
    "fx_agc",
    "fx_crt",
    "fx_vignette",
    "fx_dither",
    "fx_saturation",
    "fx_ca",
    "visibility_mode",
    "visibility_contrast_strength",
    "visibility_presharp_strength",
    "osd",
    "hud",
    "osd_mode",
    "hud_scale_pct",
    "osd_alpha_pct",
    "camera_profile",
    "resolution",
    "window_mode",
    "vsync",
    "frames",
    "profile_frames",
    "mean_ms",
    "median_ms",
    "p95_ms",
    "p99_ms",
    "min_ms",
    "max_ms",
    "fps_mean",
    "fps_median",
    "fps_p95",
    "fps_p99",
    "fps_min",
    "fps_max",
    "ok_fps",
    "ok_frame_ms",
    "draw_calls",
    "triangles",
    "vram_kb",
    "asset_vram",
    "width",
    "height",
    "window_requested",
    "window_drawable",
    "stalls_50ms",
    "stalls_100ms",
    "stalls_250ms",
    "nan",
    "respawns",
    "crashes",
    "flight_starts",
    "fc_armed",
    "stable",
    "settings_json",
    "cli_overrides_json",
    "reported_json",
    "command_json",
]


def _json_compact(obj) -> str:
    return json.dumps(obj, ensure_ascii=False, sort_keys=True, separators=(",", ":"))


def _csv_cell(value) -> str:
    if value is None:
        return ""
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (dict, list)):
        return _json_compact(value)
    return str(value)


def csv_row_from_record(record: dict) -> dict:
    s = record["settings"]
    m = record["metrics"]
    row = {
        "run_id": record["run_id"],
        "kind": record["kind"],
        "config_id": record["config_id"],
        "config_name": record["config_name"],
        "minor_bundle": record["minor_bundle"],
        "repeat": record["repeat"],
        "timestamp_iso": record["timestamp_iso"],
        "epoch_ms": record["epoch_ms"],
        "duration_ms": record["duration_ms"],
        "exit_code": record["exit_code"],
        "timed_out": record["timed_out"],
        "status": record["status"],
        "error_tag": record["error_tag"],
        "error": record["error"],
        "internal_scale_pct": s["internal_scale_pct"],
        "quality": s["quality"],
        "post_enabled": s["post_enabled"],
        "post_passes": core.post_passes_mask(s),
        "post_optics": s["post_optics"],
        "post_vtx": s["post_vtx"],
        "post_grade": s["post_grade"],
        "post_effects": core.post_effects_mask(s),
        "fx_agc": s["fx_agc"],
        "fx_crt": s["fx_crt"],
        "fx_vignette": s["fx_vignette"],
        "fx_dither": s["fx_dither"],
        "fx_saturation": s["fx_saturation"],
        "fx_ca": s["fx_ca"],
        "visibility_mode": s["visibility_mode"],
        "visibility_contrast_strength": s["visibility_contrast_strength"],
        "visibility_presharp_strength": s["visibility_presharp_strength"],
        "osd": s["osd"],
        "hud": s["hud"],
        "osd_mode": s["osd_mode"],
        "hud_scale_pct": s["hud_scale_pct"],
        "osd_alpha_pct": s["osd_alpha_pct"],
        "camera_profile": s["camera_profile"],
        "resolution": s["resolution"],
        "window_mode": s["window_mode"],
        "vsync": s["vsync"],
        "frames": m.get("frames"),
        "profile_frames": m.get("profile_frames"),
        "mean_ms": m.get("mean_ms"),
        "median_ms": m.get("median_ms"),
        "p95_ms": m.get("p95_ms"),
        "p99_ms": m.get("p99_ms"),
        "min_ms": m.get("min_ms"),
        "max_ms": m.get("max_ms"),
        "fps_mean": m.get("fps_mean"),
        "fps_median": m.get("fps_median"),
        "fps_p95": m.get("fps_p95"),
        "fps_p99": m.get("fps_p99"),
        "fps_min": m.get("fps_min"),
        "fps_max": m.get("fps_max"),
        "ok_fps": m.get("ok_fps"),
        "ok_frame_ms": m.get("ok_frame_ms"),
        "draw_calls": m.get("draw_calls"),
        "triangles": m.get("triangles"),
        "vram_kb": m.get("vram_kb"),
        "asset_vram": m.get("asset_vram"),
        "width": m.get("width"),
        "height": m.get("height"),
        "window_requested": m.get("window_requested"),
        "window_drawable": m.get("window_drawable"),
        "stalls_50ms": m.get("stalls_50ms"),
        "stalls_100ms": m.get("stalls_100ms"),
        "stalls_250ms": m.get("stalls_250ms"),
        "nan": m.get("nan"),
        "respawns": m.get("respawns"),
        "crashes": m.get("crashes"),
        "flight_starts": m.get("flight_starts"),
        "fc_armed": m.get("fc_armed"),
        "stable": m.get("stable"),
        "settings_json": _json_compact(s),
        "cli_overrides_json": _json_compact(record["cli_overrides"]),
        "reported_json": _json_compact(record["reported"]),
        "command_json": _json_compact(record["command"]),
    }
    return {key: _csv_cell(row.get(key)) for key in CSV_COLUMNS}


def make_session_id() -> str:
    ms = time.time_ns() // 1_000_000
    secs = ms // 1000
    stamp = time.strftime("%Y%m%d-%H%M%S", time.gmtime(secs))
    return f"{stamp}-{ms % 1000:03d}"


def resolve_exe(arg: str | None) -> Path:
    if arg:
        return Path(arg)
    local = SCRIPT_DIR / "mt_app.exe"
    if local.is_file():
        return local
    repo = SCRIPT_DIR.parents[1]
    fallback = repo / "output" / "last-build" / "cleanroom" / "mt_app.exe"
    return fallback


def resolve_data_dir(arg: str | None) -> Path:
    if arg:
        return Path(arg)
    local = SCRIPT_DIR / "data"
    if local.is_dir():
        return local
    return SCRIPT_DIR.parents[1]


def write_atomic_text(path: Path, text: str) -> None:
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)


def run_mt_app(cmd: list[str], cwd: Path, timeout: float) -> dict:
    start = time.perf_counter()
    try:
        res = subprocess.run(
            cmd,
            cwd=str(cwd),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            check=False,
        )
        return {
            "stdout": res.stdout or "",
            "stderr": res.stderr or "",
            "returncode": res.returncode,
            "timed_out": False,
            "launch_error": None,
            "duration_ms": round((time.perf_counter() - start) * 1000.0, 3),
        }
    except subprocess.TimeoutExpired as exc:
        out = exc.stdout if isinstance(exc.stdout, str) else (exc.stdout or b"").decode("utf-8", "replace")
        err = exc.stderr if isinstance(exc.stderr, str) else (exc.stderr or b"").decode("utf-8", "replace")
        return {
            "stdout": out or "",
            "stderr": err or "",
            "returncode": None,
            "timed_out": True,
            "launch_error": None,
            "duration_ms": round((time.perf_counter() - start) * 1000.0, 3),
        }
    except OSError as exc:
        return {
            "stdout": "",
            "stderr": "",
            "returncode": None,
            "timed_out": False,
            "launch_error": str(exc),
            "duration_ms": round((time.perf_counter() - start) * 1000.0, 3),
        }


def _print_plan_summary(plan: dict, scenario: str, frames: int, repeats: int, warmup: int) -> None:
    measured = plan["config_count"] * repeats
    total = measured + max(0, warmup)
    print(
        f"plan={plan['plan_id']} v{plan['plan_version']} configs={plan['config_count']} "
        f"repeats={repeats} warmup={warmup} measured_runs={measured} total_runs={total}"
    )
    print(f"scenario={scenario} frames={frames} vsync={core.FORCED_VSYNC}")
    print(f"major_settings={len(core.DIMENSION_NAMES)} "
          f"minor_bundles={','.join(plan.get('minor_bundle_order', core.MINOR_BUNDLE_ORDER))}")
    print(f"factorial={','.join(plan['factorial']) if plan['factorial'] else '-'} "
          f"sweep_rest={'true' if plan['sweep_rest'] else 'false'} "
          f"max_configs={plan.get('max_configs', core.MAX_PLAN_CONFIGS)}")
    print(f"base={_json_compact(plan['base_settings'])}")
    print(f"minor_bundle_counts={_json_compact(plan.get('minor_bundle_counts', {}))}")
    if plan.get("missing_coverage"):
        print("coverage_missing=" + ",".join(plan["missing_coverage"]))
    if plan.get("missing_minor_bundles"):
        print("minor_bundles_missing=" + ",".join(plan["missing_minor_bundles"]))


def _print_list(plan: dict) -> None:
    print(f"plan: {plan['plan_id']} (version {plan['plan_version']}) configs={plan['config_count']}")
    if plan.get("description"):
        print(f"description: {plan['description']}")
    print(f"major_settings={len(core.DIMENSION_NAMES)} minor_settings={len(core.MINOR_SETTING_NAMES)}")
    for name in core.DIMENSION_NAMES:
        vals = plan["dimensions"][name]
        cov = plan["coverage"][name]
        val_text = "/".join(f"{core._fmt_value(v)}:{cov.get(core._fmt_value(v), 0)}" for v in vals)
        print(f"dimension {name}: {val_text}")
    for bundle in plan.get("minor_bundle_order", []):
        info = plan.get("minor_bundles", {}).get(bundle)
        if not info:
            continue
        count = plan.get("minor_bundle_counts", {}).get(bundle, 0)
        print(f"minor_bundle {bundle} configs={count}: {_json_compact(info['values'])}")
        print(f"minor_bundle {bundle} impact: {info.get('expected_fps_impact', '')}")
    if plan.get("missing_coverage"):
        print("missing_coverage: " + ", ".join(plan["missing_coverage"]))
    if plan.get("missing_minor_bundles"):
        print("missing_minor_bundles: " + ", ".join(plan["missing_minor_bundles"]))
    for cfg in plan["configs"]:
        print(
            f"{cfg['config_id']} {cfg['config_name']} minor_bundle={cfg.get('minor_bundle', 'custom')} "
            f"{_json_compact(cfg['settings'])}"
        )


def _build_header(
    args: argparse.Namespace,
    plan: dict,
    session_id: str,
    session_dir: Path,
    exe: Path,
    data_dir: Path,
    scenario: str,
    frames: int,
    out_dir: Path,
) -> dict:
    repo_root = SCRIPT_DIR.parents[1]
    header = core.collect_metadata(
        exe_path=exe,
        repo_root=repo_root,
        probe=not args.no_meta_probe,
        build_version=args.build_version,
        commit=args.commit,
        probe_timeout=args.meta_probe_timeout,
    )
    header["session"] = {
        "session_id": session_id,
        "out_dir": str(out_dir),
        "session_dir": str(session_dir),
        "exe": str(exe),
        "data_dir": str(data_dir),
        "extra_args": list(args.extra_arg or []),
        "run_protocol": {
            "scenario": scenario,
            "frames": frames,
            "vsync": core.FORCED_VSYNC,
            "repeats": args.repeats,
            "warmup_runs": args.warmup,
            "timeout_s": args.timeout,
            "order": "warmup-then-repeats-outer-configs-inner",
        },
        "plan": {
            "plan_id": plan["plan_id"],
            "plan_version": plan["plan_version"],
            "description": plan["description"],
            "config_count": plan["config_count"],
            "factorial": plan["factorial"],
            "sweep_rest": plan["sweep_rest"],
            "max_configs": plan.get("max_configs", core.MAX_PLAN_CONFIGS),
            "major_dimension_names": plan.get("major_dimension_names", list(core.DIMENSION_NAMES)),
            "minor_setting_names": plan.get("minor_setting_names", list(core.MINOR_SETTING_NAMES)),
            "minor_bundle_order": plan.get("minor_bundle_order", []),
            "minor_bundles": plan.get("minor_bundles", {}),
            "minor_bundle_counts": plan.get("minor_bundle_counts", {}),
            "missing_minor_bundles": plan.get("missing_minor_bundles", []),
            "dimensions": plan["dimensions"],
            "coverage": plan["coverage"],
            "missing_coverage": plan["missing_coverage"],
            "limited_to": plan.get("limited_to"),
            "base_settings": plan["base_settings"],
        },
    }
    return header


def _execute_and_log(
    *,
    seq: int,
    run_kind: str,
    config: dict,
    repeat: int,
    exe: Path,
    data_dir: Path,
    session_dir: Path,
    work_dir: Path,
    scenario: str,
    frames: int,
    timeout: float,
    extra_args: list[str],
    jsonl_fh,
    csv_writer,
    total: int,
) -> str:
    run_id = f"R{seq:04d}"
    config_id = config["config_id"]
    config_name = config["config_name"]
    minor_bundle = config.get("minor_bundle") or core.match_minor_bundle(config["settings"]) or "custom"
    settings = config["settings"]
    doc_text = core.settings_graphics_text(settings)
    write_atomic_text(work_dir / "settings_graphics.json", doc_text)
    cmd = core.build_run_command(exe, data_dir, work_dir, config, scenario, frames, extra_args)
    overrides = core.cli_overrides(config, scenario, frames)
    ts, epoch_ms = core.now_timestamp()

    proc = run_mt_app(cmd, work_dir, timeout)
    parsed = core.parse_mt_app_output(
        proc["stdout"], proc["stderr"], proc["returncode"], proc["timed_out"]
    )
    if proc["launch_error"]:
        parsed["status"] = "launch_error"
        parsed["error_tag"] = None
        parsed["error"] = proc["launch_error"]
    record = {
        "record": "run",
        "schema": core.RUN_SCHEMA,
        "run_id": run_id,
        "kind": run_kind,
        "config_id": config_id,
        "config_name": config_name,
        "minor_bundle": minor_bundle,
        "repeat": repeat,
        "timestamp_iso": ts,
        "epoch_ms": epoch_ms,
        "duration_ms": proc["duration_ms"],
        "exit_code": proc["returncode"],
        "timed_out": bool(proc["timed_out"]),
        "status": parsed["status"],
        "error_tag": parsed["error_tag"],
        "error": parsed["error"],
        "settings": settings,
        "cli_overrides": overrides,
        "command": cmd,
        "metrics": parsed["metrics"],
        "reported": parsed["reported"],
    }
    jsonl_fh.write(_json_compact(record) + "\n")
    jsonl_fh.flush()
    csv_writer.writerow(csv_row_from_record(record))
    raw_dir = session_dir / "raw"
    raw_text = (
        f"# timestamp_iso={ts} epoch_ms={epoch_ms} run_id={run_id} kind={run_kind} "
        f"config_id={config_id} config_name={config_name} minor_bundle={minor_bundle} "
        f"repeat={repeat}\n"
        f"# command={json.dumps(cmd, ensure_ascii=False)}\n"
        f"# exit_code={proc['returncode']} timed_out={proc['timed_out']} "
        f"duration_ms={proc['duration_ms']} status={parsed['status']}\n"
        f"# --- stdout ---\n{proc['stdout']}\n# --- stderr ---\n{proc['stderr']}\n"
    )
    (raw_dir / f"{run_id}.txt").write_text(raw_text, encoding="utf-8")
    m = parsed["metrics"]
    extra = ""
    if m.get("fps_mean") is not None:
        extra = f" fps_mean={m['fps_mean']} mean_ms={m['mean_ms']}"
    print(
        f"[{seq}/{total}] {run_id} {run_kind} cfg={config_id} bundle={minor_bundle} "
        f"rep={repeat} rc={proc['returncode']} status={parsed['status']} ts={ts}{extra}",
        flush=True,
    )
    return parsed["status"]


def _execute_config(
    exe: Path,
    data_dir: Path,
    work_dir: Path,
    config: dict,
    scenario: str,
    frames: int,
    timeout: float,
    extra_args: list[str],
) -> tuple[dict, dict]:
    write_atomic_text(work_dir / "settings_graphics.json", core.settings_graphics_text(config["settings"]))
    cmd = core.build_run_command(exe, data_dir, work_dir, config, scenario, frames, extra_args)
    proc = run_mt_app(cmd, work_dir, timeout)
    parsed = core.parse_mt_app_output(
        proc["stdout"], proc["stderr"], proc["returncode"], proc["timed_out"]
    )
    if proc["launch_error"]:
        parsed["status"] = "launch_error"
        parsed["error_tag"] = None
        parsed["error"] = proc["launch_error"]
    return proc, parsed


def _run_short(
    args: argparse.Namespace,
    plan: dict,
    exe: Path,
    data_dir: Path,
    out_dir: Path,
    scenario: str,
    frames: int,
) -> int:
    out_dir.mkdir(parents=True, exist_ok=True)
    log_path = out_dir / "runs_short.csv"
    need_header = not log_path.exists() or log_path.stat().st_size == 0
    measured_total = plan["config_count"] * args.repeats
    total = measured_total + args.warmup
    counts: dict[str, int] = {}
    print(
        f"gfx_bench[short]: file={log_path} configs={plan['config_count']} "
        f"repeats={args.repeats} warmup={args.warmup} rows={measured_total}",
        flush=True,
    )
    seq = 0
    with tempfile.TemporaryDirectory(prefix="mt_gfx_bench_") as tmp:
        work_dir = Path(tmp)
        with open(log_path, "a", encoding="utf-8", newline="") as csv_fh:
            writer = csv.DictWriter(
                csv_fh, fieldnames=core.SHORT_COLUMNS, extrasaction="ignore", lineterminator="\n"
            )
            if need_header:
                writer.writeheader()
                csv_fh.flush()
            try:
                if args.warmup > 0:
                    warm_cfg = {
                        "config_id": "WARMUP",
                        "config_name": "base",
                        "minor_bundle": core.match_minor_bundle(plan["base_settings"]) or "medium",
                        "settings": plan["base_settings"],
                    }
                    for _ in range(args.warmup):
                        seq += 1
                        proc, parsed = _execute_config(
                            exe, data_dir, work_dir, warm_cfg, scenario, frames,
                            args.timeout, args.extra_arg,
                        )
                        status = parsed["status"]
                        counts[status] = counts.get(status, 0) + 1
                        print(
                            f"[{seq}/{total}] warmup rc={proc['returncode']} status={status}",
                            flush=True,
                        )
                for repeat in range(1, args.repeats + 1):
                    for cfg in plan["configs"]:
                        seq += 1
                        proc, parsed = _execute_config(
                            exe, data_dir, work_dir, cfg, scenario, frames,
                            args.timeout, args.extra_arg,
                        )
                        row = core.short_row(cfg["settings"], parsed["metrics"])
                        writer.writerow({key: _csv_cell(row.get(key)) for key in core.SHORT_COLUMNS})
                        csv_fh.flush()
                        status = parsed["status"]
                        counts[status] = counts.get(status, 0) + 1
                        fps = row.get("fps")
                        print(
                            f"[{seq}/{total}] rep={repeat} cfg={cfg['config_id']} "
                            f"rc={proc['returncode']} status={status}"
                            + (f" fps={fps}" if fps is not None else ""),
                            flush=True,
                        )
            except KeyboardInterrupt:
                csv_fh.flush()
                print("gfx_bench[short]: interrupted; partial rows saved", file=sys.stderr)
                return 130
    ok = counts.get("ok", 0)
    failed = total - ok
    print(
        f"gfx_bench[short]: done rows={measured_total} ok={ok} failed={failed} file={log_path}"
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="FuckPV Windows gfx-settings benchmark (local, offline, stdlib only)"
    )
    ap.add_argument("--exe", default=None, help="path to mt_app.exe")
    ap.add_argument("--data-dir", default=None, help="dir with levels/, presets/, assets/ui/")
    ap.add_argument("--out-dir", default="logs", help="root for session dirs (default: logs)")
    ap.add_argument("--plan", default="default", choices=sorted(core.BUILTIN_PLANS))
    ap.add_argument("--plan-file", default=None, help="custom JSON plan file")
    ap.add_argument("--list", action="store_true", help="list plan configs and exit (no runs)")
    ap.add_argument("--dry-run", action="store_true", help="validate and print commands (no runs)")
    ap.add_argument("--limit", type=int, default=None, help="limit number of configs")
    ap.add_argument("--repeats", type=int, default=core.DEFAULT_REPEATS)
    ap.add_argument("--frames", type=int, default=None, help="frames per run (default: scenario)")
    ap.add_argument("--scenario", default=core.DEFAULT_SCENARIO)
    ap.add_argument("--warmup", type=int, default=core.DEFAULT_WARMUP)
    ap.add_argument("--timeout", type=float, default=core.DEFAULT_TIMEOUT_S)
    ap.add_argument("--session-id", default=None)
    ap.add_argument("--extra-arg", action="append", default=[])
    ap.add_argument("--build-version", default=None)
    ap.add_argument("--commit", default=None)
    ap.add_argument("--no-meta-probe", action="store_true")
    ap.add_argument("--meta-probe-timeout", type=float, default=15.0)
    ap.add_argument(
        "--short",
        action="store_true",
        help="short mode: write only <out-dir>/runs_short.csv (settings + fps + metrics)",
    )
    args = ap.parse_args(argv)

    try:
        plan = core.build_plan(args.plan, args.plan_file)
        if args.limit is not None:
            plan = core.slice_plan(plan, args.limit)
    except ValueError as exc:
        print(f"gfx_bench: error: {exc}", file=sys.stderr)
        return 2
    if args.repeats < 1:
        print("gfx_bench: error: --repeats must be >= 1", file=sys.stderr)
        return 2
    if args.warmup < 0:
        print("gfx_bench: error: --warmup must be >= 0", file=sys.stderr)
        return 2
    if args.timeout <= 0:
        print("gfx_bench: error: --timeout must be > 0", file=sys.stderr)
        return 2
    scenario = args.scenario
    frames = args.frames
    if frames is None:
        frames = core.SCENARIO_DEFAULT_FRAMES.get(scenario, core.DEFAULT_FRAMES)
    if frames <= 0:
        print("gfx_bench: error: --frames must be > 0", file=sys.stderr)
        return 2

    if args.list:
        _print_list(plan)
        return 0

    exe = resolve_exe(args.exe).resolve()
    data_dir = resolve_data_dir(args.data_dir).resolve()
    out_dir = Path(args.out_dir).resolve()
    session_id = args.session_id or make_session_id()
    session_dir = out_dir / session_id

    errors, warnings = core.validate_run_paths(exe, data_dir)
    for warning in warnings:
        print(f"gfx_bench: warning: {warning}", file=sys.stderr)
    if errors:
        for err in errors:
            print(f"gfx_bench: error: {err}", file=sys.stderr)
        return 2

    if args.dry_run:
        _print_plan_summary(plan, scenario, frames, args.repeats, args.warmup)
        if args.short:
            print(f"short_log={out_dir / 'runs_short.csv'} (single file, append)")
            print(f"exe={exe}")
            print(f"data_dir={data_dir}")
            print(f"short_columns={','.join(core.SHORT_COLUMNS)}")
            if plan.get("missing_coverage"):
                print("note: plan does not cover all dimension values (see missing_coverage)")
            print("dry_run: no process launched, no files written")
            return 0
        print(f"session_id={session_id} session_dir={session_dir}")
        print(f"exe={exe}")
        print(f"data_dir={data_dir}")
        if plan.get("missing_coverage"):
            print("note: plan does not cover all dimension values (see missing_coverage)")
        work_dummy = session_dir / "work"
        sample_cfg = plan["configs"][0]
        sample_cmd = core.build_run_command(
            exe, data_dir, work_dummy, sample_cfg, scenario, frames, args.extra_arg
        )
        print("sample_command=" + json.dumps(sample_cmd, ensure_ascii=False))
        print("dry_run: no process launched, no files written")
        return 0

    if args.short:
        return _run_short(args, plan, exe, data_dir, out_dir, scenario, frames)

    if session_dir.exists() and any(session_dir.iterdir()):
        print(f"gfx_bench: error: session dir exists and is not empty: {session_dir}", file=sys.stderr)
        return 2
    (session_dir / "raw").mkdir(parents=True, exist_ok=True)
    (session_dir / "configs").mkdir(parents=True, exist_ok=True)
    work_dir = session_dir / "work"
    work_dir.mkdir(parents=True, exist_ok=True)

    plan_ts, plan_epoch = core.now_timestamp()
    plan_doc = dict(plan)
    plan_doc["generated_at_iso"] = plan_ts
    plan_doc["generated_epoch_ms"] = plan_epoch
    plan_doc["scenario"] = scenario
    plan_doc["frames"] = frames
    plan_doc["vsync"] = core.FORCED_VSYNC
    (session_dir / "plan.json").write_text(
        json.dumps(plan_doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    for cfg in plan["configs"]:
        (session_dir / "configs" / f"{cfg['config_id']}.json").write_text(
            core.settings_graphics_text(cfg["settings"]), encoding="utf-8"
        )

    header = _build_header(
        args, plan, session_id, session_dir, exe, data_dir, scenario, frames, out_dir
    )
    if args.warmup > 0:
        (session_dir / "configs" / "WARMUP.json").write_text(
            core.settings_graphics_text(plan["base_settings"]), encoding="utf-8"
        )
    (session_dir / "metadata.json").write_text(
        json.dumps(header, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    measured_total = plan["config_count"] * args.repeats
    total = measured_total + args.warmup
    counts: dict[str, int] = {}

    print(
        f"gfx_bench: session={session_id} dir={session_dir} exe={exe} data_dir={data_dir}",
        flush=True,
    )
    _print_plan_summary(plan, scenario, frames, args.repeats, args.warmup)

    seq = 0
    with open(session_dir / "runs.jsonl", "w", encoding="utf-8", newline="\n") as jsonl_fh, open(
        session_dir / "runs.csv", "w", encoding="utf-8", newline=""
    ) as csv_fh:
        jsonl_fh.write(_json_compact(header) + "\n")
        jsonl_fh.flush()
        writer = csv.DictWriter(csv_fh, fieldnames=CSV_COLUMNS, extrasaction="ignore")
        writer.writeheader()
        csv_fh.flush()
        try:
            if args.warmup > 0:
                warm_cfg = {
                    "config_id": "WARMUP",
                    "config_name": "base",
                    "minor_bundle": core.match_minor_bundle(plan["base_settings"]) or "medium",
                    "settings": plan["base_settings"],
                }
                for _ in range(args.warmup):
                    seq += 1
                    status = _execute_and_log(
                        seq=seq,
                        run_kind="warmup",
                        config=warm_cfg,
                        repeat=0,
                        exe=exe,
                        data_dir=data_dir,
                        session_dir=session_dir,
                        work_dir=work_dir,
                        scenario=scenario,
                        frames=frames,
                        timeout=args.timeout,
                        extra_args=args.extra_arg,
                        jsonl_fh=jsonl_fh,
                        csv_writer=writer,
                        total=total,
                    )
                    counts[status] = counts.get(status, 0) + 1
                    csv_fh.flush()
            for repeat in range(1, args.repeats + 1):
                for cfg in plan["configs"]:
                    seq += 1
                    status = _execute_and_log(
                        seq=seq,
                        run_kind="measure",
                        config=cfg,
                        repeat=repeat,
                        exe=exe,
                        data_dir=data_dir,
                        session_dir=session_dir,
                        work_dir=work_dir,
                        scenario=scenario,
                        frames=frames,
                        timeout=args.timeout,
                        extra_args=args.extra_arg,
                        jsonl_fh=jsonl_fh,
                        csv_writer=writer,
                        total=total,
                    )
                    counts[status] = counts.get(status, 0) + 1
                    csv_fh.flush()
        except KeyboardInterrupt:
            csv_fh.flush()
            jsonl_fh.flush()
            print("gfx_bench: interrupted; partial session saved", file=sys.stderr)
            return 130

    ok = counts.get("ok", 0)
    failed = total - ok
    print(
        f"gfx_bench: done session={session_id} runs={total} ok={ok} failed={failed} "
        f"statuses={_json_compact(counts)} dir={session_dir}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
