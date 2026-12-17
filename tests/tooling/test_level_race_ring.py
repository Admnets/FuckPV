#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_level_race_ring.py - T-040 acceptance test for level `race_ring`.

Covers schema 1.1 / level.json content, 16 texture + 22 mesh gen specs,
pipeline output (gen-texture/gen-mesh -> bake-lightmaps -> compile
--lightmap-dir), byte equality with the committed race_ring.mtlvl and
golden.json, budgets from `mtool info --json`, validator 0 errors,
check-source, C loader --check, preview --renderer map PNG smoke, track
route/layout_plan consistency, gate frame colliders with a free opening
(V-09 / passage sampling), gate mesh contracts and D-35 world-space statics.

T-046 modes:
* ``--mode fast`` (default CTest test `level_race_ring_test`): one pipeline
  run in a fresh temp directory + all golden/budget/validate checks.
* ``--mode full`` (label `slow`, CTest test `level_race_ring_test_slow`, run via
  ``ctest -L slow``): two fresh pipeline runs + byte-for-byte determinism
  checks between run1 and run2 (assets, bake, .mtbs, .mtlvl).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from mtgen_cache import ensure_textures

checks = 0
fails = 0


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args, cwd=None):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        cwd=cwd, env=env, capture_output=True, text=True,
        encoding="utf-8", errors="replace")


def run_exe(exe: Path, args):
    return subprocess.run([str(exe)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def parse_mtlvl_sections(data: bytes):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt,
                    "elem_size": esz}
    return out


def qnorm(q):
    n = math.sqrt(sum(x * x for x in q))
    return [x / n for x in q]


def qconj(q):
    return [-q[0], -q[1], -q[2], q[3]]


def qrot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    ix = w * vx + y * vz - z * vy
    iy = w * vy + z * vx - x * vz
    iz = w * vz + x * vy - y * vx
    iw = -x * vx - y * vy - z * vz
    rx = ix * w + iw * (-x) + iy * (-z) - iz * (-y)
    ry = iy * w + iw * (-y) + iz * (-x) - ix * (-z)
    rz = iz * w + iw * (-z) + ix * (-y) - iy * (-x)
    return [rx, ry, rz]


def point_in_collider(pt, col, eps=1e-6):
    tr = col.get("transform") or {}
    pos = tr.get("position") or [0.0, 0.0, 0.0]
    q = tr.get("rotation") or [0.0, 0.0, 0.0, 1.0]
    he = col.get("half_extents") or [0.0, 0.0, 0.0]
    local = qrot(qconj(qnorm(q)), [pt[i] - pos[i] for i in range(3)])
    return all(abs(local[i]) <= abs(he[i]) + eps for i in range(3))


def build_once(root: Path, mtool: Path, mtbake: Path, level_path: Path,
               tex_specs, mesh_specs, use_cache=True):
    assets = root / "assets"
    props = root / "props"
    reports = root / "reports"
    assets.mkdir(parents=True, exist_ok=True)
    props.mkdir(parents=True, exist_ok=True)
    reports.mkdir(parents=True, exist_ok=True)
    # T-046: generate one texture per subprocess in parallel (the generators
    # are pure-Python CPU-bound; the GIL makes threads within one process
    # useless, subprocesses give a ~3-4x wall-clock win on 4 cores while the
    # emitted .mttex bytes are identical because each spec is deterministic).
    # T-049: fast mode may reuse a content-addressed cache entry (keyed by
    # generator sources + spec bytes, verified by SHA-256); `full` mode
    # passes use_cache=False to keep the fresh double-run determinism check.
    if tex_specs:
        tex_results = ensure_textures(mtool, tex_specs, assets,
                                      use_cache=use_cache)
        for spec, ok, detail in tex_results:
            check(ok,
                  f"gen-texture exit 0 {spec.name} (root={root.name}): "
                  f"{detail}")
    r = run_tool(mtool, ["gen-mesh"] + [str(p) for p in mesh_specs] +
                 ["--asset-dir", str(assets),
                  "--report", str(reports / "meshes.json"), "--force"])
    check(r.returncode == 0, f"gen-mesh exit 0 (root={root.name}): {r.stderr[:300]}")
    bake_dir = root / "bake"
    r = run_tool(mtool, ["bake-lightmaps", "--level", str(level_path),
                         "--asset-dir", str(assets), "--props-dir", str(props),
                         "--out", str(bake_dir), "--mtbake", str(mtbake)])
    check(r.returncode == 0 and "bake-lightmaps: OK" in r.stdout,
          f"bake-lightmaps OK (root={root.name}): {r.stderr[:300]}")
    mtlvl = root / "race_ring.mtlvl"
    r = run_tool(mtool, ["compile", str(level_path), "-o", str(mtlvl),
                         "--asset-dir", str(assets), "--props-dir", str(props),
                         "--lightmap-dir", str(bake_dir), "--force"])
    check(r.returncode == 0 and "compile: OK" in r.stdout,
          f"compile OK (root={root.name}): {r.stderr[:300]}")
    return assets, props, bake_dir, mtlvl


def main() -> int:
    here = Path(__file__).resolve()
    repo_default = here.parents[2]
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", default=str(repo_default / "tools" / "mtool.py"))
    ap.add_argument("--mtbake", default=None)
    ap.add_argument("--level-dir", default=str(repo_default / "levels" / "race_ring"))
    ap.add_argument("--layout-plan", default=str(
        repo_default / "docs" / "current_research" / "02_level_race_ring" / "layout_plan.json"))
    ap.add_argument("--golden", default=None)
    ap.add_argument("--c-checker", default=None)
    ap.add_argument("--workdir", default=None)
    ap.add_argument("--mode", choices=("fast", "full"), default="full",
                    help="fast: one pipeline run + golden/budget/validate "
                         "checks; full: two fresh runs + determinism checks")
    args = ap.parse_args()
    full = args.mode == "full"

    mtool = Path(args.mtool).resolve()
    level_dir = Path(args.level_dir).resolve()
    level_path = level_dir / "level.json"
    golden_path = Path(args.golden).resolve() if args.golden else level_dir / "golden.json"
    layout_path = Path(args.layout_plan).resolve()
    c_checker = Path(args.c_checker).resolve() if args.c_checker else None

    mtbake = None
    if args.mtbake:
        mtbake = Path(args.mtbake).resolve()
    else:
        env_b = os.environ.get("MTBAKE")
        if env_b and Path(env_b).is_file():
            mtbake = Path(env_b).resolve()
        else:
            which = shutil.which("mtbake") or shutil.which("mtbake.exe")
            if which:
                mtbake = Path(which).resolve()
    check(mtbake is not None and mtbake.is_file(),
          f"mtbake executable available ({mtbake})")
    if mtbake is None or not mtbake.is_file():
        print(f"checks={checks} fails={fails}")
        return 1

    if args.workdir:
        root = Path(args.workdir).resolve()
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True, exist_ok=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="level_race_ring_test_"))

    try:
        # ------------------------------------------------------------ files
        level = json.loads(level_path.read_text(encoding="utf-8"))
        golden = json.loads(golden_path.read_text(encoding="utf-8"))
        layout = json.loads(layout_path.read_text(encoding="utf-8"))
        tex_specs = sorted((level_dir / "gen").glob("*.tex.gen.json"))
        mesh_specs = sorted((level_dir / "gen").glob("*.mesh.gen.json"))
        check(len(tex_specs) == 16, f"16 texture specs (got {len(tex_specs)})")
        check(len(mesh_specs) == 22, f"22 mesh specs (got {len(mesh_specs)})")

        # ------------------------------------------------------- level.json
        check(level.get("format_version") == "1.1", "format_version 1.1")
        meta = level.get("meta") or {}
        check(meta.get("id") == "race_ring", "meta.id race_ring")
        check(meta.get("mode") == "freestyle", "meta.mode freestyle")
        check(meta.get("license") == "CC0-1.0", "meta.license CC0-1.0")
        check(meta.get("class") == "5inch_freestyle", "meta.class 5inch_freestyle")
        check(meta.get("created") == "2026-12-16"
              and meta.get("modified") == "2026-12-16", "meta dates")
        tags = meta.get("tags") or []
        check(all(t in tags for t in ("freeflight", "race_ring", "outdoor",
                                      "track_elements")), f"meta.tags {tags}")
        build = meta.get("build") or {}
        check(build.get("detail_props") is False
              and build.get("merge_static_props") is False,
              "meta.build detail_props/merge_static_props false")
        pc = meta.get("preview_camera") or {}
        check(pc.get("position") == [28.0, 18.0, 72.0]
              and pc.get("yaw_deg") == 35.0 and pc.get("pitch_deg") == -20.0,
              "meta.preview_camera from report")

        world = level.get("world") or {}
        check(world.get("bounds") == {"min": [-96.0, -4.0, -96.0],
                                      "max": [96.0, 50.0, 96.0]},
              f"world.bounds 192x192x54 (got {world.get('bounds')})")
        check(world.get("geometry_mode") == "grid", "world.geometry_mode grid")
        grid = world.get("grid") or {}
        check(grid.get("cell_size_m") == 32.0, "grid cell_size_m 32")
        sky = world.get("sky") or {}
        check(sky.get("kind") == "gradient"
              and sky.get("zenith_color") == [0.12, 0.22, 0.42]
              and sky.get("horizon_color") == [0.68, 0.6, 0.5]
              and sky.get("ground_color") == [0.22, 0.19, 0.15],
              "sky colors/kind from report")
        sun = sky.get("sun") or {}
        check(sun.get("direction") == [-0.42, 0.72, 0.55]
              and sun.get("intensity") == 2.0, "sun from report")
        fog = world.get("fog") or {}
        check(fog.get("mode") == "linear" and fog.get("start_m") == 70.0
              and fog.get("end_m") == 180.0
              and fog.get("color") == [0.62, 0.57, 0.5], "fog from report")
        ambient = world.get("ambient") or {}
        check(ambient.get("color") == [0.24, 0.26, 0.3]
              and ambient.get("intensity") == 1.0, "ambient from report")
        lm = world.get("lightmap") or {}
        check(lm.get("page_size") == 512 and lm.get("format") == "rgb565"
              and lm.get("max_pages") == 8
              and lm.get("default_luxels_per_meter") == 6.0
              and lm.get("overbright_scale") == 2.0 and lm.get("bounce") == 1,
              f"lightmap config from report: {lm}")
        dp = world.get("detail_props") or {}
        check(dp.get("enabled") is False, "world.detail_props.enabled false")
        check(world.get("wind_volumes") == [], "world.wind_volumes empty")
        oob = world.get("out_of_bounds") or {}
        check(oob.get("enabled") is True and oob.get("hard_wall") is True
              and oob.get("warning_distance_m") == 8.0
              and oob.get("warning_message_key") == "oob.return_to_bounds"
              and 5.0 <= float(oob.get("respawn_after_s", 0)) <= 10.0
              and oob.get("respawn_point") == "sp_respawn",
              f"world.out_of_bounds: {oob}")
        check(level.get("gates") == [] and level.get("checkpoints") == []
              and level.get("race") == {} and level.get("triggers") == []
              and level.get("audio_emitters") == [],
              "gates/checkpoints/race/triggers/audio empty")
        check("nav" not in level or not level.get("nav"),
              "nav not set/empty")

        static = level.get("static_geometry") or []
        props = level.get("props") or []
        props_by_id = {p["id"]: p for p in props}
        check(len(static) == 2 and len(props) == 75,
              f"visible objects: {len(static)} static + {len(props)} props")
        check(len(static) + len(props) <= 200,
              "visible SURF+PROP <= 200 convention")
        dynamic_props = [p for p in props if p.get("static") is False]
        check(len(dynamic_props) == 6, f"6 dynamic props (got {len(dynamic_props)})")
        check(all(p.get("animation", {}).get("kind") == "flag"
                  for p in dynamic_props), "dynamic props are flags")

        # static geometry D-35: world-space identity transforms, planar bake
        sg_by_id = {s["id"]: s for s in static}
        check(set(sg_by_id) == {"sg_terrain", "sg_start_pad"},
              f"static_geometry ids: {sorted(sg_by_id)}")
        for sid, sg in sg_by_id.items():
            tr = sg.get("transform") or {}
            check(tr.get("position") == [0.0, 0.0, 0.0]
                  and "rotation" not in tr and "scale" not in tr,
                  f"{sid} world-space identity transform (D-35)")
        terr = sg_by_id["sg_terrain"]
        check(terr.get("lightmap", {}).get("mode") == "bake"
              and terr.get("lightmap", {}).get("luxels_per_meter") == 2.5,
              "sg_terrain lightmap bake 2.5 lpm")
        check(terr["material"].get("variant") == "lightmap"
              and terr["material"].get("diffuse") == "tex://shared/terrain_atlas.mttex"
              and terr["material"].get("detail") == "tex://shared/detail_noise.mttex",
              "sg_terrain diffuse/detail material binding")
        pad = sg_by_id["sg_start_pad"]
        check(pad.get("lightmap", {}).get("mode") == "flat"
              and pad["material"].get("diffuse") == "tex://shared/asphalt_worn.mttex",
              "sg_start_pad flat + asphalt_worn")
        check(terr["mesh"].endswith("/terrain.mtmesh")
              and pad["mesh"].endswith("/start_pad.mtmesh"),
              "world-space terrain/start_pad meshes")

        # every material has a diffuse texture that is generated by a spec
        tex_asset_ids = set()
        for sp in tex_specs:
            doc = json.loads(sp.read_text(encoding="utf-8"))
            tid = doc.get("id")
            if tid:
                tex_asset_ids.add("tex://" + tid + ".mttex")
        check(len(tex_asset_ids) == 16, f"16 texture asset ids ({len(tex_asset_ids)})")
        mat_refs = []
        for item in static + props:
            m = item.get("material") or {}
            mat_refs.append(m)
        diffs = {m.get("diffuse") for m in mat_refs}
        details = {m.get("detail") for m in mat_refs if m.get("detail")}
        tex_bound = diffs | details
        check(all(isinstance(d, str) and d.startswith("tex://")
                  and d.endswith(".mttex") for d in diffs),
              "all material_ref.diffuse are tex://*.mttex")
        check(tex_bound <= tex_asset_ids,
              f"material textures generated: missing {tex_bound - tex_asset_ids}")
        check(len(tex_bound) == 16,
              f"all 16 textures bound by materials diffuse/detail (got {len(tex_bound)})")
        check("tex://shared/detail_noise.mttex" in details,
              "detail_noise bound as material_ref.detail")

        # expected texture spec types/sizes/formats from report 02
        expected_tex = {
            "shared/terrain_atlas": ("terrain_atlas", 512, 512, "dxt1"),
            "shared/asphalt_worn": ("asphalt_worn", 512, 512, "dxt1"),
            "shared/concrete_wall": ("concrete_wall", 512, 512, "dxt1"),
            "shared/corrugated_metal": ("corrugated_metal", 512, 512, "dxt1"),
            "shared/metal_painted": ("metal_painted", 256, 256, "dxt1"),
            "shared/metal_galvanized": ("metal_galvanized", 256, 256, "dxt1"),
            "shared/wood_planks": ("wood_planks", 256, 256, "dxt1"),
            "shared/hazard_stripes": ("hazard_stripes", 256, 256, "dxt1"),
            "shared/checker_start": ("checker_start", 512, 512, "dxt1"),
            "shared/flag_cloth_red": ("flag_cloth_red", 256, 256, "dxt1"),
            "shared/banner_start": ("banner_start", 512, 128, "rgba8"),
            "shared/sign_ring": ("sign_ring", 512, 128, "rgba8"),
            "shared/gate_numbers": ("gate_numbers_atlas", 512, 256, "rgba8"),
            "shared/chevron_arrow": ("chevron_arrow", 256, 256, "rgba8"),
            "shared/foliage_atlas": ("foliage_atlas", 512, 512, "dxt1"),
            "shared/detail_noise": ("detail_noise", 256, 256, "r8"),
        }
        for sp in tex_specs:
            doc = json.loads(sp.read_text(encoding="utf-8"))
            tid = doc.get("id")
            if tid in expected_tex:
                typ, w, h, fmt = expected_tex[tid]
                check(doc.get("type") == typ and doc.get("w") == w
                      and doc.get("h") == h and doc.get("format") == fmt,
                      f"tex spec {tid} type/size/format")
        check(all(("shared/" + k.split("/", 1)[1]) in
                  {json.loads(sp.read_text(encoding="utf-8")).get("id")
                   for sp in tex_specs} for k in expected_tex),
              "all 16 expected texture specs present")
        check(all(isinstance(doc.get("seed"), int)
                  for doc in (json.loads(sp.read_text(encoding="utf-8"))
                              for sp in tex_specs + mesh_specs)),
              "all gen specs have explicit integer seed")

        # gates / track / spawns from layout_plan
        lp_gates = layout.get("route_gates_as_props") or []
        check(len(lp_gates) == 6, "layout_plan has 6 gate props")
        gate_props = []
        for g in lp_gates:
            pid = g["prop_id"]
            p = props_by_id.get(pid)
            check(p is not None, f"gate prop {pid} exists")
            if p is None:
                continue
            gate_props.append((g, p))
            check(p["transform"]["position"] == g["position"],
                  f"{pid} position matches layout_plan")
            check(p["transform"].get("rotation") == g["rotation"],
                  f"{pid} rotation matches layout_plan")
            check(p["material"].get("id") == "mat://shared/metal_galvanized",
                  f"{pid} galvanized material")
        track = level.get("track") or {}
        check(track.get("id") == "race_ring_loop"
              and track.get("kind") == "loop"
              and track.get("closed") is True
              and track.get("track_version") == "1.0",
              "track layer loop metadata")
        nodes = (track.get("route") or {}).get("nodes") or []
        lp_nodes = (layout.get("track", {}).get("route", {}).get("nodes") or [])
        check(len(nodes) == 6 and len(lp_nodes) == 6, "6 track route nodes")
        for i, (nd, ln) in enumerate(zip(nodes, lp_nodes)):
            check(nd.get("id") == ln["id"] and nd.get("kind") == "gate"
                  and nd.get("prop") == ln["prop"]
                  and nd.get("position") == ln["position"]
                  and nd.get("pass_direction") == ln["pass_direction"]
                  and nd.get("radius_m") == ln["radius_m"],
                  f"track node {i} matches layout_plan")
            check(nd.get("prop") in props_by_id,
                  f"track node {i} prop references props[]")
            pv = nd.get("pass_direction") or [0, 0, 0]
            norm = math.sqrt(sum(x * x for x in pv))
            check(0.999 <= norm <= 1.001, f"node {i} pass_direction unit")
            check(abs(i - 0) > 0 or nd.get("tags") == ["start"],
                  "wp_00 has start tag")
        # track/level has no future mechanics keys
        mech = {"laps", "time_limit_s", "timer", "score", "points",
                "leaderboard", "penalties", "penalty", "required_order",
                "require_gate_order", "countdown_s", "records", "best_time",
                "ranking", "finish", "checkpoints", "checkpoint", "order"}
        def walk_keys(node):
            if isinstance(node, dict):
                for k, v in node.items():
                    if k in mech:
                        return [k]
                    r = walk_keys(v)
                    if r:
                        return r
            elif isinstance(node, list):
                for v in node:
                    r = walk_keys(v)
                    if r:
                        return r
            return []
        check(not walk_keys(track), "track has no mechanics keys")
        # loop geometry: 6 gate -> 289.5 m, chords 44..57 m, turns <= 90 deg
        pts = [n["position"] for n in nodes]
        chords = []
        total = 0.0
        for i in range(len(pts)):
            a, b = pts[i], pts[(i + 1) % len(pts)]
            d = math.sqrt(sum((b[k] - a[k]) ** 2 for k in range(3)))
            chords.append(d)
            total += d
        check(43.0 <= min(chords) and max(chords) <= 57.0,
              f"chords 44..57 m ({[round(c, 2) for c in chords]})")
        check(abs(total - 289.5) < 1.0,
              f"loop length ~289.5 m (got {total:.2f})")
        max_turn = 0.0
        for i in range(len(pts)):
            pa, pb, pc = pts[(i - 1) % 6], pts[i], pts[(i + 1) % 6]
            v1 = [pb[k] - pa[k] for k in range(3)]
            v2 = [pc[k] - pb[k] for k in range(3)]
            n1 = math.sqrt(sum(x * x for x in v1))
            n2 = math.sqrt(sum(x * x for x in v2))
            dot = sum(v1[k] * v2[k] for k in range(3)) / (n1 * n2)
            ang = math.degrees(math.acos(max(-1.0, min(1.0, dot))))
            max_turn = max(max_turn, ang)
        check(max_turn <= 90.0, f"gate turns <= 90 deg (max {max_turn:.1f})")

        spawns = level.get("spawn_points") or []
        check(len(spawns) == 2 and spawns[0]["id"] == "sp_free_start"
              and spawns[1]["id"] == "sp_respawn",
              "spawn_points sp_free_start/sp_respawn")
        lp_spawns = {s["id"]: s for s in layout.get("spawns", [])}
        for sp in spawns:
            ls = lp_spawns.get(sp["id"])
            check(ls is not None
                  and sp["transform"]["position"] == ls["position"]
                  and sp["transform"]["rotation"] == ls["rotation"]
                  and sp["kind"] == ls["kind"]
                  and sp["drone_class"] == ls["drone_class"],
                  f"spawn {sp['id']} matches layout_plan")

        # flags / hurdles / scenery counts
        flags_dyn = [p for p in props if p.get("id", "").startswith("pr_flag_")
                     and not p.get("id", "").startswith("pr_flag_s_")]
        flags_static = [p for p in props if p.get("id", "").startswith("pr_flag_s_")]
        check(len(flags_dyn) == 6 and len(flags_static) == 4,
              f"flags 6 dynamic + 4 static (got {len(flags_dyn)}+{len(flags_static)})")
        check(all(p.get("static") is False for p in flags_dyn)
              and all(p.get("static", True) is True for p in flags_static),
              "flag static flags")
        check(sum(1 for p in props if p["mesh"].endswith("/pole_3m.mtmesh")) == 10,
              "10 flag poles (pole_3m)")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_pole_")
                  and not p.get("id", "").startswith("pr_pole_s_")) == 6,
              "6 dynamic flag poles")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_pole_s_")) == 4,
              "4 static flag poles")
        hurdle_panels = [p for p in props if p.get("id") in
                         ("pr_hurdle_01", "pr_hurdle_02")]
        check(len(hurdle_panels) == 2
              and sum(1 for p in props if p.get("id", "").startswith("pr_hurdle_0")
                      and "_pole_" in p["id"]) == 4,
              "2 hurdles with 4 poles")
        for pid in ("pr_warehouse", "pr_container_tower", "pr_start_checker",
                    "pr_sign_ring", "pr_banner_start",
                    "pr_decor_cont_1", "pr_decor_cont_2"):
            check(pid in props_by_id, f"prop {pid} exists")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_tree_")) == 8,
              "8 trees")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_bush_")) == 12,
              "12 bushes")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_light_tower_")) == 4
              and sum(1 for p in props if p.get("id", "").startswith("pr_lamp_")) == 4,
              "4 light towers + 4 lamps")
        check(sum(1 for p in props if p.get("id", "").startswith("pr_gate_number_")) == 6,
              "6 gate number plates")
        check("pr_arrow_start" in props_by_id and "pr_arrow_tower" in props_by_id,
              "2 chevron arrows")
        # gate clearance: openings >= 2.0 m / >= 0.10 m envelope clearance
        for g in lp_gates:
            w, h = g["inner_size"]
            clearance = min(w, h) / 2.0 - 0.16
            check(min(w, h) >= 2.0 and clearance >= 0.10,
                  f"gate {g['prop_id']} opening {w}x{h} clearance {clearance:.2f}")

        # colliders: base 10 + 33 gate boxes
        colliders = level.get("colliders") or []
        col_by_id = {c["id"]: c for c in colliders}
        base_ids = {"col_ground", "col_wall_n", "col_wall_s", "col_wall_w",
                    "col_wall_e", "col_ceiling", "col_warehouse",
                    "col_container_tower", "col_hurdle_01", "col_hurdle_02"}
        check(base_ids <= set(col_by_id),
              f"base colliders present (missing {base_ids - set(col_by_id)})")
        check(len(colliders) == 43,
              f"43 box colliders (10 base + 33 gate; got {len(colliders)})")
        gate_cols = [c for c in colliders if c["id"].startswith("col_gate_")]
        check(len(gate_cols) == 33,
              f"33 gate frame/pole colliders (got {len(gate_cols)})")
        expect_gate_counts = [3, 6, 6, 6, 6, 6]
        for gi, (g, p) in enumerate(gate_props):
            tag = f"col_gate_g{gi}_"
            n = sum(1 for c in colliders if c["id"].startswith(tag))
            check(n == expect_gate_counts[gi],
                  f"gate G{gi} collider count {n} == {expect_gate_counts[gi]}")
            # opening must be free of all colliders (passage samples in local space)
            pid = g["prop_id"]
            q = qnorm(p["transform"].get("rotation", [0, 0, 0, 1]))
            pos = p["transform"]["position"]
            w, h = g["inner_size"]
            free = True
            for lx in (-w / 2.0 + 0.2, 0.0, w / 2.0 - 0.2):
                for ly in (-h / 2.0 + 0.2, 0.0, h / 2.0 - 0.2):
                    for lz in (-0.1, 0.0, 0.1):
                        off = qrot(q, [lx, ly, lz])
                        wp = [pos[k] + off[k] for k in range(3)]
                        for c in colliders:
                            if point_in_collider(wp, c):
                                free = False
                                break
                        if not free:
                            break
                    if not free:
                        break
                if not free:
                    break
            check(free, f"{pid} opening volume free of colliders")
            # passage line through opening center
            line_free = True
            for lz in (-1.0, -0.5, 0.0, 0.5, 1.0):
                off = qrot(q, [0.0, 0.0, lz])
                wp = [pos[k] + off[k] for k in range(3)]
                for c in colliders:
                    if point_in_collider(wp, c):
                        line_free = False
                        break
                if not line_free:
                    break
            check(line_free, f"{pid} pass line free")

        # --------------------------------------------------- pipeline
        # T-046: `fast` runs the pipeline once (golden/budget/validate gate);
        # `full` (label `slow`, ctest -L slow) rebuilds twice and verifies
        # byte-for-byte determinism between two fresh runs.
        run1 = root / "run1"
        assets1, props1, bake1, mtlvl1 = build_once(
            run1, mtool, mtbake, level_path, tex_specs, mesh_specs,
            use_cache=not full)
        assets2 = bake2 = mtlvl2 = None
        if full:
            run2 = root / "run2"
            assets2, props2, bake2, mtlvl2 = build_once(
                run2, mtool, mtbake, level_path, tex_specs, mesh_specs,
                use_cache=False)
        if not (mtlvl1.is_file() and (not full or mtlvl2.is_file())):
            print(f"checks={checks} fails={fails}")
            return 1

        # asset files match golden; in full mode also byte-identical x2
        tex_files = sorted((assets1 / "shared").glob("*.mttex"))
        mesh_files = sorted(assets1.rglob("*.mtmesh"))
        check(len(tex_files) == 16, f"16 .mttex generated (got {len(tex_files)})")
        check(len(mesh_files) == 22, f"22 .mtmesh generated (got {len(mesh_files)})")
        if full:
            for p in tex_files + mesh_files:
                rel = p.relative_to(assets1).as_posix()
                p2 = assets2 / Path(*rel.split("/"))
                check(p2.is_file() and p.read_bytes() == p2.read_bytes(),
                      f"asset deterministic x2: {rel}")
        golden_tex = {a["id"]: a for a in golden["assets"]["textures"]}
        golden_mesh = {a["id"]: a for a in golden["assets"]["meshes"]}
        check(len(golden_tex) == 16 and len(golden_mesh) == 22,
              "golden assets cover 16 textures + 22 meshes")
        for p in tex_files:
            aid = "tex://" + p.relative_to(assets1).as_posix()
            g = golden_tex.get(aid)
            check(g is not None and sha256_bytes(p.read_bytes()) == g["sha256"]
                  and p.stat().st_size == g["size_bytes"],
                  f"texture golden sha mismatch: {aid}")
        for p in mesh_files:
            aid = "mesh://" + p.relative_to(assets1).as_posix()
            g = golden_mesh.get(aid)
            check(g is not None and sha256_bytes(p.read_bytes()) == g["sha256"]
                  and p.stat().st_size == g["size_bytes"],
                  f"mesh golden sha mismatch: {aid}")

        # lightmaps: real 512^2 RGB565 pages <=8, deterministic x2, golden
        lm_idx = bake1 / "lightmaps" / "lm_index.json"
        page0 = bake1 / "lightmaps" / "page_000.bin"
        bake_rep_path = bake1 / "bake_report.json"
        check(lm_idx.is_file() and page0.is_file() and bake_rep_path.is_file(),
              "bake-lightmaps wrote lm_index/page_000/bake_report")
        if lm_idx.is_file() and page0.is_file():
            page = page0.read_bytes()
            lm_doc = json.loads(lm_idx.read_text(encoding="utf-8"))
            bake_rep = json.loads(bake_rep_path.read_text(encoding="utf-8"))
            check(len(page) == 512 * 512 * 2, "lightmap page 512x512 RGB565 bytes")
            check(lm_doc.get("schema") == "mt_lm_index-1.0"
                  and lm_doc.get("level_id") == "race_ring"
                  and lm_doc.get("page_size") == 512
                  and lm_doc.get("format") == "rgb565"
                  and len(lm_doc.get("pages", [])) <= 8,
                  "lm_index metadata/pages <=8")
            check(bake_rep.get("status") == "ok"
                  and bake_rep.get("stats", {}).get("pages_used", 99) <= 8,
                  "bake_report status ok pages_used <=8")
            check(bake_rep.get("pages_hash") == golden["lightmap_pages_hash"],
                  "bake pages_hash matches golden")
            check(sha256_bytes(page) == golden["page_000_sha256"],
                  "page_000 sha256 matches golden")
            check(sha256_bytes(lm_idx.read_bytes()) == golden["lm_index_sha256"],
                  "lm_index sha256 matches golden")
            check(lm_doc.get("pages_hash") == bake_rep.get("pages_hash"),
                  "lm_index pages_hash matches bake_report")
            page_ids = [p["page_id"] for p in lm_doc.get("pages", [])]
            gc_pages = golden["lightmap_pages"]
            check(len(page_ids) == gc_pages
                  and page_ids == list(range(gc_pages)),
                  f"lightmap pages count {gc_pages} (got {page_ids})")
        if full:
            for rel in ("lightmaps/lm_index.json", "lightmaps/page_000.bin",
                        "bake_report.json"):
                p1 = bake1 / Path(*rel.split("/"))
                p2 = bake2 / Path(*rel.split("/"))
                check(p1.is_file() and p2.is_file()
                      and p1.read_bytes() == p2.read_bytes(),
                      f"bake deterministic x2: {rel}")
        mtbs1 = sorted(bake1.glob("*.mtbs"))
        if full:
            mtbs2 = sorted(bake2.glob("*.mtbs"))
            check(len(mtbs1) == 1 and len(mtbs2) == 1
                  and mtbs1[0].name == "race_ring.mtbs"
                  and mtbs1[0].read_bytes() == mtbs2[0].read_bytes(),
                  ".mtbs deterministic x2")
        else:
            check(len(mtbs1) == 1 and mtbs1[0].name == "race_ring.mtbs",
                  ".mtbs race_ring.mtbs written")

        # .mtlvl determinism + committed + golden
        b1 = mtlvl1.read_bytes()
        b_committed = (level_dir / "race_ring.mtlvl").read_bytes()
        if full:
            b2 = mtlvl2.read_bytes()
            check(b1 == b2, "bake->compile deterministic x2 (run1 == run2)")
        check(b1 == b_committed, "generated .mtlvl equals committed race_ring.mtlvl")
        check(sha256_bytes(b1) == golden["mtlvl_sha256"]
              and len(b1) == golden["mtlvl_size"],
              "mtlvl sha256/size matches golden")

        # check-source + info --json budgets
        r = run_tool(mtool, ["check-source", str(level_path),
                             str(level_dir / "race_ring.mtlvl")])
        check(r.returncode == 0 and "check-source: OK" in r.stdout,
              f"mtool check-source OK: {r.stdout.strip()} {r.stderr[:200]}")

        r = run_tool(mtool, ["info", str(level_dir / "race_ring.mtlvl"),
                             "--json"])
        check(r.returncode == 0, f"mtool info --json exit 0: {r.stderr[:200]}")
        info = json.loads(r.stdout) if r.stdout.strip() else {}
        check(all(info.get("checks", {}).values()),
              f"info checks all OK: {info.get('checks')}")
        check(info.get("content_hash") == golden["content_hash"]
              and info.get("source_hash") == golden["source_hash"],
              "info content_hash/source_hash match golden")
        budgets = golden["budgets"]
        for key, ikey in (("tri_count", "tri_count"),
                          ("mesh_count", "mesh_count"),
                          ("texture_count", "texture_count"),
                          ("geometry_bytes", "geometry_bytes"),
                          ("texture_bytes", "texture_bytes"),
                          ("lightmap_bytes", "lightmap_bytes")):
            check(info.get(ikey) == budgets[key],
                  f"info {ikey} matches golden ({info.get(ikey)} vs {budgets[key]})")
        check(info.get("tri_count") <= 150000,
              f"tri_count <= 150k product limit ({info.get('tri_count')})")
        check(info.get("texture_count") == 16
              and info.get("texture_bytes") <= 64 * 1024 * 1024,
              "texture_count 16 and texture_bytes <= 64 MiB")
        check(info.get("lightmap_count") == 1
              and info.get("lightmap_bytes") == 512 * 512 * 2,
              "one 512^2 RGB565 lightmap page embedded")
        check(info.get("mesh_count") == 22, "mesh_count 22")
        secs = parse_mtlvl_sections(b1)
        for tag, cnt in (("SURF", 2), ("PROP", 75), ("COLL", 43),
                         ("GRID", 36), ("MATL", 21), ("MESI", 22),
                         ("TEXI", 16), ("LMPI", 1), ("SPWN", 2)):
            check(tag in secs and secs[tag]["count"] == cnt,
                  f".mtlvl section {tag} count {cnt} "
                  f"(got {secs.get(tag, {}).get('count')})")
        for tag in ("GATE", "CKPT", "TRIG", "NAVI", "NAVG", "AUDI",
                    "BSPL", "LEAF", "PVSD"):
            check(tag not in secs, f".mtlvl has no {tag} section")
        check(secs["SURF"]["count"] + secs["PROP"]["count"] == 77
              and budgets["visible_objects"] == 77,
              "visible SURF+PROP == 77 (<=150-200 convention)")
        check(budgets["dynamic_props"] == 6, "golden dynamic_props 6")
        # MATL diffuse/detail bindings (T-039): all diffuse bound, detail bound
        matl = secs["MATL"]
        diff_ok = True
        detail_bound = 0
        for i in range(matl["count"]):
            base = matl["offset"] + 64 * i
            dt, d2 = struct.unpack_from("<II", b1, base + 8)
            if dt == 0xFFFFFFFF or dt >= 16:
                diff_ok = False
            if d2 != 0xFFFFFFFF:
                detail_bound += 1
                if d2 >= 16:
                    diff_ok = False
        check(diff_ok, "MATL.diffuse_tex bound to TEXI (<16) for all materials")
        check(detail_bound >= 1, "MATL.detail_tex bound (detail_noise)")
        # LMPI/LMPD page entry
        lmpi = secs["LMPI"]
        pid, lw, lh, lfmt, doff, dsz, ob = struct.unpack_from(
            "<IIIIQII", b1, lmpi["offset"])
        check(pid == 0 and lw == 512 and lh == 512 and lfmt == 0
              and dsz == 512 * 512 * 2 and ob == 512,
              f"LMPI entry 512x512 rgb565 size {dsz}")

        if c_checker is not None and c_checker.is_file():
            rc = run_exe(c_checker, ["--check", str(level_dir / "race_ring.mtlvl")])
            check(rc.returncode == 0 and "check: OK" in rc.stdout,
                  f"C loader --check OK: {rc.stdout[:200]} {rc.stderr[:200]}")
            check("gates=0" in rc.stdout and "ckpts=0" in rc.stdout
                  and "textures=16" in rc.stdout and "lightmaps=1" in rc.stdout,
                  f"C loader summary: {rc.stdout.strip()}")

        # validate with assets: 0 errors, real budgets, allowed warnings only
        r = run_tool(mtool, ["validate", str(level_path),
                             "--asset-dir", str(assets1),
                             "--props-dir", str(props1), "--json"])
        check(r.returncode == 0,
              f"mtool validate --asset-dir exit 0 (got {r.returncode}): "
              f"{r.stderr[:300]}")
        issues = json.loads(r.stdout) if r.stdout.strip() else []
        errors = [i for i in issues if i.get("severity") == "error"]
        check(not errors, f"validate 0 errors (got {errors[:2]})")
        warn_codes = sorted({i.get("code") for i in issues
                             if i.get("severity") == "warning"})
        check(set(warn_codes) <= {"V-37", "F-03"},
              f"validate warnings only documented advisory (got {warn_codes})")
        check("V-37" in warn_codes,
              f"expected V-37 warning present ({warn_codes})")
        for code in ("V-23", "V-24", "V-26", "V-27", "V-28", "V-29",
                     "V-30", "V-41", "V-42", "V-09", "V-32",
                     "V-05", "V-06", "V-07", "V-08"):
            check(not any(i.get("code") == code for i in issues),
                  f"validate has no {code} issue with real assets")

        # preview --renderer map smoke
        png_path = root / "race_ring_map.png"
        r = run_tool(mtool, ["preview", str(level_path), "--out", str(png_path),
                             "--renderer", "map", "--force"])
        check(r.returncode == 0 and png_path.is_file(),
              f"preview map exit 0: {r.stderr[:300]}")
        if png_path.is_file():
            pb = png_path.read_bytes()
            check(pb[:8] == b"\x89PNG\r\n\x1a\n" and len(pb) > 500,
                  f"preview PNG signature/size ({len(pb)} bytes)")
            if len(pb) >= 33:
                w, h = struct.unpack_from(">II", pb, 16)
                check(w == 640 and h == 360,
                      f"preview default 640x360 (got {w}x{h})")
            check(b"tIME" not in pb and b"tEXt" not in pb,
                  "preview PNG has no tIME/tEXt chunks")

    finally:
        pass

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
