#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_level_bando.py - ctest driver for T-041 level `bando` content.

Covers: level.json 1.1 structure (bounds, zones, 44 track marker props,
out_of_bounds, detail_props off, no gates/track/audio/nav/wind), schema and
`mtool validate --asset-dir` 0 errors, generators from gen/*.gen.json (17
textures + world-space meshes), two full deterministic pipelines
(generate -> bake-lightmaps -> compile) byte-identical to committed
levels/bando/bando.mtlvl and golden.json, budgets from `info --json`
(tris <= 150k, textures <= 64 MiB, lightmaps <= 6 pages, geometry <= 24 MiB),
MATL/SURF/PROP/LMPI bindings, colliders/V-09/opening checks, D-35
(world-space static meshes with identity transform, planar bake surface),
`mtool check-source`, C loader `--check`, and `mtool preview --renderer map`.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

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
    return subprocess.run([sys.executable, str(tool)] + [str(a) for a in args],
                          cwd=cwd, env=env, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def run_exe(exe: Path, args):
    return subprocess.run([str(exe)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def parse_sections(data: bytes):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt,
                    "elem_size": esz}
    return out


def parse_mesh_header(data: bytes):
    magic = data[0:8]
    version, hdr, flags, vfmt, vc, lod_count = struct.unpack_from(
        "<6I", data, 8)
    aabb_min = list(struct.unpack_from("<3f", data, 32))
    aabb_max = list(struct.unpack_from("<3f", data, 44))
    return {"magic": magic, "version": version, "header_size": hdr,
            "flags": flags, "vfmt": vfmt, "vc": vc, "lod_count": lod_count,
            "aabb_min": aabb_min, "aabb_max": aabb_max}


def mesh_vertices(data: bytes):
    h = parse_mesh_header(data)
    vert_off = ((64 + 16 * h["lod_count"]) + 15) & ~15
    verts = []
    for i in range(h["vc"]):
        base = vert_off + 32 * i
        verts.append(struct.unpack_from("<3f", data, base))
    return verts


def sha256_bytes(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def file_hashes(root: Path):
    out = {}
    for p in sorted(root.rglob("*")):
        if p.is_file():
            out[p.relative_to(root).as_posix()] = sha256_bytes(
                p.read_bytes())
    return out


def box_ranges(c):
    pos = c["transform"]["position"]
    he = c["half_extents"]
    return ([pos[i] - he[i] for i in range(3)],
            [pos[i] + he[i] for i in range(3)])


def point_inside_box(p, c, eps=1e-7):
    lo, hi = box_ranges(c)
    return all(lo[i] + eps < p[i] < hi[i] - eps for i in range(3))


def point_box_distance(p, c):
    lo, hi = box_ranges(c)
    d2 = 0.0
    for i in range(3):
        if p[i] < lo[i]:
            d2 += (lo[i] - p[i]) ** 2
        elif p[i] > hi[i]:
            d2 += (p[i] - hi[i]) ** 2
    return d2 ** 0.5


def check_level_json(level, level_dir: Path):
    check(level.get("format_version") == "1.1",
          "level format_version 1.1")
    meta = level.get("meta", {})
    check(meta.get("id") == "bando", "meta.id bando")
    check(meta.get("mode") == "freestyle", "meta.mode freestyle")
    check(meta.get("license") == "CC0-1.0", "meta.license CC0-1.0")
    check(meta.get("class") == "5inch_freestyle", "meta.class 5inch_freestyle")
    check(meta.get("created") == "2026-12-16"
          and meta.get("modified") == "2026-12-16", "meta dates")
    for tag in ("freestyle", "bando", "industrial", "mvp"):
        check(tag in (meta.get("tags") or []), f"meta.tags has {tag}")
    build = meta.get("build", {})
    check(build.get("lightmap_quality") == "normal"
          and build.get("bake_bounce") == 1
          and build.get("detail_props") is False
          and build.get("merge_static_props") is False,
          "meta.build flags")
    world = level.get("world", {})
    check(world["bounds"]["min"] == [-80.0, -2.0, -60.0]
          and world["bounds"]["max"] == [80.0, 44.0, 60.0],
          "world.bounds 160x120x46")
    check(world.get("geometry_mode") == "grid"
          and world.get("grid", {}).get("cell_size_m") == 24.0,
          "world geometry_mode grid cell 24")
    lm = world.get("lightmap", {})
    check(lm.get("page_size") == 512 and lm.get("format") == "rgb565"
          and lm.get("max_pages") == 6 and lm.get("bounce") == 1
          and lm.get("overbright_scale") == 2.0,
          "world.lightmap config")
    check(world.get("fog", {}).get("mode") == "linear"
          and world.get("fog", {}).get("start_m") == 55.0
          and world.get("fog", {}).get("end_m") == 200.0, "world.fog")
    check(world["sky"].get("kind") == "gradient"
          and "sun" in world["sky"], "world.sky gradient+sun")
    oob = world.get("out_of_bounds", {})
    check(oob.get("enabled") is True and oob.get("hard_wall") is True
          and oob.get("warning_distance_m") == 8.0
          and oob.get("respawn_after_s") == 7.0
          and oob.get("respawn_point") == "sp_respawn"
          and oob.get("warning_message_key") == "oob.return_to_bounds",
          "world.out_of_bounds")
    check(world.get("detail_props", {}).get("enabled") is False,
          "detail_props.enabled=false")
    check(world.get("wind_volumes") == [], "wind_volumes empty")
    check(level.get("audio_emitters") == [], "audio_emitters empty")
    check("nav" not in level, "nav absent")
    check("track" not in level, "track absent/not used in bando")
    check(level.get("gates") == [] and level.get("checkpoints") == []
          and level.get("triggers") == [] and level.get("race") == {},
          "gates/checkpoints/triggers/race empty")

    spawns = {s["id"]: s for s in level.get("spawn_points", [])}
    check(set(spawns) == {"sp_free_start", "sp_respawn"}, "spawn ids")
    check(spawns["sp_free_start"]["kind"] == "freestyle"
          and spawns["sp_respawn"]["kind"] == "respawn"
          and spawns["sp_free_start"]["altitude_agl_m"] == 1.6
          and spawns["sp_respawn"]["altitude_agl_m"] == 1.8,
          "spawn kinds/altitudes")
    check(oob.get("respawn_point") in spawns, "respawn_point exists")

    # static geometry: world-space identity transforms (D-35), 1 bake surface
    sgs = level.get("static_geometry", [])
    check(len(sgs) >= 10, f"static_geometry count {len(sgs)}")
    all_identity = True
    bake = []
    for sg in sgs:
        tr = sg.get("transform", {})
        pos = tr.get("position", [0.0, 0.0, 0.0])
        if (any(abs(v) > 1e-9 for v in pos)
                or "rotation" in tr or "scale" in tr):
            all_identity = False
        if sg.get("material", {}).get("variant") == "lightmap" \
                and sg.get("lightmap", {}).get("mode", "bake") == "bake":
            bake.append(sg)
    check(all_identity, "all static_geometry transforms identity (world-space)")
    check(len(bake) == 1 and bake[0]["id"] == "sg_ground",
          f"single planar bake surface sg_ground (got {[b['id'] for b in bake]})")
    check(bake and bake[0]["lightmap"].get("luxels_per_meter") == 3.0,
          "ground bake density 3 lpm")
    for sg in sgs:
        m = sg["material"]
        check(isinstance(m.get("diffuse"), str)
              and m["diffuse"].startswith("tex://")
              and m["diffuse"].endswith(".mttex"),
              f"static {sg['id']} material_ref.diffuse")
    sg_meshes = {sg["mesh"] for sg in sgs}
    for needed in ("ground", "hangar_a", "hangar_b", "frame", "scaffold",
                   "silo", "pipe_rack", "crane", "arch", "fence"):
        check(f"mesh://levels/bando/{needed}.mtmesh" in sg_meshes,
              f"static surface uses {needed}")
    cont_sgs = [sg for sg in sgs if sg["id"].startswith("sg_container_")]
    check(len(cont_sgs) == 24, f"24 containers in static_geometry (got {len(cont_sgs)})")

    # props: exactly 44 track marker props + static dressing, only props[]
    props = level.get("props", [])
    def mname(pr):
        return pr["mesh"].rsplit("/", 1)[-1][:-7]
    counts = {}
    for pr in props:
        counts[mname(pr)] = counts.get(mname(pr), 0) + 1
    check(counts.get("hoop_marker", 0) + counts.get("arch_marker", 0) == 4,
          f"4 hoop/arch markers (got {counts})")
    check(counts.get("flag", 0) == 6, "6 flags")
    check(counts.get("banner", 0) == 6, "6 banners")
    check(counts.get("arrow_decal", 0) == 12, "12 arrow decals")
    check(counts.get("cone", 0) + counts.get("barrier", 0) == 16,
          "16 cones/barriers")
    markers = 44
    marker_props = [pr for pr in props if mname(pr) in
                    ("hoop_marker", "arch_marker", "flag", "banner",
                     "arrow_decal", "cone", "barrier")]
    check(len(marker_props) == markers,
          f"44 track marker props (got {len(marker_props)})")
    flags = [pr for pr in props if mname(pr) == "flag"]
    check(all(pr.get("static") is False for pr in flags),
          "flags are dynamic (static:false)")
    check(all(pr.get("animation", {}).get("kind") == "flag" for pr in flags),
          "flag animation kind flag")
    dyn = [pr for pr in props if pr.get("static", True) is False]
    check(len(dyn) == 6, f"dynamic props 6 <= 24 (got {len(dyn)})")
    check(all(pr.get("collider", {}).get("type") == "none"
              for pr in marker_props), "marker props collider none")
    visible_objects = len(sgs) + len(props)
    check(visible_objects <= 150,
          f"visible SURF+PROP {visible_objects} <= 150 convention")
    check(visible_objects <= 250, "visible SURF+PROP <= 250 hard limit")

    # colliders: only box/convex, no trimesh, OOB walls/ceiling, spawn clear
    cols = level.get("colliders", [])
    check(len(cols) >= 50, f"collider count {len(cols)} >= 50")
    check(all(c["type"] in ("box", "convex") for c in cols),
          "colliders only box/convex (no trimesh)")
    check(not any(c["type"] == "trimesh" for c in cols), "0 trimesh colliders")
    solid = [c for c in cols if "solid" in (c.get("flags") or ["solid"])]
    bo = [c for c in cols if c["type"] == "box"]

    def has_box(rng):
        want_lo, want_hi = rng
        for c in bo:
            lo, hi = box_ranges(c)
            if all(abs(lo[i] - want_lo[i]) < 1e-6
                   and abs(hi[i] - want_hi[i]) < 1e-6 for i in range(3)):
                return True
        return False

    check(has_box(([-80.0, -1.0, -60.0], [80.0, 0.0, 60.0])),
          "ground collider box y[-1,0] full bounds")
    for label, rng in (
            ("oob_west", ([-80.0, 0.0, -60.0], [-79.5, 44.0, 60.0])),
            ("oob_east", ([79.5, 0.0, -60.0], [80.0, 44.0, 60.0])),
            ("oob_south", ([-79.5, 0.0, 59.5], [79.5, 44.0, 60.0])),
            ("oob_north", ([-79.5, 0.0, -60.0], [79.5, 44.0, -59.5])),
            ("oob_ceiling", ([-79.5, 43.5, -59.5], [79.5, 44.0, 59.5]))):
        check(has_box(rng), f"invisible {label} collider flush at bounds")
    wb = world["bounds"]
    for c in bo:
        lo, hi = box_ranges(c)
        check(all(lo[i] >= wb["min"][i] - 1e-3
                  and hi[i] <= wb["max"][i] + 1e-3 for i in range(3)),
              f"box collider {c['id']} inside world.bounds")

    # spawn envelope V-11 and opening/corridor clearance (no solid collider)
    for sid in ("sp_free_start", "sp_respawn"):
        p = spawns[sid]["transform"]["position"]
        best = 999.0
        for c in bo:
            best = min(best, point_box_distance(p, c))
        check(best > 0.16 + 1e-6, f"{sid} sphere r=0.16 free (dist {best:.3f})")
    opening_points = {
        "hangar_a_south_gate": (-40.0, 1.5, -13.0),
        "hangar_a_roof_hatch": (-40.0, 9.9, -24.0),
        "hangar_a_west_door": (-58.0, 1.1, -24.0),
        "hangar_a_north_gap": (-40.0, 1.3, -35.0),
        "hangar_b_south_portal": (34.0, 3.0, -21.0),
        "hangar_b_north_portal": (34.0, 3.0, -39.0),
        "hangar_b_west_opening": (20.0, 2.0, -30.0),
        "hangar_b_east_window": (48.0, 6.0, -30.0),
        "arch_opening": (-6.0, 2.0, 19.0),
        "pipe_rack_clearance": (0.0, 4.0, -25.0),
    }
    for name, p in opening_points.items():
        inside = [c["id"] for c in bo if point_inside_box(p, c)]
        check(not inside, f"opening {name} free of colliders (hit {inside})")
    # spawn corridor 10 m forward (-Z) has no colliders
    sp = spawns["sp_free_start"]["transform"]["position"]
    blocked = []
    for k in range(1, 21):
        p = (sp[0], sp[1], sp[2] - k * 0.5)
        if any(point_inside_box(p, c) for c in bo):
            blocked.append(p)
    check(not blocked, f"spawn start corridor free (hits {blocked[:2]})")
    # respawn point floor exists
    rp = spawns["sp_respawn"]["transform"]["position"]
    check(has_box(([-80.0, -1.0, -60.0], [80.0, 0.0, 60.0]))
          and rp[1] > 0.5, "respawn point above ground box")

    # gen specs present
    gen = level_dir / "gen"
    tex_specs = sorted(gen.glob("*.tex.gen.json"))
    mesh_specs = sorted(gen.glob("*.mesh.gen.json"))
    check(len(tex_specs) == 17, f"17 tex gen specs (got {len(tex_specs)})")
    check(len(mesh_specs) == 59, f"59 mesh gen specs (got {len(mesh_specs)})")
    tex_types = set()
    for p in tex_specs:
        d = json.loads(p.read_text(encoding="utf-8"))
        check(d.get("schema") == "mt_texgen-1.0"
              and d.get("type") and isinstance(d.get("seed"), int),
              f"tex spec {p.name} valid")
        tex_types.add(d.get("type"))
    for t in ("asphalt_yard", "concrete_wall", "concrete_floor",
              "metal_corrugated_rust", "metal_painted_rust", "prop_atlas",
              "concrete_raw", "metal_galvanized", "brick_old",
              "wood_planks_old", "hazard_stripes", "roof_tar_gravel",
              "flag_cloth", "detail_noise", "weeds", "banner_bando",
              "arrow_decal"):
        check(t in tex_types, f"texture type {t} in gen specs")
    mesh_by_id = {}
    for p in mesh_specs:
        d = json.loads(p.read_text(encoding="utf-8"))
        check(d.get("schema") == "mt_meshgen-1.0"
              and d.get("type") and isinstance(d.get("seed"), int),
              f"mesh spec {p.name} valid")
        mesh_by_id[d.get("id")] = d
    for needed in ("ground", "hangar_a", "hangar_b", "frame", "scaffold",
                   "silo", "pipe_rack", "crane", "arch", "fence", "weeds",
                   "rubble", "prop_kit", "pole_flag_01"):
        if needed == "prop_kit":
            present = any(k.endswith(("/crate", "/barrel", "/cone",
                                      "/light_pole", "/barrier"))
                          for k in mesh_by_id)
        else:
            present = ("levels/bando/" + needed) in mesh_by_id
        check(present, f"mesh gen spec for {needed}")
    # static world meshes carry world format + placement (except centered)
    for sid, spec_name in (("sg_ground", "ground"),
                           ("sg_hangar_a", "hangar_a"),
                           ("sg_hangar_b", "hangar_b"),
                           ("sg_frame", "frame"),
                           ("sg_scaffold", "scaffold"),
                           ("sg_silo", "silo"),
                           ("sg_pipe_rack", "pipe_rack"),
                           ("sg_crane", "crane"),
                           ("sg_arch", "arch"),
                           ("sg_fence", "fence")):
        d = mesh_by_id["levels/bando/" + spec_name]
        check(d.get("vertex_format") == "world",
              f"{spec_name} world vertex format with uv1")
        if spec_name not in ("ground", "fence"):
            check("placement" in d, f"{spec_name} placement in spec")
    check(mesh_by_id["levels/bando/pole_flag_01"].get("type") == "pole"
          and "placement" in mesh_by_id["levels/bando/pole_flag_01"],
          "flag pole world mesh spec with placement")
    return counts


def run_pipeline(mtool: Path, mtbake: Path, level_dir: Path, root: Path):
    assets = root / "assets"
    bake = root / "bake"
    specs_root = level_dir / "gen"
    tex_specs = sorted(specs_root.glob("*.tex.gen.json"))

    def gen_one(p):
        r = run_tool(mtool, ["gen-texture", "gen/" + p.name,
                             "--asset-dir", str(assets), "--force"],
                     cwd=level_dir)
        return p.name, r

    workers = min(len(tex_specs), max(1, os.cpu_count() or 1))
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        results = list(ex.map(gen_one, tex_specs))
    for name, r in results:
        check(r.returncode == 0,
              f"gen-texture {name} exit 0: {r.stderr[:300]}")
    mesh_args = ["gen-mesh"] + [
        "gen/" + p.name for p in sorted(specs_root.glob("*.mesh.gen.json"))]
    r = run_tool(mtool, mesh_args + ["--asset-dir", str(assets), "--force"],
                 cwd=level_dir)
    check(r.returncode == 0, f"gen-mesh exit 0: {r.stderr[:300]}")
    tex_files = sorted((assets / "shared").glob("*.mttex"))
    mesh_files = sorted((assets / "levels" / "bando").glob("*.mtmesh"))
    check(len(tex_files) == 17,
          f"generated 17 .mttex (got {len(tex_files)})")
    check(len(mesh_files) == 59,
          f"generated 59 .mtmesh (got {len(mesh_files)})")
    return assets, bake


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--mtbake", required=True)
    ap.add_argument("--c-checker", default=None)
    ap.add_argument("--level-dir", default=None)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    mtool = Path(args.mtool).resolve()
    mtbake = Path(args.mtbake).resolve()
    c_checker = Path(args.c_checker).resolve() if args.c_checker else None
    repo_root = mtool.parent.parent
    level_dir = (Path(args.level_dir).resolve() if args.level_dir
                 else repo_root / "levels" / "bando")
    level_json = level_dir / "level.json"
    golden_path = level_dir / "golden.json"
    committed_mtlvl = level_dir / "bando.mtlvl"

    if args.workdir:
        root = Path(args.workdir).resolve()
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True, exist_ok=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="level_bando_test_"))

    check(level_json.is_file(), "level.json exists")
    check(golden_path.is_file(), "golden.json exists")
    check(committed_mtlvl.is_file(), "committed bando.mtlvl exists")
    if not (level_json.is_file() and golden_path.is_file()
            and committed_mtlvl.is_file()):
        print(f"checks={checks} fails={fails}")
        return 1

    level = json.loads(level_json.read_text(encoding="utf-8"))
    golden = json.loads(golden_path.read_text(encoding="utf-8"))
    for key in ("content_hash", "source_hash", "mtlvl_sha256", "mtlvl_size",
                "tri_count", "mesh_count", "texture_count",
                "texture_bytes", "lightmap_count", "lightmap_bytes",
                "visible_surf_count", "visible_prop_count",
                "dynamic_prop_count", "collider_count"):
        check(key in golden, f"golden field {key}")

    check_level_json(level, level_dir)

    # ---------------------------------------------------------- pipeline x2
    runs = []
    for idx in (1, 2):
        run_dir = root / f"run{idx}"
        run_dir.mkdir(parents=True, exist_ok=True)
        assets, bake_dir = run_pipeline(mtool, mtbake, level_dir, run_dir)
        # validate with assets
        r = run_tool(mtool, ["validate", str(level_json), "--json",
                             "--asset-dir", str(assets)], cwd=repo_root)
        check(r.returncode == 0,
              f"run{idx} validate --asset-dir exit 0 (got {r.returncode}): "
              f"{r.stderr[:250]}")
        issues = json.loads(r.stdout) if r.stdout.strip() else []
        errs = [i for i in issues if i.get("severity") == "error"]
        check(not errs, f"run{idx} validate 0 errors: {errs[:2]}")
        warn_codes = {i.get("code") for i in issues
                      if i.get("severity") == "warning"}
        check(warn_codes <= {"V-37", "V-32"},
              f"run{idx} validate warnings only V-37/V-32 (got {warn_codes})")
        check(not any(i.get("code") == "V-42" for i in issues),
              f"run{idx} no V-42 warning/error")
        check(not any(i.get("code") == "V-09" for i in issues),
              f"run{idx} no V-09 collider overlap")

        # bake lightmaps into run dir
        r = run_tool(mtool, ["bake-lightmaps", "--level", str(level_json),
                             "--asset-dir", str(assets), "--out", str(bake_dir),
                             "--mtbake", str(mtbake)], cwd=repo_root)
        check(r.returncode == 0,
              f"run{idx} bake-lightmaps exit 0 (got {r.returncode}): "
              f"{r.stderr[:300]}")
        lm_dir = bake_dir / "lightmaps"
        lm_json = lm_dir / "lm_index.json"
        rep_json = bake_dir / "bake_report.json"
        check(lm_json.is_file() and rep_json.is_file()
              and (bake_dir / "bando.mtbs").is_file(),
              f"run{idx} bake outputs present")
        lm = json.loads(lm_json.read_text(encoding="utf-8"))
        rep = json.loads(rep_json.read_text(encoding="utf-8"))
        pages = lm.get("pages", [])
        check(1 <= len(pages) <= 6,
              f"run{idx} lightmap pages {len(pages)} in 1..6")
        check(rep.get("status") == "ok" and rep.get("errors") == [],
              f"run{idx} bake_report ok")
        check(rep.get("stats", {}).get("pages_used") == len(pages),
              f"run{idx} bake_report pages_used matches lm_index")
        for pg in pages:
            pb = lm_dir / pg["file"]
            check(pb.is_file() and len(pb.read_bytes()) == 512 * 512 * 2,
                  f"run{idx} page {pg['file']} 512x512 RGB565")
        check(len((lm_dir / "page_000.bin").read_bytes()) == 524288,
              f"run{idx} page_000.bin 524288 bytes")

        # compile with lightmaps
        compiled = run_dir / "bando.mtlvl"
        r = run_tool(mtool, ["compile", str(level_json), "-o", str(compiled),
                             "--asset-dir", str(assets), "--lightmap-dir",
                             str(bake_dir), "--force"], cwd=repo_root)
        check(r.returncode == 0,
              f"run{idx} compile exit 0 (got {r.returncode}): {r.stderr[:300]}")
        check(compiled.is_file(), f"run{idx} compiled .mtlvl exists")
        runs.append({"assets": assets, "bake": bake_dir,
                     "compiled": compiled,
                     "asset_hashes": file_hashes(assets)})

    b1 = runs[0]["compiled"].read_bytes()
    b2 = runs[1]["compiled"].read_bytes()
    committed = committed_mtlvl.read_bytes()
    check(b1 == b2, "determinism: two pipelines compile byte-identical .mtlvl")
    check(b1 == committed, "compiled .mtlvl equals committed bando.mtlvl")
    check(sha256_bytes(b1) == golden["mtlvl_sha256"],
          "mtlvl sha256 matches golden")
    check(len(b1) == golden["mtlvl_size"], "mtlvl size matches golden")
    check(runs[0]["asset_hashes"] == runs[1]["asset_hashes"],
          "determinism: generated assets byte-identical across runs")
    for name in ("lightmaps/lm_index.json", "lightmaps/page_000.bin",
                 "bake_report.json"):
        check((runs[0]["bake"] / name).read_bytes()
              == (runs[1]["bake"] / name).read_bytes(),
              f"determinism: {name} identical across runs")

    # D-35 world-space static meshes / planar bake surface from generated files
    assets = runs[0]["assets"]
    mesh_dir = assets / "levels" / "bando"
    ground = (mesh_dir / "ground.mtmesh").read_bytes()
    gh = parse_mesh_header(ground)
    check(gh["magic"] == b"MTMSH\x00\x00\x00" and gh["vfmt"] == 0,
          "ground mesh is world format with uv1")
    check(abs(gh["aabb_min"][1]) < 1e-6 and abs(gh["aabb_max"][1]) < 1e-6,
          "ground bake mesh is planar (y=0)")
    check(abs(gh["aabb_min"][0] + 80.0) < 1e-4
          and abs(gh["aabb_max"][0] - 80.0) < 1e-4
          and abs(gh["aabb_min"][2] + 60.0) < 1e-4
          and abs(gh["aabb_max"][2] - 60.0) < 1e-4,
          "ground mesh spans world bounds 160x120")
    gverts = mesh_vertices(ground)
    check(len(gverts) >= 4 and all(abs(v[1]) < 1e-6 for v in gverts),
          "all ground vertices lie in plane y=0")
    ha = parse_mesh_header((mesh_dir / "hangar_a.mtmesh").read_bytes())
    check(abs(ha["aabb_min"][0] + 58.0) < 0.05
          and abs(ha["aabb_max"][0] + 22.0) < 0.05
          and abs(ha["aabb_min"][2] + 35.0) < 0.05
          and abs(ha["aabb_max"][2] + 13.0) < 0.05,
          f"hangar A mesh authored in world coords: "
          f"{ha['aabb_min']}..{ha['aabb_max']}")
    crane = parse_mesh_header((mesh_dir / "crane.mtmesh").read_bytes())
    check(crane["aabb_max"][1] > 34.0 and crane["aabb_max"][1] < 44.0,
          "crane world mesh height within bounds")
    # every static surface mesh AABB inside world.bounds
    wb = level["world"]["bounds"]
    for sg in level["static_geometry"]:
        name = sg["mesh"].rsplit("/", 1)[-1][:-7]
        h = parse_mesh_header((mesh_dir / (name + ".mtmesh")).read_bytes())
        inside = all(h["aabb_min"][i] >= wb["min"][i] - 0.05
                     and h["aabb_max"][i] <= wb["max"][i] + 0.05
                     for i in range(3))
        check(inside, f"static mesh {name} AABB inside world.bounds")

    # ---------------------------------------------------------------- info
    r = run_tool(mtool, ["info", str(committed_mtlvl), "--json"],
                 cwd=repo_root)
    check(r.returncode == 0, f"info exit 0: {r.stderr[:200]}")
    info = json.loads(r.stdout) if r.stdout.strip() else {}
    check(all(info.get("checks", {}).values()),
          f"info checks OK: {info.get('checks')}")
    for key in ("content_hash", "source_hash", "tri_count", "mesh_count",
                "texture_count", "texture_bytes", "geometry_bytes",
                "lightmap_count", "lightmap_bytes", "file_size"):
        check(info.get(key) == golden.get(key if key != "file_size"
                                          else "mtlvl_size"),
              f"info {key} matches golden (got {info.get(key)})")
    check(info.get("tri_count", 10**9) <= 150000,
          f"tri_count {info.get('tri_count')} <= 150000")
    check(info.get("tri_count", 0) < 100000, "no V-42 target warning (>100k)")
    check(info.get("texture_bytes", 10**12) <= 64 * 1024 * 1024,
          f"texture_bytes {info.get('texture_bytes')} <= 64 MiB")
    check(info.get("geometry_bytes", 10**12) <= 24 * 1024 * 1024,
          f"geometry_bytes {info.get('geometry_bytes')} <= 24 MiB")
    check(1 <= info.get("lightmap_count", 0) <= 6,
          f"lightmap_count {info.get('lightmap_count')} <= 6")
    check(info.get("mesh_count") == 59, "mesh_count 59")
    check(info.get("texture_count") == 17, "texture_count 17")

    secs = parse_sections(b1)
    for tag in ("INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD",
                "LMPI", "LMPD", "SURF", "GRID", "PVSD", "PROP", "OCTR",
                "SPWN", "COLL"):
        check(tag in secs, f"section {tag} present")
    check("BSPL" not in secs, "grid mode: no BSPL")
    check(secs["SURF"]["count"] == golden["visible_surf_count"] == 44,
          f"SURF count 44 (got {secs['SURF']['count']})")
    check(secs["PROP"]["count"] == golden["visible_prop_count"] == 67,
          f"PROP count 67 (got {secs['PROP']['count']})")
    check(secs["MESI"]["count"] == 59, "MESI count 59")
    check(secs["TEXI"]["count"] == 17 and secs["TEXD"]["count"] == 17,
          "TEXI/TEXD 17")
    check(secs["LMPI"]["count"] == 1 and secs["LMPI"]["elem_size"] == 32,
          "LMPI 1x32")
    check(secs["LMPD"]["size"] == 524288, "LMPD 512^2 RGB565 bytes")
    check(secs["COLL"]["count"] == golden["collider_count"] == 204,
          f"COLL count 204 (got {secs['COLL']['count']})")
    check(secs["SPWN"]["count"] == 2, "SPWN count 2")
    # LMPI entry fields
    lmpi_off = secs["LMPI"]["offset"]
    pid, w, h, fmt, doff, dsz, ob = struct.unpack_from("<IIIIQII", b1, lmpi_off)
    check(pid == 0 and w == 512 and h == 512 and fmt == 0
          and dsz == 524288 and ob == 512,
          f"LMPI entry 512x512 rgb565 overbright 2.0 ({pid},{w},{h},{fmt},{ob})")
    page0 = (runs[0]["bake"] / "lightmaps" / "page_000.bin").read_bytes()
    lmpd_off = secs["LMPD"]["offset"]
    check(b1[lmpd_off + doff:lmpd_off + doff + dsz] == page0,
          "LMPD page bytes equal baked page_000.bin")

    # MATL diffuse/detail bindings (non-0xFFFFFFFF)
    matl = secs["MATL"]
    mats = []
    for i in range(matl["count"]):
        base = matl["offset"] + 64 * i
        mats.append(struct.unpack_from("<4I", b1, base))
    check(all(m[2] != 0xFFFFFFFF for m in mats),
          "all materials have TEXI diffuse binding")
    check(any(m[3] != 0xFFFFFFFF for m in mats),
          "at least some materials have TEXI detail binding")
    # SURF lightmap pages: 1 bake surface on page 0, rest 0xFFFF
    surf = secs["SURF"]
    pages = []
    for i in range(surf["count"]):
        base = surf["offset"] + 48 * i
        pages.append(struct.unpack_from("<H", b1, base + 10)[0])
    check(pages.count(0) == 1 and pages.count(0xFFFF) == 43,
          f"SURF pages: 1 bake page0 + 43 vertex 0xFFFF (got {pages.count(0)}/"
          f"{pages.count(0xFFFF)})")
    # PROP dynamic flags: 6 non-static
    prop = secs["PROP"]
    dyn_count = 0
    for i in range(prop["count"]):
        base = prop["offset"] + 80 * i
        pflags = b1[base + 10]
        if not (pflags & 1):
            dyn_count += 1
    check(dyn_count == 6, f"PROP dynamic count 6 (got {dyn_count})")

    # ------------------------------------------------------- check-source
    r = run_tool(mtool, ["check-source", str(level_json),
                         str(committed_mtlvl)], cwd=repo_root)
    check(r.returncode == 0 and "check-source: OK" in r.stdout,
          f"check-source OK: {r.stdout.strip()} {r.stderr[:200]}")

    # ---------------------------------------------------------- C loader
    if c_checker is not None:
        rc = run_exe(c_checker, ["--check", str(committed_mtlvl)])
        check(rc.returncode == 0 and "check: OK" in rc.stdout,
              f"C loader --check: {rc.returncode} {rc.stdout[:200]} "
              f"{rc.stderr[:200]}")
        check("lightmaps=1" in rc.stdout and "textures=17" in rc.stdout
              and f"tris={info.get('tri_count')}" in rc.stdout,
              f"C loader summary: {rc.stdout.strip()[:250]}")

    # --------------------------------------------------------- preview map
    png = root / "bando_map.png"
    r = run_tool(mtool, ["preview", str(committed_mtlvl), "--out", str(png),
                         "--renderer", "map", "--force"], cwd=repo_root)
    check(r.returncode == 0 and png.is_file(),
          f"preview map exit 0 (got {r.returncode}): {r.stderr[:250]}")
    if png.is_file():
        pb = png.read_bytes()
        check(pb[:8] == b"\x89PNG\r\n\x1a\n", "preview PNG signature")
        check(len(pb) > 1000, f"preview PNG non-trivial ({len(pb)} bytes)")
        if len(pb) >= 24 and pb[12:16] == b"IHDR":
            pw, ph = struct.unpack_from(">II", pb, 16)
            check(pw == 640 and ph == 360,
                  f"preview PNG 640x360 (got {pw}x{ph})")

    # ----------------------------------------------------------- validate
    # (without assets: schema + semantic checks still 0 errors)
    r = run_tool(mtool, ["validate", str(level_json), "--json"],
                 cwd=repo_root)
    check(r.returncode == 0, f"validate (JSON only) exit 0: {r.returncode}")
    issues0 = json.loads(r.stdout) if r.stdout.strip() else []
    check(not any(i.get("severity") == "error" for i in issues0),
          "validate (JSON only) 0 errors")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
