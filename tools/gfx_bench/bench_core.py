#!/usr/bin/env python3
"""bench_core.py — ядро офлайн-бенчмарка настроек графики FuckPV (T-137).

Только stdlib Python 3.11+: без сети и без ИИ-сервисов. Модуль собирает
явный план конфигураций (матрицу настроек), строит снимок settings_graphics.json
и командную строку mt_app, разбирает вывод mt_app (PROFILE/OK/WINDOW) и
собирает локальную метаинформацию о ПК (best-effort, без сети).
"""
from __future__ import annotations

import datetime
import hashlib
import itertools
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

TOOL_NAME = "fuckpv-gfx-bench"
TOOL_VERSION = "1.0.0"
PLAN_VERSION = "1"

HEADER_SCHEMA = "fuckpv.gfx_benchmark.header.v1"
RUN_SCHEMA = "fuckpv.gfx_benchmark.run.v1"
PLAN_SCHEMA = "fuckpv.gfx_benchmark.plan.v1"
SETTINGS_SCHEMA = "urn:fuckpv:schema:settings_graphics:v1"

DEFAULT_SCENARIO = "stage4-bando"
SCENARIO_DEFAULT_FRAMES = {"stage4-bando": 140, "stage4": 140, "snr": 100}
DEFAULT_FRAMES = 140
DEFAULT_REPEATS = 3
DEFAULT_WARMUP = 1
DEFAULT_TIMEOUT_S = 180.0
FORCED_VSYNC = 0
MAX_PLAN_CONFIGS = 5000
DEFAULT_MINOR_BUNDLES = ("light", "medium", "heavy")

RESOLUTIONS = {
    "1280x720": 0,
    "1600x900": 1,
    "1920x1080": 2,
    "2560x1440": 3,
}
WINDOW_MODES = ("window", "borderless", "fullscreen")
QUALITY_VALUES = ("low", "medium", "high")
VISIBILITY_VALUES = ("off", "contrast", "presharp", "contrast_presharp")
OSD_MODES = ("readable", "realistic")

# Базовая настройка: значения пресета Performance (T-114) на preset-полях,
# независимые поля — 1920x1080 / window / vsync=0 (замеры всегда без VSync).
BASE_SETTINGS = {
    "internal_scale_pct": 25,
    "quality": "medium",
    "post_enabled": True,
    "post_optics": True,
    "post_vtx": False,
    "post_grade": True,
    "fx_agc": False,
    "fx_crt": False,
    "fx_vignette": False,
    "fx_dither": False,
    "fx_saturation": False,
    "fx_ca": False,
    "visibility_mode": "contrast_presharp",
    "visibility_contrast_strength": 1.5,
    "visibility_presharp_strength": 1.0,
    "osd": True,
    "hud": True,
    "osd_mode": "readable",
    "hud_scale_pct": 100,
    "osd_alpha_pct": 80,
    "camera_profile": 0,
    "resolution": "1920x1080",
    "window_mode": "window",
    "vsync": False,
}

SNAPSHOT_FIELDS = (
    "internal_scale_pct",
    "quality",
    "post_enabled",
    "post_optics",
    "post_vtx",
    "post_grade",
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
)

# Короткий лог runs_short.csv: только 23 значения настроек + fps + 4 ключевые
# метрики. Без vsync (всегда 0), команд, id, повторов, timestamp и статусов.
SHORT_SETTING_FIELDS = (
    "internal_scale_pct",
    "quality",
    "post_enabled",
    "post_optics",
    "post_vtx",
    "post_grade",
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
)
SHORT_METRIC_FIELDS = ("fps", "mean_ms", "p95_ms", "p99_ms", "max_ms")
SHORT_COLUMNS = SHORT_SETTING_FIELDS + SHORT_METRIC_FIELDS

POST_PASS_BITS = (
    ("post_optics", 1),
    ("post_vtx", 2),
    ("post_grade", 4),
)
POST_FX_BITS = (
    ("fx_agc", 1),
    ("fx_crt", 2),
    ("fx_vignette", 4),
    ("fx_dither", 8),
    ("fx_saturation", 16),
    ("fx_ca", 32),
)

# 10 самых важных настроек FPS (settings_graphics.json): каждая перебирается
# по значениям (2-3 значения). VSync принудительно 0 и в матрицу не входит.
DIMENSIONS = (
    {"name": "internal_scale_pct", "values": [25, 50, 125]},
    {"name": "quality", "values": ["low", "medium", "high"]},
    {"name": "resolution", "values": ["1280x720", "1920x1080", "2560x1440"]},
    {"name": "window_mode", "values": ["window", "borderless", "fullscreen"]},
    {"name": "post_enabled", "values": [True, False]},
    {"name": "post_optics", "values": [True, False]},
    {"name": "post_vtx", "values": [True, False]},
    {"name": "post_grade", "values": [True, False]},
    {"name": "visibility_mode", "values": ["off", "contrast", "contrast_presharp"]},
    {"name": "fx_crt", "values": [True, False]},
)
DIMENSION_NAMES = tuple(d["name"] for d in DIMENSIONS)
DEFAULT_DIMENSION_VALUES = {d["name"]: list(d["values"]) for d in DIMENSIONS}

# 13 наименее важных настроек: не перебираются поштучно, а задаются тремя
# предустановленными наборами (minor bundles) с разным влиянием на FPS.
MINOR_SETTING_NAMES = (
    "fx_agc",
    "fx_vignette",
    "fx_dither",
    "fx_saturation",
    "fx_ca",
    "visibility_contrast_strength",
    "visibility_presharp_strength",
    "osd",
    "hud",
    "osd_mode",
    "hud_scale_pct",
    "osd_alpha_pct",
    "camera_profile",
)

MINOR_BUNDLES = {
    "light": {
        "description": (
            "Минимальная нагрузка: все минорные эффекты выключены, visibility strength 0, "
            "OSD/HUD выключены, HUD 75%, alpha 0%, camera P1 (0)."
        ),
        "expected_fps_impact": (
            "Наибольший FPS среди наборов (наименьшая стоимость): нет минорных эффектов "
            "постобработки и полноэкранного UI/OSD (по D-40 отключение HUD/OSD экономит "
            "fill-rate 1080p, примерно до 5-8 мс на 9600 GT; на современных GPU меньше)."
        ),
        "values": {
            "fx_agc": False,
            "fx_vignette": False,
            "fx_dither": False,
            "fx_saturation": False,
            "fx_ca": False,
            "visibility_contrast_strength": 0.0,
            "visibility_presharp_strength": 0.0,
            "osd": False,
            "hud": False,
            "osd_mode": "realistic",
            "hud_scale_pct": 75,
            "osd_alpha_pct": 0,
            "camera_profile": 0,
        },
    },
    "medium": {
        "description": (
            "Базовый профиль Performance (T-114): минорные эффекты выключены, visibility "
            "contrast 1.5 / presharp 1.0, OSD/HUD включены (100%/80%, readable), camera P1 (0)."
        ),
        "expected_fps_impact": (
            "Среднее/нейтральное влияние, эталон Performance: OSD/HUD дают умеренную "
            "стоимость (~5-8 мс на 1080p по T-119/D-40), visibility prep при 25-40% — "
            "около +0.5-2.3 мс (RESEARCH-09 §13)."
        ),
        "values": {
            "fx_agc": False,
            "fx_vignette": False,
            "fx_dither": False,
            "fx_saturation": False,
            "fx_ca": False,
            "visibility_contrast_strength": 1.5,
            "visibility_presharp_strength": 1.0,
            "osd": True,
            "hud": True,
            "osd_mode": "readable",
            "hud_scale_pct": 100,
            "osd_alpha_pct": 80,
            "camera_profile": 0,
        },
    },
    "heavy": {
        "description": (
            "Максимальная нагрузка: включены все минорные эффекты (AGC/vignette/dither/"
            "saturation/CA), visibility 2.0/2.0, OSD/HUD включены (125%/100%), camera P5 (4)."
        ),
        "expected_fps_impact": (
            "Наименьший FPS среди наборов (наибольшая стоимость): CA/dither/saturation/AGC/"
            "vignette добавляют выборки и ALU в post_optics/post_vtx/post_grade, HUD 125% "
            "и alpha 100% увеличивают fill-rate UI/OSD; на 9600 GT 1080p ожидаемо несколько "
            "мс потери относительно medium (по T-115/T-116/T-118)."
        ),
        "values": {
            "fx_agc": True,
            "fx_vignette": True,
            "fx_dither": True,
            "fx_saturation": True,
            "fx_ca": True,
            "visibility_contrast_strength": 2.0,
            "visibility_presharp_strength": 2.0,
            "osd": True,
            "hud": True,
            "osd_mode": "readable",
            "hud_scale_pct": 125,
            "osd_alpha_pct": 100,
            "camera_profile": 4,
        },
    },
}
MINOR_BUNDLE_ORDER = tuple(MINOR_BUNDLES.keys())

BUILTIN_PLANS = {
    "default": {
        "plan_id": "default",
        "description": (
            "Компактный план: перебор всех значений 10 важных настроек FPS по одному "
            "(OAT/sweep от базового профиля: 1 базовый + 15 вариаций = 16 конфигураций) "
            "для каждого из 3 minor-наборов (light/medium/heavy): 16 x 3 = 48 конфигураций."
        ),
        "factorial": [],
        "sweep_rest": True,
        "bundles": list(DEFAULT_MINOR_BUNDLES),
    },
    "full": {
        "plan_id": "full",
        "description": (
            "Расширенный, но ограниченный план: полный фактор 4 ключевых измерений "
            "(internal_scale_pct x quality x window_mode x resolution = 81) + OAT-перебор "
            "остальных 6 важных настроек (7 вариаций) для каждого из 3 minor-наборов: "
            "(81 + 7) x 3 = 264 конфигурации."
        ),
        "factorial": ["internal_scale_pct", "quality", "window_mode", "resolution"],
        "sweep_rest": True,
        "bundles": list(DEFAULT_MINOR_BUNDLES),
    },
}

REQUIRED_DATA_REL = (
    "levels/race_ring/race_ring.mtlvl",
    "levels/bando/bando.mtlvl",
    "presets/drone_5_freestyle.json",
    "presets/drone_3_cinewhoop.json",
    "presets/input_profile_elrs.json",
)


# ------------------------------------------------------------------ timestamp

def timestamp_from_ms(ms: int) -> str:
    """UTC ISO-8601 с миллисекундами: YYYY-MM-DDTHH:MM:SS.mmmZ."""
    secs, rem = divmod(int(ms), 1000)
    dt = datetime.datetime.fromtimestamp(secs, tz=datetime.timezone.utc)
    return dt.strftime("%Y-%m-%dT%H:%M:%S.") + f"{rem % 1000:03d}Z"


def now_timestamp() -> tuple[str, int]:
    """Текущий UTC timestamp: (iso с .mmm, epoch_ms)."""
    ms = time.time_ns() // 1_000_000
    return timestamp_from_ms(ms), ms


def timestamp_regex() -> str:
    return r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z$"


# ------------------------------------------------------------------- settings

def _fmt_value(value) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, float):
        if value == int(value):
            return str(int(value))
        return ("%.3f" % value).rstrip("0").rstrip(".")
    return str(value)


def _value_eq(a, b) -> bool:
    if isinstance(a, bool) or isinstance(b, bool):
        return isinstance(a, bool) and isinstance(b, bool) and a == b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return float(a) == float(b)
    return a == b


def _canonical(obj) -> str:
    return json.dumps(obj, sort_keys=True, ensure_ascii=True, separators=(",", ":"))


def normalize_settings(overrides: dict | None = None) -> dict:
    """Полный снимок настроек: база + переопределения, vsync=false, порядок полей."""
    merged = dict(BASE_SETTINGS)
    if overrides:
        merged.update(overrides)
    merged["vsync"] = False
    validate_settings(merged)
    merged["resolution_idx"] = RESOLUTIONS[merged["resolution"]]
    out = {}
    for key in SNAPSHOT_FIELDS:
        out[key] = merged[key]
    return out


def validate_settings(settings: dict) -> None:
    """Проверка типов/диапазонов снимка; ValueError при ошибке."""
    if not isinstance(settings, dict):
        raise ValueError("settings must be a dict")
    for key in SNAPSHOT_FIELDS:
        if key not in settings:
            raise ValueError(f"missing setting: {key}")
    scale = settings["internal_scale_pct"]
    if isinstance(scale, bool) or not isinstance(scale, int) or not 25 <= scale <= 200:
        raise ValueError("internal_scale_pct must be int 25..200")
    if settings["quality"] not in QUALITY_VALUES:
        raise ValueError(f"bad quality: {settings['quality']!r}")
    for key in (
        "post_enabled",
        "post_optics",
        "post_vtx",
        "post_grade",
        "fx_agc",
        "fx_crt",
        "fx_vignette",
        "fx_dither",
        "fx_saturation",
        "fx_ca",
        "osd",
        "hud",
        "vsync",
    ):
        if not isinstance(settings[key], bool):
            raise ValueError(f"{key} must be bool")
    if settings["visibility_mode"] not in VISIBILITY_VALUES:
        raise ValueError(f"bad visibility_mode: {settings['visibility_mode']!r}")
    for key in ("visibility_contrast_strength", "visibility_presharp_strength"):
        val = settings[key]
        if isinstance(val, bool) or not isinstance(val, (int, float)) or not 0.0 <= float(val) <= 2.0:
            raise ValueError(f"{key} must be number 0..2")
        settings[key] = float(val)
    if settings["osd_mode"] not in OSD_MODES:
        raise ValueError(f"bad osd_mode: {settings['osd_mode']!r}")
    hud_scale = settings["hud_scale_pct"]
    if isinstance(hud_scale, bool) or not isinstance(hud_scale, int) or not 50 <= hud_scale <= 200:
        raise ValueError("hud_scale_pct must be int 50..200")
    osd_alpha = settings["osd_alpha_pct"]
    if isinstance(osd_alpha, bool) or not isinstance(osd_alpha, int) or not 0 <= osd_alpha <= 100:
        raise ValueError("osd_alpha_pct must be int 0..100")
    camera = settings["camera_profile"]
    if isinstance(camera, bool) or not isinstance(camera, int) or not 0 <= camera <= 4:
        raise ValueError("camera_profile must be int 0..4")
    if settings["resolution"] not in RESOLUTIONS:
        raise ValueError(f"bad resolution: {settings['resolution']!r}")
    if settings["window_mode"] not in WINDOW_MODES:
        raise ValueError(f"bad window_mode: {settings['window_mode']!r}")


def post_passes_mask(settings: dict) -> int:
    return sum(bit for key, bit in POST_PASS_BITS if settings[key])


def post_effects_mask(settings: dict) -> int:
    return sum(bit for key, bit in POST_FX_BITS if settings[key])


def settings_graphics_document(settings: dict) -> dict:
    """Полный документ settings_graphics.json схемы T-114 (format_version 1)."""
    s = normalize_settings(settings)
    return {
        "$schema": SETTINGS_SCHEMA,
        "format_version": 1,
        "preset": "custom",
        "base_preset": "performance",
        "settings": {
            "internal_scale_pct": int(s["internal_scale_pct"]),
            "quality": s["quality"],
            "post_enabled": bool(s["post_enabled"]),
            "post_optics": bool(s["post_optics"]),
            "post_vtx": bool(s["post_vtx"]),
            "post_grade": bool(s["post_grade"]),
            "fx_agc": bool(s["fx_agc"]),
            "fx_crt": bool(s["fx_crt"]),
            "fx_vignette": bool(s["fx_vignette"]),
            "fx_dither": bool(s["fx_dither"]),
            "fx_saturation": bool(s["fx_saturation"]),
            "fx_ca": bool(s["fx_ca"]),
            "visibility_mode": s["visibility_mode"],
            "visibility_contrast_strength": float(s["visibility_contrast_strength"]),
            "visibility_presharp_strength": float(s["visibility_presharp_strength"]),
            "osd": bool(s["osd"]),
            "hud": bool(s["hud"]),
            "osd_mode": s["osd_mode"],
            "hud_scale_pct": int(s["hud_scale_pct"]),
            "osd_alpha_pct": int(s["osd_alpha_pct"]),
            "camera_profile": int(s["camera_profile"]),
            "resolution": s["resolution"],
            "resolution_idx": RESOLUTIONS[s["resolution"]],
            "window_mode": s["window_mode"],
            "vsync": False,
        },
    }


def settings_graphics_text(settings: dict) -> str:
    return json.dumps(settings_graphics_document(settings), ensure_ascii=False, indent=2) + "\n"


def short_row(settings: dict, metrics: dict | None) -> dict:
    """Строка runs_short.csv: 23 настройки + fps + mean/p95/p99/max_ms."""
    m = metrics or {}
    row = {key: settings[key] for key in SHORT_SETTING_FIELDS}
    row["fps"] = m.get("fps_mean")
    row["mean_ms"] = m.get("mean_ms")
    row["p95_ms"] = m.get("p95_ms")
    row["p99_ms"] = m.get("p99_ms")
    row["max_ms"] = m.get("max_ms")
    return row


# ----------------------------------------------------------------------- plan

def apply_minor_bundle(settings: dict, bundle_name: str) -> dict:
    """Снимок с применённым minor-набором (13 минорных полей заменяются набором)."""
    if bundle_name not in MINOR_BUNDLES:
        raise ValueError(
            f"unknown minor bundle: {bundle_name!r} (available: {', '.join(MINOR_BUNDLE_ORDER)})"
        )
    merged = dict(settings)
    merged.update(MINOR_BUNDLES[bundle_name]["values"])
    return normalize_settings(merged)


def match_minor_bundle(settings: dict) -> str | None:
    """Имя minor-набора, которому точно соответствуют 13 минорных полей, или None."""
    for name in MINOR_BUNDLE_ORDER:
        values = MINOR_BUNDLES[name]["values"]
        if all(_value_eq(settings[key], val) for key, val in values.items()):
            return name
    return None


def _estimate_plan_configs(
    dim_values: dict, base: dict, factorial: list[str], sweep_rest: bool, bundles: list[str]
) -> int:
    fact_combos = 1
    for name in factorial:
        fact_combos *= max(1, len(dim_values[name]))
    sweep_extras = 0
    if sweep_rest:
        for dim in DIMENSION_NAMES:
            if dim in factorial:
                continue
            for val in dim_values[dim]:
                if not _value_eq(val, base[dim]):
                    sweep_extras += 1
    per_bundle = fact_combos + sweep_extras
    if factorial:
        per_bundle += 1
    return max(1, per_bundle) * max(1, len(bundles))


def _coverage_for(configs: list[dict], dim_values: dict) -> tuple[dict, list[str]]:
    coverage = {}
    missing = []
    for name in DIMENSION_NAMES:
        counts = {}
        for val in dim_values[name]:
            count = sum(1 for cfg in configs if _value_eq(cfg["settings"][name], val))
            counts[_fmt_value(val)] = count
            if count == 0:
                missing.append(f"{name}={_fmt_value(val)}")
        coverage[name] = counts
    return coverage, missing


def _bundle_counts_for(configs: list[dict], bundle_order: list[str]) -> tuple[dict, list[str]]:
    counts = {name: 0 for name in bundle_order}
    for cfg in configs:
        name = cfg.get("minor_bundle", "custom")
        counts[name] = counts.get(name, 0) + 1
    missing = [name for name in bundle_order if counts.get(name, 0) == 0]
    return counts, missing


def _plan_from_spec(spec: dict) -> dict:
    if not isinstance(spec, dict):
        raise ValueError("plan spec must be a JSON object")
    plan_id = str(spec.get("plan_id") or spec.get("name") or "custom")
    description = str(spec.get("description") or "")
    base_overrides = spec.get("base") or {}
    if not isinstance(base_overrides, dict):
        raise ValueError("plan.base must be an object")
    base = normalize_settings(base_overrides)

    dim_values = {name: list(vals) for name, vals in DEFAULT_DIMENSION_VALUES.items()}
    dim_overrides = spec.get("dimensions") or {}
    if not isinstance(dim_overrides, dict):
        raise ValueError("plan.dimensions must be an object")
    for name, vals in dim_overrides.items():
        if name in MINOR_SETTING_NAMES:
            raise ValueError(
                f"dimension {name!r} is a minor setting controlled by minor bundles "
                f"({', '.join(MINOR_BUNDLE_ORDER)}); use bundles instead"
            )
        if name not in DEFAULT_DIMENSION_VALUES:
            raise ValueError(f"unknown major dimension: {name}")
        if not isinstance(vals, list) or not vals:
            raise ValueError(f"dimension {name} must be a non-empty list")
        checked = []
        for val in vals:
            probe = dict(base)
            probe[name] = val
            validate_settings(probe)
            checked.append(probe[name])
        dim_values[name] = checked

    factorial = spec.get("factorial")
    if factorial is None:
        factorial = []
    if factorial == "all":
        factorial = list(DIMENSION_NAMES)
    if not isinstance(factorial, list):
        raise ValueError("plan.factorial must be a list of major dimension names or 'all'")
    for name in factorial:
        if name in MINOR_SETTING_NAMES:
            raise ValueError(
                f"factorial dimension {name!r} is a minor setting controlled by minor bundles"
            )
        if name not in dim_values:
            raise ValueError(f"unknown factorial dimension: {name}")

    sweep_rest = spec.get("sweep_rest", True)
    if not isinstance(sweep_rest, bool):
        raise ValueError("plan.sweep_rest must be bool")

    bundles_spec = spec.get("bundles")
    if bundles_spec is None:
        bundles = list(DEFAULT_MINOR_BUNDLES)
    elif bundles_spec == "all":
        bundles = list(DEFAULT_MINOR_BUNDLES)
    elif isinstance(bundles_spec, list) and bundles_spec:
        bundles = []
        for name in bundles_spec:
            if name not in MINOR_BUNDLES:
                raise ValueError(
                    f"unknown minor bundle: {name!r} (available: {', '.join(MINOR_BUNDLE_ORDER)})"
                )
            if name not in bundles:
                bundles.append(name)
    else:
        raise ValueError("plan.bundles must be a non-empty list of minor bundle names or 'all'")

    explicit = spec.get("configs")
    configs = []
    if explicit is not None:
        if not isinstance(explicit, list) or not explicit:
            raise ValueError("plan.configs must be a non-empty list")
        if len(explicit) > MAX_PLAN_CONFIGS:
            raise ValueError(
                f"plan too large: {len(explicit)} explicit configs > MAX_PLAN_CONFIGS "
                f"({MAX_PLAN_CONFIGS}); split the plan or reduce configs"
            )
        used_ids = set()
        for idx, item in enumerate(explicit, 1):
            if not isinstance(item, dict):
                raise ValueError("plan.configs item must be an object")
            if "settings" in item:
                raw_settings = item["settings"]
                cid = str(item.get("config_id") or f"C{idx:04d}")
                cname = str(item.get("config_name") or f"custom:{idx}")
            else:
                raw_settings = item
                cid = f"C{idx:04d}"
                cname = f"custom:{idx}"
            if not isinstance(raw_settings, dict):
                raise ValueError("plan.configs settings must be an object")
            bundle_name = item.get("minor_bundle")
            if bundle_name is not None and bundle_name not in MINOR_BUNDLES:
                raise ValueError(
                    f"unknown minor_bundle {bundle_name!r} in config {cid} "
                    f"(available: {', '.join(MINOR_BUNDLE_ORDER)}, custom)"
                )
            merged = dict(base)
            if bundle_name is not None:
                merged.update(MINOR_BUNDLES[bundle_name]["values"])
            merged.update(raw_settings)
            snap = normalize_settings(merged)
            if cid in used_ids:
                raise ValueError(f"duplicate config_id: {cid}")
            used_ids.add(cid)
            resolved_bundle = bundle_name or match_minor_bundle(snap) or "custom"
            configs.append(
                {
                    "config_id": cid,
                    "config_name": cname,
                    "minor_bundle": resolved_bundle,
                    "settings": snap,
                }
            )
        bundle_order = list(bundles)
        for cfg in configs:
            if cfg["minor_bundle"] not in bundle_order:
                bundle_order.append(cfg["minor_bundle"])
    else:
        estimate = _estimate_plan_configs(dim_values, base, factorial, sweep_rest, bundles)
        if estimate > MAX_PLAN_CONFIGS:
            raise ValueError(
                f"plan too large: estimated ~{estimate} configs > MAX_PLAN_CONFIGS "
                f"({MAX_PLAN_CONFIGS}); reduce factorial, use fewer bundles, disable "
                "sweep_rest or use explicit configs"
            )
        seen = {}

        def add_config(snap: dict, name: str, bundle_name: str) -> None:
            key = _canonical(snap)
            if key in seen:
                return
            cid = f"C{len(configs) + 1:04d}"
            seen[key] = cid
            configs.append(
                {
                    "config_id": cid,
                    "config_name": f"{name}@{bundle_name}",
                    "minor_bundle": bundle_name,
                    "settings": snap,
                }
            )

        for bundle_name in bundles:
            bundle_base = apply_minor_bundle(base, bundle_name)
            base_key = _canonical(bundle_base)
            add_config(bundle_base, "base", bundle_name)

            if factorial:
                for combo in itertools.product(*(dim_values[name] for name in factorial)):
                    snap = dict(bundle_base)
                    for name, val in zip(factorial, combo):
                        snap[name] = val
                    snap = normalize_settings(snap)
                    if _canonical(snap) == base_key:
                        continue
                    cname = "fact:" + "/".join(_fmt_value(val) for val in combo)
                    add_config(snap, cname, bundle_name)

            if sweep_rest:
                for dim in DIMENSION_NAMES:
                    if dim in factorial:
                        continue
                    for val in dim_values[dim]:
                        if _value_eq(val, bundle_base[dim]):
                            continue
                        snap = dict(bundle_base)
                        snap[dim] = val
                        snap = normalize_settings(snap)
                        cname = f"sweep:{dim}={_fmt_value(snap[dim])}"
                        add_config(snap, cname, bundle_name)
        bundle_order = list(bundles)

    if not configs:
        raise ValueError("plan produced no configs")
    if len(configs) > MAX_PLAN_CONFIGS:
        raise ValueError(
            f"plan too large: {len(configs)} configs > MAX_PLAN_CONFIGS ({MAX_PLAN_CONFIGS})"
        )

    coverage, missing = _coverage_for(configs, dim_values)
    bundle_counts, missing_bundles = _bundle_counts_for(configs, bundle_order)
    minor_bundles_doc = {
        name: {
            "description": MINOR_BUNDLES[name]["description"],
            "expected_fps_impact": MINOR_BUNDLES[name]["expected_fps_impact"],
            "values": dict(MINOR_BUNDLES[name]["values"]),
        }
        for name in bundle_order
        if name in MINOR_BUNDLES
    }

    return {
        "schema": PLAN_SCHEMA,
        "plan_id": plan_id,
        "plan_version": PLAN_VERSION,
        "description": description,
        "base_settings": base,
        "dimensions": {name: dim_values[name] for name in DIMENSION_NAMES},
        "major_dimension_names": list(DIMENSION_NAMES),
        "minor_setting_names": list(MINOR_SETTING_NAMES),
        "minor_bundle_order": bundle_order,
        "minor_bundles": minor_bundles_doc,
        "factorial": list(factorial),
        "sweep_rest": bool(sweep_rest),
        "max_configs": MAX_PLAN_CONFIGS,
        "config_count": len(configs),
        "coverage": coverage,
        "missing_coverage": missing,
        "minor_bundle_counts": bundle_counts,
        "missing_minor_bundles": missing_bundles,
        "configs": configs,
    }


def build_plan(plan_name: str = "default", plan_file: str | Path | None = None) -> dict:
    """Встроенный план (default/full) или пользовательский JSON-план."""
    if plan_file is not None:
        path = Path(plan_file)
        try:
            spec = json.loads(path.read_text(encoding="utf-8"))
        except OSError as exc:
            raise ValueError(f"cannot read plan file {path}: {exc}") from exc
        except json.JSONDecodeError as exc:
            raise ValueError(f"bad plan JSON {path}: {exc}") from exc
        return _plan_from_spec(spec)
    if plan_name not in BUILTIN_PLANS:
        raise ValueError(f"unknown plan: {plan_name}")
    return _plan_from_spec(dict(BUILTIN_PLANS[plan_name]))


def slice_plan(plan: dict, limit: int | None) -> dict:
    """Ограничение числа конфигураций (--limit); покрытие пересчитывается."""
    if limit is None:
        return plan
    if limit < 1:
        raise ValueError("--limit must be >= 1")
    configs = plan["configs"][:limit]
    dim_values = plan["dimensions"]
    coverage, missing = _coverage_for(configs, dim_values)
    bundle_counts, missing_bundles = _bundle_counts_for(
        configs, list(plan.get("minor_bundle_order", MINOR_BUNDLE_ORDER))
    )
    out = dict(plan)
    out["configs"] = configs
    out["config_count"] = len(configs)
    out["coverage"] = coverage
    out["missing_coverage"] = missing
    out["minor_bundle_counts"] = bundle_counts
    out["missing_minor_bundles"] = missing_bundles
    out["limited_to"] = limit
    return out


# --------------------------------------------------------- command and paths

def parse_resolution(res: str) -> tuple[int, int]:
    m = re.match(r"^(\d+)x(\d+)$", str(res))
    if not m:
        raise ValueError(f"bad resolution: {res!r}")
    return int(m.group(1)), int(m.group(2))


def _fmt_strength(value: float) -> str:
    return f"{float(value):.3f}"


def cli_overrides(config: dict, scenario: str, frames: int) -> dict:
    s = config["settings"]
    w, h = parse_resolution(s["resolution"])
    return {
        "scenario": scenario,
        "frames": int(frames),
        "vsync": FORCED_VSYNC,
        "width": w,
        "height": h,
        "window_mode": s["window_mode"],
        "internal_scale_pct": int(s["internal_scale_pct"]),
        "visibility": s["visibility_mode"],
        "visibility_contrast_strength": _fmt_strength(s["visibility_contrast_strength"]),
        "visibility_presharp_strength": _fmt_strength(s["visibility_presharp_strength"]),
    }


def build_run_command(
    exe: str | Path,
    data_dir: str | Path,
    work_dir: str | Path,
    config: dict,
    scenario: str,
    frames: int,
    extra_args: list[str] | None = None,
) -> list[str]:
    s = config["settings"]
    data = Path(data_dir)
    work = Path(work_dir)
    w, h = parse_resolution(s["resolution"])
    cmd = [
        str(Path(exe)),
        "--scenario",
        str(scenario),
        "--frames",
        str(int(frames)),
        "--vsync",
        str(FORCED_VSYNC),
        "--width",
        str(w),
        "--height",
        str(h),
        "--window-mode",
        str(s["window_mode"]),
        "--internal-scale",
        str(int(s["internal_scale_pct"])),
        "--visibility",
        str(s["visibility_mode"]),
        "--visibility-contrast-strength",
        _fmt_strength(s["visibility_contrast_strength"]),
        "--visibility-presharp-strength",
        _fmt_strength(s["visibility_presharp_strength"]),
        "--level",
        str(data / "levels" / "race_ring" / "race_ring.mtlvl"),
        "--preset",
        str(data / "presets" / "drone_5_freestyle.json"),
        "--settings",
        str(work / "settings_ui.json"),
        "--calibration",
        str(work / "settings_calibration.json"),
        "--hid-profile",
        str(data / "presets" / "input_profile_elrs.json"),
        "--hid-profile-out",
        str(work / "input_profile_custom.json"),
        "--profile",
    ]
    if extra_args:
        cmd.extend(str(a) for a in extra_args)
    return cmd


def validate_run_paths(exe: str | Path, data_dir: str | Path) -> tuple[list[str], list[str]]:
    """Проверка exe/данных; возвращает (errors, warnings)."""
    errors: list[str] = []
    warnings: list[str] = []
    exe_path = Path(exe)
    data = Path(data_dir)
    if not exe_path.is_file():
        errors.append(f"exe not found: {exe_path}")
    if not data.is_dir():
        errors.append(f"data dir not found: {data}")
    else:
        for rel in REQUIRED_DATA_REL:
            if not (data / rel).is_file():
                errors.append(f"missing data file: {data / rel}")
        if not (data / "assets" / "ui" / "manifest.json").is_file():
            warnings.append(
                "data/assets/ui/manifest.json not found (UI assets are read from the "
                "compile-time path of mt_app.exe)"
            )
    return errors, warnings


# --------------------------------------------------------------------- parser

_KV_RE = re.compile(r"(?:^|\s)([A-Za-z_][A-Za-z0-9_]*)=([^\s]*)")
_ERROR_RE = re.compile(r"error:\s*(MT-E-[A-Z0-9_-]+):\s*(.*)")


def parse_kv(text: str) -> dict:
    return {k: v for k, v in _KV_RE.findall(text)}


def _to_float(value) -> float | None:
    if value is None:
        return None
    try:
        out = float(value)
    except (TypeError, ValueError):
        return None
    if out != out or out in (float("inf"), float("-inf")):
        return None
    return out


def _to_int(value) -> int | None:
    if value is None:
        return None
    try:
        return int(str(value), 10)
    except (TypeError, ValueError):
        return None


def _fps_from_ms(ms: float | None) -> float | None:
    if ms is None or ms <= 0.0:
        return None
    return round(1000.0 / ms, 3)


def _round3(value: float | None) -> float | None:
    return None if value is None else round(value, 3)


def _first_error(*texts: str) -> tuple[str | None, str | None]:
    for text in texts:
        for line in (text or "").splitlines():
            m = _ERROR_RE.search(line.strip())
            if m:
                return m.group(1), m.group(2).strip()[:300]
    for text in texts:
        for line in (text or "").splitlines():
            s = line.strip()
            if s.lower().startswith("error:"):
                return None, s[:300]
    return None, None


def parse_mt_app_output(
    stdout: str,
    stderr: str,
    returncode: int | None = 0,
    timed_out: bool = False,
) -> dict:
    """Разбирает вывод реального mt_app: PROFILE, OK, WINDOW, GFX_GPU."""
    profile_kv = {}
    ok_kv = {}
    window_kv = {}
    for line in (stdout or "").splitlines():
        s = line.strip()
        if s.startswith("mt_app: PROFILE "):
            profile_kv = parse_kv(s[len("mt_app: PROFILE "):])
        elif s.startswith("mt_app: OK "):
            ok_kv = parse_kv(s[len("mt_app: OK "):])
        elif s.startswith("mt_app: WINDOW "):
            window_kv = parse_kv(s[len("mt_app: WINDOW "):])

    profile = {}
    if profile_kv:
        profile = {
            "frames": _to_int(profile_kv.get("frames")),
            "mean_ms": _round3(_to_float(profile_kv.get("mean_ms"))),
            "median_ms": _round3(_to_float(profile_kv.get("median_ms"))),
            "p95_ms": _round3(_to_float(profile_kv.get("p95_ms"))),
            "p99_ms": _round3(_to_float(profile_kv.get("p99_ms"))),
            "min_ms": _round3(_to_float(profile_kv.get("min_ms"))),
            "max_ms": _round3(_to_float(profile_kv.get("max_ms"))),
            "stalls_50ms": _to_int(profile_kv.get("stalls_50ms")),
            "stalls_100ms": _to_int(profile_kv.get("stalls_100ms")),
            "stalls_250ms": _to_int(profile_kv.get("stalls_250ms")),
            "window_mode": profile_kv.get("window_mode"),
            "internal_scale_pct": _to_int(profile_kv.get("internal_scale_pct")),
            "visibility": profile_kv.get("visibility"),
            "visibility_strength": _to_float(profile_kv.get("visibility_strength")),
        }

    ok = {}
    if ok_kv:
        ok = {
            "mode": ok_kv.get("mode"),
            "scenario": ok_kv.get("scenario"),
            "ui_screen": ok_kv.get("ui_screen"),
            "window_mode": ok_kv.get("window_mode"),
            "internal_scale_pct": _to_int(ok_kv.get("internal_scale_pct")),
            "visibility": ok_kv.get("visibility"),
            "visibility_strength": _to_float(ok_kv.get("visibility_strength")),
            "visibility_contrast_strength": _to_float(ok_kv.get("visibility_contrast_strength")),
            "visibility_presharp_strength": _to_float(ok_kv.get("visibility_presharp_strength")),
            "width": _to_int(ok_kv.get("width")),
            "height": _to_int(ok_kv.get("height")),
            "frames": _to_int(ok_kv.get("frames")),
            "vsync": _to_int(ok_kv.get("vsync")),
            "draw_calls": _to_int(ok_kv.get("draw_calls")),
            "triangles": _to_int(ok_kv.get("triangles")),
            "vram_kb": _to_int(ok_kv.get("vram_kb")),
            "asset_vram": _to_int(ok_kv.get("asset_vram")),
            "fps": _to_float(ok_kv.get("fps")),
            "frame_ms": _to_float(ok_kv.get("frame_ms")),
            "nan": _to_int(ok_kv.get("nan")),
            "respawns": _to_int(ok_kv.get("respawns")),
            "crashes": _to_int(ok_kv.get("crashes")),
            "flight_starts": _to_int(ok_kv.get("flight_starts")),
            "fc_armed": _to_int(ok_kv.get("fc_armed")),
            "gfx_quality": _to_int(ok_kv.get("gfx_quality")),
            "gfx_vsync": _to_int(ok_kv.get("gfx_vsync")),
            "gfx_hud": _to_int(ok_kv.get("gfx_hud")),
            "gfx_osd": _to_int(ok_kv.get("gfx_osd")),
            "gfx_osd_mode": _to_int(ok_kv.get("gfx_osd_mode")),
            "gfx_fps": _to_int(ok_kv.get("gfx_fps")),
            "gfx_window_mode": ok_kv.get("gfx_window_mode"),
            "gfx_res": ok_kv.get("gfx_res"),
            "gfx_preset": ok_kv.get("gfx_preset"),
            "gfx_base": ok_kv.get("gfx_base"),
            "gfx_custom": _to_int(ok_kv.get("gfx_custom")),
            "gfx_scale": _to_int(ok_kv.get("gfx_scale")),
            "gfx_post": _to_int(ok_kv.get("gfx_post")),
            "gfx_passes": _to_int(ok_kv.get("gfx_passes")),
            "gfx_effects": _to_int(ok_kv.get("gfx_effects")),
            "gfx_visibility": ok_kv.get("gfx_visibility"),
            "gfx_vis_contrast": _to_float(ok_kv.get("gfx_vis_contrast")),
            "gfx_vis_presharp": _to_float(ok_kv.get("gfx_vis_presharp")),
            "gfx_hud_scale": _to_int(ok_kv.get("gfx_hud_scale")),
            "gfx_osd_alpha": _to_int(ok_kv.get("gfx_osd_alpha")),
            "gfx_camera": _to_int(ok_kv.get("gfx_camera")),
        }

    error_tag, error = _first_error(stderr or "", stdout or "")
    if timed_out:
        status = "timeout"
        error = error or "timeout"
    elif returncode is None:
        status = "launch_error"
    elif returncode != 0:
        status = "nonzero_exit"
    elif not profile_kv:
        status = "no_profile"
    else:
        status = "ok"

    mean_ms = profile.get("mean_ms")
    median_ms = profile.get("median_ms")
    p95_ms = profile.get("p95_ms")
    p99_ms = profile.get("p99_ms")
    min_ms = profile.get("min_ms")
    max_ms = profile.get("max_ms")

    frames = profile.get("frames")
    if frames is None:
        frames = ok.get("frames")

    nan = ok.get("nan")
    crashes = ok.get("crashes")
    stalls_250 = profile.get("stalls_250ms")
    stable = bool(
        status == "ok"
        and (nan is None or nan == 0)
        and (crashes is None or crashes == 0)
        and (stalls_250 is None or stalls_250 == 0)
    )

    metrics = {
        "frames": frames,
        "profile_frames": profile.get("frames"),
        "mean_ms": mean_ms,
        "median_ms": median_ms,
        "p95_ms": p95_ms,
        "p99_ms": p99_ms,
        "min_ms": min_ms,
        "max_ms": max_ms,
        "fps_mean": _fps_from_ms(mean_ms),
        "fps_median": _fps_from_ms(median_ms),
        "fps_p95": _fps_from_ms(p95_ms),
        "fps_p99": _fps_from_ms(p99_ms),
        "fps_min": _fps_from_ms(max_ms),
        "fps_max": _fps_from_ms(min_ms),
        "ok_fps": ok.get("fps"),
        "ok_frame_ms": ok.get("frame_ms"),
        "draw_calls": ok.get("draw_calls"),
        "triangles": ok.get("triangles"),
        "vram_kb": ok.get("vram_kb"),
        "asset_vram": ok.get("asset_vram"),
        "width": ok.get("width"),
        "height": ok.get("height"),
        "window_requested": window_kv.get("requested"),
        "window_drawable": window_kv.get("drawable"),
        "stalls_50ms": profile.get("stalls_50ms"),
        "stalls_100ms": profile.get("stalls_100ms"),
        "stalls_250ms": profile.get("stalls_250ms"),
        "nan": nan,
        "respawns": ok.get("respawns"),
        "crashes": crashes,
        "flight_starts": ok.get("flight_starts"),
        "fc_armed": ok.get("fc_armed"),
        "stable": stable,
    }
    reported = dict(ok)
    return {
        "status": status,
        "error_tag": error_tag,
        "error": error,
        "metrics": metrics,
        "reported": reported,
        "profile": profile,
    }


# -------------------------------------------------------------------- metadata

def sha256_file(path: str | Path) -> str | None:
    try:
        h = hashlib.sha256()
        with open(path, "rb") as fh:
            for chunk in iter(lambda: fh.read(1 << 20), b""):
                h.update(chunk)
        return h.hexdigest()
    except OSError:
        return None


def _which(name: str) -> str | None:
    return shutil.which(name)


def _run_capture(cmd: list[str], timeout: float = 15.0) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        check=False,
    )


def _empty_probe(error: str | None = None) -> dict:
    return {
        "available": False,
        "method": "unavailable",
        "gpus": [],
        "cpus": [],
        "os": {},
        "computer": {},
        "monitors": [],
        "errors": [error] if error else [],
    }


def probe_windows_system(
    timeout: float = 15.0, run_cmd=None, platform_name: str | None = None, which=None
) -> dict:
    """Локальный опрос Windows (PowerShell CIM/WMI); при недоступности — пусто."""
    plat = sys.platform if platform_name is None else platform_name
    if plat != "win32":
        return _empty_probe("not Windows")
    if os.environ.get("MT_GFX_BENCH_NO_PROBE") == "1":
        return _empty_probe("probe disabled")
    finder = which or _which
    ps = finder("powershell.exe") or finder("powershell")
    if not ps:
        return _empty_probe("powershell not found")
    script = (
        "$ErrorActionPreference='SilentlyContinue';"
        "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8;"
        "$gpus=@(Get-CimInstance Win32_VideoController | "
        "Select-Object Name,DriverVersion,AdapterRAM,VideoProcessor,"
        "CurrentHorizontalResolution,CurrentVerticalResolution,CurrentRefreshRate);"
        "$cpus=@(Get-CimInstance Win32_Processor | "
        "Select-Object Name,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed);"
        "$os=Get-CimInstance Win32_OperatingSystem | "
        "Select-Object Caption,Version,BuildNumber,OSArchitecture;"
        "$cs=Get-CimInstance Win32_ComputerSystem | "
        "Select-Object TotalPhysicalMemory,Model,Manufacturer;"
        "$mons=@(Get-CimInstance Win32_DesktopMonitor | "
        "Select-Object Name,ScreenWidth,ScreenHeight);"
        "@{gpus=$gpus;cpus=$cpus;os=$os;computer=$cs;monitors=$mons} | "
        "ConvertTo-Json -Depth 5 -Compress"
    )
    runner = run_cmd or _run_capture
    try:
        res = runner(
            [ps, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", script],
            timeout,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        return _empty_probe(f"probe failed: {exc}")
    if res.returncode != 0:
        return _empty_probe(f"probe rc={res.returncode}: {(res.stderr or '').strip()[:200]}")
    text = (res.stdout or "").strip()
    if not text:
        return _empty_probe("empty probe output")
    try:
        data = json.loads(text)
    except json.JSONDecodeError as exc:
        return _empty_probe(f"probe bad JSON: {exc}")

    def as_list(value) -> list:
        if value is None:
            return []
        if isinstance(value, list):
            return value
        return [value]

    def as_dict(value) -> dict:
        return value if isinstance(value, dict) else {}

    return {
        "available": True,
        "method": "powershell-cim",
        "gpus": [g for g in as_list(data.get("gpus")) if isinstance(g, dict)],
        "cpus": [c for c in as_list(data.get("cpus")) if isinstance(c, dict)],
        "os": as_dict(data.get("os")),
        "computer": as_dict(data.get("computer")),
        "monitors": [m for m in as_list(data.get("monitors")) if isinstance(m, dict)],
        "errors": [],
    }


def git_info(repo_root: str | Path, timeout: float = 8.0, run_cmd=None) -> dict:
    repo = Path(repo_root)
    git = _which("git")
    out = {
        "available": False,
        "commit": "unknown",
        "short": "unknown",
        "branch": "unknown",
        "dirty": None,
    }
    if not git or not (repo / ".git").exists():
        return out
    runner = run_cmd or _run_capture
    try:
        r = runner([git, "-C", str(repo), "rev-parse", "HEAD"], timeout)
        if r.returncode != 0:
            return out
        commit = (r.stdout or "").strip()
        if not commit:
            return out
        out["commit"] = commit
        out["short"] = commit[:12]
        out["available"] = True
        rb = runner([git, "-C", str(repo), "rev-parse", "--abbrev-ref", "HEAD"], timeout)
        if rb.returncode == 0:
            out["branch"] = (rb.stdout or "").strip() or "unknown"
        rs = runner([git, "-C", str(repo), "status", "--porcelain"], timeout)
        if rs.returncode == 0:
            out["dirty"] = bool((rs.stdout or "").strip())
    except (OSError, subprocess.TimeoutExpired):
        return out
    return out


def _num(value):
    if value is None:
        return None
    if isinstance(value, bool):
        return int(value)
    if isinstance(value, (int, float)):
        return int(value) if float(value).is_integer() else value
    try:
        return int(str(value))
    except ValueError:
        return value


def collect_metadata(
    exe_path: str | Path,
    repo_root: str | Path,
    probe: bool = True,
    build_version: str | None = None,
    commit: str | None = None,
    probe_timeout: float = 15.0,
    run_cmd=None,
) -> dict:
    """Заголовок сессии: метаинформация о ПК/сборке ОДИН раз (best-effort)."""
    ts, epoch_ms = now_timestamp()
    probe_data = (
        probe_windows_system(probe_timeout, run_cmd=run_cmd) if probe else _empty_probe("disabled")
    )
    git = git_info(repo_root, run_cmd=run_cmd)
    exe = Path(exe_path)
    exe_sha = sha256_file(exe)
    exe_size = exe.stat().st_size if exe.is_file() else None

    gpus = []
    for g in probe_data.get("gpus", []):
        gpus.append(
            {
                "name": g.get("Name") or "unknown",
                "driver_version": g.get("DriverVersion") or "unknown",
                "adapter_ram_bytes": _num(g.get("AdapterRAM")),
                "video_processor": g.get("VideoProcessor") or "unknown",
                "current_width": _num(g.get("CurrentHorizontalResolution")),
                "current_height": _num(g.get("CurrentVerticalResolution")),
                "current_refresh_hz": _num(g.get("CurrentRefreshRate")),
            }
        )
    if not gpus:
        gpus = [
            {
                "name": "unknown",
                "driver_version": "unknown",
                "adapter_ram_bytes": None,
                "video_processor": "unknown",
                "current_width": None,
                "current_height": None,
                "current_refresh_hz": None,
            }
        ]

    cpus = []
    for c in probe_data.get("cpus", []):
        cpus.append(
            {
                "name": c.get("Name") or "unknown",
                "cores": _num(c.get("NumberOfCores")),
                "logical_processors": _num(c.get("NumberOfLogicalProcessors")) or os.cpu_count(),
                "max_clock_mhz": _num(c.get("MaxClockSpeed")),
            }
        )
    if not cpus:
        cpus = [
            {
                "name": platform.processor() or os.environ.get("PROCESSOR_IDENTIFIER") or "unknown",
                "cores": None,
                "logical_processors": os.cpu_count(),
                "max_clock_mhz": None,
            }
        ]

    os_probe = probe_data.get("os", {})
    os_info = {
        "name": os_probe.get("Caption") or platform.system() or "unknown",
        "version": os_probe.get("Version") or platform.release() or "unknown",
        "build": (
            str(os_probe.get("BuildNumber"))
            if os_probe.get("BuildNumber") is not None
            else platform.version() or "unknown"
        ),
        "architecture": os_probe.get("OSArchitecture") or platform.machine() or "unknown",
        "platform": sys.platform,
    }
    computer = probe_data.get("computer", {})
    ram = _num(computer.get("TotalPhysicalMemory"))

    monitors = []
    for m in probe_data.get("monitors", []):
        monitors.append(
            {
                "name": m.get("Name") or "unknown",
                "width": _num(m.get("ScreenWidth")),
                "height": _num(m.get("ScreenHeight")),
            }
        )
    primary = next((g for g in gpus if g.get("current_width")), gpus[0])
    display = {
        "width": primary.get("current_width"),
        "height": primary.get("current_height"),
        "refresh_hz": primary.get("current_refresh_hz"),
        "monitors": monitors,
    }

    build = {
        "version": build_version or "unknown",
        "git_commit": commit or git.get("commit", "unknown"),
        "git_short": (commit[:12] if commit else git.get("short", "unknown")),
        "git_branch": git.get("branch", "unknown") if not commit else None,
        "git_dirty": git.get("dirty") if not commit else None,
        "exe_path": str(exe),
        "exe_sha256": exe_sha,
        "exe_size_bytes": exe_size,
    }

    hostname = os.environ.get("COMPUTERNAME") or os.environ.get("HOSTNAME") or "unknown"
    tz = datetime.datetime.now().astimezone().utcoffset()
    header = {
        "record": "header",
        "schema": HEADER_SCHEMA,
        "timestamp_iso": ts,
        "epoch_ms": epoch_ms,
        "tool": {
            "name": TOOL_NAME,
            "version": TOOL_VERSION,
            "python": platform.python_version(),
            "python_implementation": platform.python_implementation(),
        },
        "host": {
            "hostname": hostname,
            "platform": sys.platform,
            "platform_release": platform.release(),
            "timezone_offset": str(tz) if tz is not None else "unknown",
            "cwd": os.getcwd(),
        },
        "os": os_info,
        "cpu": {
            "model": cpus[0].get("name", "unknown"),
            "cores": cpus[0].get("cores"),
            "logical_processors": cpus[0].get("logical_processors"),
            "max_clock_mhz": cpus[0].get("max_clock_mhz"),
            "cpus": cpus,
        },
        "ram_bytes": ram,
        "gpus": gpus,
        "display": display,
        "build": build,
        "probe": {
            "available": bool(probe_data.get("available")),
            "method": probe_data.get("method", "unavailable"),
            "errors": list(probe_data.get("errors", [])),
        },
    }
    return header
