#!/usr/bin/env python3
"""test_mtlvl_build.py — ctest driver for tools/mtlvl_build.py + C loader cross-check.

Checks: validate good/bad, compile determinism (twice + fixture byte equality),
info hashes/sections, check-source, budget exit code 2, compile failure/overwrite,
and (when --c-checker is passed) freshly compiled files load in render_retro.
"""
from __future__ import annotations

import argparse
import copy
import json
import math
import os
import shlex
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
    return subprocess.run([sys.executable, str(tool)] + args, cwd=cwd, env=env,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def run_checker(checker: Path, path: Path):
    if checker.suffix.lower() in (".js", ".mjs"):
        node = shutil.which("node") or "node"
        cmd = [node, str(checker), "--check", str(path)]
    else:
        prefix = shlex.split(os.environ.get("MT_RUN_PREFIX", ""))
        cmd = prefix + [str(checker), "--check", str(path)]
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def run_checker_args(checker: Path, args):
    if checker.suffix.lower() in (".js", ".mjs"):
        node = shutil.which("node") or "node"
        cmd = [node, str(checker)] + [str(a) for a in args]
    else:
        prefix = shlex.split(os.environ.get("MT_RUN_PREFIX", ""))
        cmd = prefix + [str(checker)] + [str(a) for a in args]
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def find_codes(issues):
    return {i.get("code") for i in issues}


def _align16(x):
    return (x + 15) & ~15


def build_mtmesh(xxh64, vertex_format=0, tri_count=1,
                 aabb_min=(0.0, 0.0, 0.0), aabb_max=(1.0, 1.0, 0.0)):
    vc = 3 if tri_count == 1 else 3
    verts = bytearray()
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for i in range(vc):
        p = positions[i]
        verts += struct.pack("<3f", *p)
        verts += struct.pack("<3bB", 0, 0, 127, 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<4B", 0, 0, 0, 0)
    assert len(verts) == 32 * vc
    index_count = tri_count * 3
    idx = bytearray()
    for t in range(tri_count):
        idx += struct.pack("<3H", 0, 1, 2)
    lod_count = 1
    flags = (1 if vertex_format == 0 else 0) | 0
    table_end = 64 + 16 * lod_count
    vert_off = _align16(table_end)
    idx_off = _align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vertex_format, vc, lod_count)
    struct.pack_into("<3f", buf, 32, *aabb_min)
    struct.pack_into("<3f", buf, 44, *aabb_max)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, index_count, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def tex_mip_size(w, h, mips, fmt):
    total = 0
    for m in range(mips):
        ww = max(1, w >> m)
        hh = max(1, h >> m)
        if fmt in (2, 4):
            total += max(1, ww // 4) * max(1, hh // 4) * 8
        elif fmt in (3, 5, 6):
            total += max(1, ww // 4) * max(1, hh // 4) * 16
        elif fmt == 0:
            total += ww * hh * 4
        elif fmt == 1:
            total += ww * hh * 2
        elif fmt == 7:
            total += ww * hh
        else:
            raise ValueError(fmt)
    return total


def build_mttex(xxh64, width=64, height=64, fmt=2, mips=1, flags=1):
    data_size = tex_mip_size(width, height, mips, fmt)
    data = bytes((i * 31 + 7) & 0xFF for i in range(data_size))
    buf = bytearray(48 + data_size + 8)
    buf[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<II", buf, 8, 1, 40)
    struct.pack_into("<6I", buf, 16, fmt, width, height, mips, flags, data_size)
    struct.pack_into("<Q", buf, 40, 0)
    buf[48:48 + data_size] = data
    struct.pack_into("<Q", buf, 48 + data_size, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_closed_mtmesh(xxh64, vertex_format=0):
    """Closed tetrahedron .mtmesh (4 tris, outward CCW, unit normals)."""
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)]

    def face_normal(a, b, c):
        u = tuple(b[k] - a[k] for k in range(3))
        v = tuple(c[k] - a[k] for k in range(3))
        n = (u[1] * v[2] - u[2] * v[1],
             u[2] * v[0] - u[0] * v[2],
             u[0] * v[1] - u[1] * v[0])
        ln = math.sqrt(sum(x * x for x in n)) or 1.0
        return tuple(x / ln for x in n)

    raw_tris = [(0, 2, 1), (0, 1, 3), (1, 2, 3), (2, 0, 3)]
    centroid = (0.25, 0.25, 0.25)
    tris = []
    normals = []
    for a, b, c in raw_tris:
        n = face_normal(positions[a], positions[b], positions[c])
        fc = tuple((positions[a][k] + positions[b][k] + positions[c][k]) / 3.0
                   for k in range(3))
        out = tuple(fc[k] - centroid[k] for k in range(3))
        if sum(n[k] * out[k] for k in range(3)) < 0:
            b, c = c, b
            n = tuple(-x for x in n)
        tris.append((a, b, c))
        normals.append(n)
    vert_n = []
    for i in range(4):
        acc = [0.0, 0.0, 0.0]
        for (a, b, c), n in zip(tris, normals):
            if i in (a, b, c):
                for k in range(3):
                    acc[k] += n[k]
        ln = math.sqrt(sum(x * x for x in acc)) or 1.0
        vert_n.append(tuple(x / ln for x in acc))

    vc = 4
    verts = bytearray()
    for i in range(vc):
        p = positions[i]
        n = vert_n[i]
        verts += struct.pack("<3f", *p)
        verts += struct.pack("<3bB",
                             int(n[0] * 127.0 + (0.5 if n[0] >= 0 else -0.5)),
                             int(n[1] * 127.0 + (0.5 if n[1] >= 0 else -0.5)),
                             int(n[2] * 127.0 + (0.5 if n[2] >= 0 else -0.5)), 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", 0.0, 0.0)
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", 0.0, 0.0)
            verts += struct.pack("<4B", 0, 0, 0, 0)
    idx = bytearray()
    for a, b, c in tris:
        idx += struct.pack("<3H", a, b, c)
    lod_count = 1
    flags = (1 if vertex_format == 0 else 0) | 0
    table_end = 64 + 16 * lod_count
    vert_off = _align16(table_end)
    idx_off = _align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vertex_format, vc, lod_count)
    struct.pack_into("<3f", buf, 32, 0.0, 0.0, 0.0)
    struct.pack_into("<3f", buf, 44, 1.0, 1.0, 1.0)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, len(tris) * 3, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_mtmesh_lods(xxh64, vertex_format=0, lods=None, flags_extra=0):
    """Build a .mtmesh v1 with a real multi-LOD table (canonical §13)."""
    if lods is None:
        lods = [(0, 3, 65536, 0)]
    vc = 3
    verts = bytearray()
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for i in range(vc):
        p = positions[i]
        verts += struct.pack("<3f", *p)
        verts += struct.pack("<3bB", 0, 0, 127, 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<4B", 0, 0, 0, 0)
    assert len(verts) == 32 * vc
    lod_count = len(lods)
    total_indices = sum(ic for _fi, ic, _r, _res in lods)
    idx = bytearray()
    for t in range(total_indices // 3):
        idx += struct.pack("<3H", 0, 1, 2)
    idx += b"\x00" * (total_indices * 2 - len(idx))
    flags = (1 if vertex_format == 0 else 0) | (2 if lod_count > 1 else 0) | flags_extra
    table_end = 64 + 16 * lod_count
    vert_off = _align16(table_end)
    idx_off = _align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vertex_format, vc, lod_count)
    struct.pack_into("<3f", buf, 32, 0.0, 0.0, 0.0)
    struct.pack_into("<3f", buf, 44, 1.0, 1.0, 0.0)
    struct.pack_into("<II", buf, 56, 64, 0)
    for k, (fi, ic, ratio, res) in enumerate(lods):
        struct.pack_into("<4I", buf, 64 + 16 * k, fi, ic, ratio, res)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def fix_mtmesh_hash(xxh64, b):
    struct.pack_into("<Q", b, len(b) - 8, xxh64(bytes(b[:-8]), 0))


def read_mesh_bounds(assets_dir, mesh_refs):
    out = {}
    for ref in mesh_refs:
        rel = ref[len("mesh://"):] if ref.startswith("mesh://") else ref
        p = assets_dir / Path(*rel.split("/"))
        if p.is_file():
            b = p.read_bytes()
            if len(b) >= 56 and b[:8] == b"MTMSH\x00\x00\x00":
                out[ref] = (struct.unpack_from("<3f", b, 32),
                            struct.unpack_from("<3f", b, 44))
    return out


def parse_mtlvl_sections(data):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt, "elem_size": esz}
    return out


def _popcount8(m):
    return bin(m).count("1")


def doc_mesh_refs(doc):
    static_geo = sorted(doc.get("static_geometry") or [], key=lambda o: str(o.get("id", "")))
    props = sorted(doc.get("props") or [], key=lambda o: str(o.get("id", "")))
    colliders = sorted(doc.get("colliders") or [], key=lambda o: str(o.get("id", "")))
    usage = set()
    for sg in static_geo:
        usage.add(str(sg.get("mesh", "")))
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            usage.add(str(lm))
    for pr in props:
        usage.add(str(pr.get("mesh", "")))
    for co in colliders:
        if co.get("mesh"):
            usage.add(str(co["mesh"]))
    detail_cfg = (doc.get("world") or {}).get("detail_props")
    if isinstance(detail_cfg, dict):
        for rule in detail_cfg.get("rules") or []:
            if isinstance(rule, dict) and rule.get("mesh"):
                usage.add(str(rule["mesh"]))
    return sorted(usage)


def expand_grid_vis(data, secs, cell_count, voff):
    need = (cell_count + 7) // 8
    if voff == 0:
        out = bytearray(b"\xFF" * need)
        if cell_count & 7:
            out[-1] &= (1 << (cell_count & 7)) - 1
        return bytes(out)
    pvs = secs["PVSD"]
    pos = pvs["offset"] + voff
    end = pvs["offset"] + pvs["size"]
    out = bytearray()
    while len(out) < need:
        if pos + 2 > end:
            return None
        run = data[pos]
        bits = data[pos + 1]
        pos += 2
        if run == 0:
            return None
        out += bytes([bits]) * run
    if len(out) != need:
        return None
    if cell_count & 7:
        out[-1] &= (1 << (cell_count & 7)) - 1
    return bytes(out)


def check_grid_octree_structure(data, doc, label, require_hidden=False,
                                mesh_bounds=None):
    secs = parse_mtlvl_sections(data)
    for t in ("GRID", "SURF", "PROP", "OCTR"):
        check(t in secs, f"{label}: section {t} present")
    if not all(t in secs for t in ("GRID", "SURF", "PROP", "OCTR")):
        return
    flags = struct.unpack_from("<I", data, 16)[0]
    check((flags & 4) != 0, f"{label}: header GRID flag set")
    check(((flags >> 3) & 1) == (1 if "PVSD" in secs else 0),
          f"{label}: header PVSD flag matches section table")
    go = secs["GRID"]
    ox, oz, dim_x, dim_z, cell, cc, reserved = struct.unpack_from(
        "<ffIIfIQ", data, go["offset"])
    check(dim_x > 0 and dim_z > 0 and dim_x * dim_z == cc,
          f"{label}: GRID dims/cell_count consistent")
    check(go["count"] == cc and go["size"] == 32 + 16 * cc,
          f"{label}: GRID section count/size")
    check(reserved == 0 and cell > 0, f"{label}: GRID reserved/cell_size")
    surf_count = secs["SURF"]["count"]
    cells = []
    row_ok = True
    contig_ok = True
    range_ok = True
    cursor = 0
    for i in range(cc):
        cx, cz, fs, sc, voff = struct.unpack_from(
            "<hhIII", data, go["offset"] + 32 + 16 * i)
        cells.append((cx, cz, fs, sc, voff))
        if cx != i % dim_x or cz != i // dim_x:
            row_ok = False
        if fs != cursor:
            contig_ok = False
        if fs + sc > surf_count:
            range_ok = False
        cursor += sc
    check(row_ok, f"{label}: GRID cells cx/cz row-major")
    check(range_ok and contig_ok and cursor == surf_count,
          f"{label}: GRID cell ranges partition SURF")
    # PVS of cells
    vis_ok = True
    pad_ok = True
    self_ok = True
    sym_ok = True
    hidden = False
    any_pvs = False
    if "PVSD" in secs:
        pad_ok = data[secs["PVSD"]["offset"]] == 0
    bitsets = []
    for i, (_cx, _cz, _fs, _sc, voff) in enumerate(cells):
        if voff != 0:
            any_pvs = True
            if "PVSD" not in secs or voff >= secs["PVSD"]["size"]:
                vis_ok = False
                bitsets.append(None)
                continue
        b = expand_grid_vis(data, secs, cc, voff)
        if b is None:
            vis_ok = False
            bitsets.append(None)
            continue
        bitsets.append(b)
        if cc & 7 and b and (b[-1] >> (cc & 7)) != 0:
            pad_ok = False
    if any(b is not None for b in bitsets):
        if "PVSD" in secs and any_pvs:
            check(pad_ok, f"{label}: PVSD leading padding byte 0 and padding bits zero")
        check(vis_ok, f"{label}: grid PVS RLE valid")
        for i, b in enumerate(bitsets):
            if b is None:
                continue
            if not (b[i >> 3] & (1 << (i & 7))):
                self_ok = False
            for j in range(cc):
                bit = (b[j >> 3] >> (j & 7)) & 1
                if bit == 0:
                    hidden = True
                bj = bitsets[j]
                if bj is not None and ((bj[i >> 3] >> (i & 7)) & 1) != bit:
                    sym_ok = False
        check(self_ok, f"{label}: grid PVS cells see themselves")
        check(sym_ok, f"{label}: grid PVS symmetric")
        if require_hidden:
            check(hidden, f"{label}: grid PVS hides at least one cell pair")
    if "PVSD" not in secs:
        check(all(c[4] == 0 for c in cells), f"{label}: no PVSD means vis_offset 0")
    # SURF binding to grid cells
    static_geo = sorted(doc.get("static_geometry") or [], key=lambda o: str(o.get("id", "")))
    props = sorted(doc.get("props") or [], key=lambda o: str(o.get("id", "")))
    colliders = sorted(doc.get("colliders") or [], key=lambda o: str(o.get("id", "")))
    mesh_usage = set()
    for sg in static_geo:
        mesh_usage.add(str(sg.get("mesh", "")))
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            mesh_usage.add(str(lm))
    for pr in props:
        mesh_usage.add(str(pr.get("mesh", "")))
    for co in colliders:
        if co.get("mesh"):
            mesh_usage.add(str(co["mesh"]))
    detail_cfg = (doc.get("world") or {}).get("detail_props")
    if isinstance(detail_cfg, dict):
        for rule in detail_cfg.get("rules") or []:
            if isinstance(rule, dict) and rule.get("mesh"):
                mesh_usage.add(str(rule["mesh"]))
    mesh_refs_sorted = sorted(mesh_usage)
    ref_pos = {}
    for sg in static_geo:
        ref = str(sg.get("mesh", ""))
        if ref in ref_pos:
            continue
        tr = sg.get("transform") if isinstance(sg.get("transform"), dict) else {}
        p = tr.get("position") or [0.0, 0.0, 0.0]
        ref_pos[ref] = (float(p[0]), float(p[2]))
    # T-057: with --asset-dir a SURF is bound to the cell containing its
    # .mtmesh AABB centre; without assets it stays on the transform anchor.
    expected_by_cell = [[] for _ in range(cc)]
    for sg in static_geo:
        ref = str(sg.get("mesh", ""))
        if mesh_bounds is not None and ref in mesh_bounds:
            mn, mx = mesh_bounds[ref]
            px = (float(mn[0]) + float(mx[0])) * 0.5
            pz = (float(mn[2]) + float(mx[2])) * 0.5
        else:
            tr = sg.get("transform") if isinstance(sg.get("transform"), dict) else {}
            p = tr.get("position") or [0.0, 0.0, 0.0]
            px, pz = float(p[0]), float(p[2])
        cx = int(math.floor((px - ox) / cell))
        cz = int(math.floor((pz - oz) / cell))
        cx = min(max(cx, 0), dim_x - 1)
        cz = min(max(cz, 0), dim_z - 1)
        expected_by_cell[cz * dim_x + cx].append(str(sg.get("mesh", "")))
    bind_ok = surf_count == len(static_geo)
    for i, (_cx, _cz, fs, sc, _voff) in enumerate(cells):
        exp_refs = expected_by_cell[i]
        if len(exp_refs) != sc:
            bind_ok = False
            continue
        for k, exp_ref in enumerate(exp_refs):
            s = fs + k
            srec = struct.unpack_from("<IIH", data, secs["SURF"]["offset"] + 48 * s)
            mesh_id = srec[1]
            if mesh_id >= len(mesh_refs_sorted):
                bind_ok = False
                continue
            if mesh_refs_sorted[mesh_id] != exp_ref:
                bind_ok = False
    check(bind_ok, f"{label}: every SURF bound to its cell (AABB or anchor), "
                   f"no dupes/loss")
    # recursive OCTR
    oo = secs["OCTR"]
    oc = oo["count"]
    prop_count = secs["PROP"]["count"]
    nodes = []
    for i in range(oc):
        cx, cy, cz, half, fp, pc, mask, depth = struct.unpack_from(
            "<4fIHBB", data, oo["offset"] + 24 * i)
        nodes.append({"center": (cx, cy, cz), "half": half, "first": fp,
                      "count": pc, "mask": mask, "depth": depth})
    check(oc >= 1 and nodes[0]["depth"] == 0, f"{label}: OCTR has depth-0 root")
    bfs_ok = True
    geom_ok = True
    depth_ok = True
    cursor = 1
    for i, nd in enumerate(nodes):
        if i >= cursor:
            bfs_ok = False
        if nd["depth"] >= 8:
            depth_ok = False
        if nd["half"] <= 0:
            geom_ok = False
        if nd["first"] + nd["count"] > prop_count:
            geom_ok = False
        nchild = _popcount8(nd["mask"])
        if cursor + nchild > oc:
            bfs_ok = False
            break
        for bit in range(8):
            if not (nd["mask"] & (1 << bit)):
                continue
            ci = cursor
            cursor += 1
            ch = nodes[ci]
            if ci <= i or ch["depth"] != nd["depth"] + 1:
                bfs_ok = False
            if abs(ch["half"] - nd["half"] * 0.5) > 1e-4 * (1 + nd["half"]):
                geom_ok = False
            for ax in range(3):
                expect = nd["center"][ax] + (ch["half"] if (bit >> ax) & 1 else -ch["half"])
                if abs(ch["center"][ax] - expect) > 1e-4 * (1 + nd["half"]):
                    geom_ok = False
    check(bfs_ok and cursor == oc, f"{label}: OCTR BFS children contiguous/connected")
    check(geom_ok and depth_ok, f"{label}: OCTR child geometry/depth/prop bounds")
    # leaves cover PROP once, prop ids unique, props inside leaf cubes
    prop_ids = []
    prop_pos = []
    for i in range(prop_count):
        pid, _mesh = struct.unpack_from("<II", data, secs["PROP"]["offset"] + 80 * i)
        pos = struct.unpack_from("<3f", data, secs["PROP"]["offset"] + 80 * i + 12)
        prop_ids.append(pid)
        prop_pos.append(pos)
    check(sorted(prop_ids) == list(range(prop_count)),
          f"{label}: PROP ids unique 0..N-1")
    leaf_ok = True
    leaf_sum = 0
    next_prop = 0
    for nd in nodes:
        if nd["mask"] != 0:
            continue
        if nd["first"] != next_prop or nd["count"] > 8:
            leaf_ok = False
        next_prop += nd["count"]
        leaf_sum += nd["count"]
        for k in range(nd["count"]):
            idx = nd["first"] + k
            if idx >= prop_count:
                leaf_ok = False
                continue
            p = prop_pos[idx]
            for ax in range(3):
                if not (nd["center"][ax] - nd["half"] - 1e-3 <= p[ax] <=
                        nd["center"][ax] + nd["half"] + 1e-3):
                    leaf_ok = False
    check(leaf_ok and leaf_sum == prop_count and next_prop == prop_count,
          f"{label}: OCTR leaf ranges cover PROP without dupes/loss")
    return {"nodes": nodes, "cells": cells, "oc": oc, "cc": cc, "dim_x": dim_x,
            "dim_z": dim_z}


def collect_uris(node, scheme, out):
    if isinstance(node, str):
        if node.startswith(scheme + "://"):
            out.add(node)
    elif isinstance(node, dict):
        for v in node.values():
            collect_uris(v, scheme, out)
    elif isinstance(node, list):
        for v in node:
            collect_uris(v, scheme, out)


def fix_all_hashes(xxh64, b):
    nsec = struct.unpack_from("<I", b, 20)[0]
    ds = _align16(128 + 32 * nsec)
    struct.pack_into("<Q", b, 32, xxh64(bytes(b[ds:-8]), 0))
    struct.pack_into("<Q", b, 120, xxh64(bytes(b[:120]), 0))
    struct.pack_into("<Q", b, len(b) - 8, xxh64(bytes(b[:-8]), 0))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--json", required=True)
    ap.add_argument("--mlvl", required=True)
    ap.add_argument("--c-checker", default=None)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    json_path = Path(args.json).resolve()
    mlvl_path = Path(args.mlvl).resolve()
    checker = Path(args.c_checker).resolve() if args.c_checker else None

    with tempfile.TemporaryDirectory(prefix="mtlvl_test_") as td:
        tmp = Path(td)
        # 1. validate good
        r = run_tool(tool, ["validate", str(json_path), "--json"])
        check(r.returncode == 0, f"validate good exit 0 (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            check(isinstance(issues, list), "validate --json returns a JSON list")
            check(all(i.get("severity") != "error" for i in issues),
                  f"validate good has no errors: {issues[:3]}")
            warn_codes = {i.get("code") for i in issues if i.get("severity") == "warning"}
            check("G6" in warn_codes and "V-11" in warn_codes,
                  f"trimesh skip warnings reported for G6/V-11 (got {sorted(warn_codes)})")
            check(any(i.get("code") == "V-37" and i.get("severity") == "warning"
                      and "skipped" in i.get("message", "") for i in issues),
                  "V-37 explicit skip warning for mesh geometry")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate --json parse: {exc}")

        # report file
        rep = tmp / "report.json"
        r = run_tool(tool, ["validate", str(json_path), "--report", str(rep)])
        check(r.returncode == 0 and rep.exists(), "validate --report writes file")

        # 2. compile determinism + fixture equality
        c1 = tmp / "c1.mtlvl"
        c2 = tmp / "c2.mtlvl"
        r1 = run_tool(tool, ["compile", str(json_path), "-o", str(c1), "--force"])
        r2 = run_tool(tool, ["compile", str(json_path), "-o", str(c2), "--force"])
        check(r1.returncode == 0, f"compile 1 exit 0: {r1.stderr}")
        check(r2.returncode == 0, f"compile 2 exit 0: {r2.stderr}")
        b1 = c1.read_bytes() if c1.exists() else b""
        b2 = c2.read_bytes() if c2.exists() else b""
        fixture = mlvl_path.read_bytes()
        check(len(b1) > 0, "compile produced non-empty output")
        check(b1 == b2, "compile deterministic (two runs byte-equal)")
        check(b1 == fixture, "compile output equals committed fixture .mtlvl")
        check(len(fixture) == 15816, f"fixture size 15816 (got {len(fixture)})")

        # overwrite protection without --force
        r = run_tool(tool, ["compile", str(json_path), "-o", str(c1)])
        check(r.returncode == 3, f"compile existing without --force exit 3 (got {r.returncode})")

        # 3. info
        r = run_tool(tool, ["info", str(mlvl_path), "--json"])
        check(r.returncode == 0, f"info exit 0: {r.stderr}")
        try:
            info = json.loads(r.stdout)
            check(info["version"] == 1, "info version 1")
            check(info["section_count"] == 17, f"info section_count 17 (got {info['section_count']})")
            check(info["content_hash"] == "0x7a2a3b5f73850db7",
                  f"info content_hash golden (got {info['content_hash']})")
            check(info["source_hash"] == "0xe60c85054bfe1557",
                  f"info source_hash golden (got {info['source_hash']})")
            check(all(info["checks"].values()), f"info hash checks OK: {info['checks']}")
            tags = [s["tag"] for s in info["sections"]]
            for t in ("INFO", "STRT", "MATL", "MESI", "SURF", "PVSD", "GRID", "PROP", "OCTR",
                      "GATE", "CKPT", "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG"):
                check(t in tags, f"section {t} present")
            prev = 0
            ok_align = True
            for s in info["sections"]:
                if s["offset"] % 16 != 0 or s["offset"] <= prev:
                    ok_align = False
                prev = s["offset"]
            check(ok_align, "section offsets 16-aligned and increasing")
        except Exception as exc:  # noqa: BLE001
            check(False, f"info --json parse: {exc}")

        # 4. check-source
        r = run_tool(tool, ["check-source", str(json_path), str(mlvl_path)])
        check(r.returncode == 0, f"check-source good exit 0: {r.stdout}{r.stderr}")
        doc = json.loads(json_path.read_text(encoding="utf-8"))
        mod = copy.deepcopy(doc)
        mod["meta"]["license"] = "MIT"
        mod_path = tmp / "mod_license.json"
        mod_path.write_text(json.dumps(mod, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        r = run_tool(tool, ["validate", str(mod_path), "--json"])
        check(r.returncode == 0, f"validate modified license exit 0 (got {r.returncode})")
        r = run_tool(tool, ["check-source", str(mod_path), str(mlvl_path)])
        check(r.returncode == 1, f"check-source mismatch exit 1 (got {r.returncode})")
        c3 = tmp / "c3.mtlvl"
        r = run_tool(tool, ["compile", str(mod_path), "-o", str(c3), "--force"])
        check(r.returncode == 0, f"compile modified license exit 0: {r.stderr}")
        if c3.exists():
            r = run_tool(tool, ["info", str(c3), "--json"])
            info3 = json.loads(r.stdout)
            check(info3["content_hash"] == "0x7a2a3b5f73850db7",
                  "license change keeps content_hash (not compiled)")
            check(info3["source_hash"] != "0xe60c85054bfe1557",
                  "license change alters source_hash")
            r = run_tool(tool, ["check-source", str(mod_path), str(c3)])
            check(r.returncode == 0, "check-source new binary exit 0")

        # 5. bad validations
        bad_cases = []

        def add_case(name, mutate, code, want_exit=1):
            d = copy.deepcopy(doc)
            mutate(d)
            p = tmp / f"bad_{name}.json"
            p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
            bad_cases.append((name, p, code, want_exit))

        add_case("unknown_key", lambda d: d.__setitem__("bogus", 1), "V-01")
        add_case("dup_id", lambda d: d["props"][1].__setitem__("id", d["props"][0]["id"]), "V-02")
        add_case("gate_ckpt", lambda d: d["gates"][0].__setitem__("checkpoint", 99), "V-03")
        add_case("pass_dir", lambda d: d["gates"][1].__setitem__("pass_direction", [0.0, 0.0, 1.0]), "G3")
        add_case("neg_scale",
                 lambda d: d["static_geometry"][0].setdefault("transform", {})
                 .__setitem__("scale", [-1.0, 1.0, 1.0]), "V-35")
        add_case("bad_quat",
                 lambda d: d["gates"][0]["transform"].__setitem__("rotation", [0.0, -0.7, 0.0, 0.4]),
                 "V-36")
        add_case("bad_path",
                 lambda d: d["static_geometry"][0].__setitem__(
                     "mesh", "mesh://levels/../evil.mtmesh"), "V-33")
        add_case("bad_nav", lambda d: d["nav"]["edges"][0].__setitem__("b", 99), "V-03")

        def add_dynamic_props(d):
            props = d["props"]
            i = 0
            while sum(1 for p in props if p.get("static", True) is False) <= 24:
                clone = copy.deepcopy(props[0])
                clone["id"] = f"pr_dyn_clone_{i}"
                clone["static"] = False
                props.append(clone)
                i += 1
        add_case("budget_props", add_dynamic_props, "V-30", want_exit=2)

        def find_gate(d, gid):
            return next(g for g in d["gates"] if g["id"] == gid)

        def norm3(v):
            n = math.sqrt(sum(c * c for c in v))
            return [c / n for c in v]

        def add_test_box(d, cid, pos, half):
            d["colliders"].append({
                "id": cid,
                "type": "box",
                "transform": {"position": pos},
                "half_extents": half,
                "material": {"surface": "concrete"},
                "flags": ["solid"],
            })

        def mut_g6(d):
            g = find_gate(d, "gate_02")
            p = g["transform"]["position"]
            dv = norm3(g["pass_direction"])
            add_test_box(d, "col_test_g6",
                         [p[i] + dv[i] * 4.0 for i in range(3)], [0.4, 0.4, 0.4])
        add_case("g6_corridor", mut_g6, "G6")

        add_case("g8_width", lambda d: find_gate(d, "gate_01")["inner_size"]
                 .__setitem__("width_m", 0.6), "G8")
        add_case("g9_height", lambda d: find_gate(d, "gate_01")["inner_size"]
                 .__setitem__("height_m", 8.0), "G9")

        def mut_g9_tilt(d):
            g = find_gate(d, "gate_01")
            g["transform"]["rotation"] = [0.45813, -0.346915, 0.200291, 0.793505]
            g["pass_direction"] = [0.367038, 0.866025, -0.339533]
        add_case("g9_tilt", mut_g9_tilt, "G9")

        def mut_v11(d):
            pos = list(d["spawn_points"][0]["transform"]["position"])
            add_test_box(d, "col_test_v11", pos, [0.5, 0.5, 0.5])
        add_case("v11_spawn", mut_v11, "V-11")

        def mut_v12_block(d):
            sp = d["spawn_points"][0]["transform"]["position"]
            cp = d["checkpoints"][0]["transform"]["position"]
            mid = [(sp[i] + cp[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v12", mid, [0.5, 2.0, 0.5])
        add_case("v12_blocked", mut_v12_block, "V-12")

        def mut_v12_frustum(d):
            d["spawn_points"][0]["transform"]["rotation"] = [0.0, 0.4617, 0.0, 0.8870]
        add_case("v12_frustum", mut_v12_frustum, "V-12")

        def mut_v21(d):
            cp = next(c for c in d["checkpoints"] if c["index"] == 2)
            cp["transform"]["position"][1] = 70.0
        add_case("v21_climb", mut_v21, "V-21")

        def mut_v39(d):
            nodes = {nd["id"]: nd["position"] for nd in d["nav"]["nodes"]}
            a, b = nodes[5], nodes[6]
            mid = [(a[i] + b[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v39", mid, [0.4, 0.4, 0.4])
        add_case("v39_nav_edge", mut_v39, "V-39")

        def mut_v37(d):
            src = next(c for c in d["colliders"] if c["id"] == "col_container_00")
            dup = copy.deepcopy(src)
            dup["id"] = "col_test_v37_dup"
            d["colliders"].append(dup)
        add_case("v37_duplicate", mut_v37, "V-37")

        for name, p, code, want_exit in bad_cases:
            r = run_tool(tool, ["validate", str(p), "--json"])
            check(r.returncode == want_exit,
                  f"validate {name} exit {want_exit} (got {r.returncode}): {r.stderr}")
            try:
                issues = json.loads(r.stdout)
                codes = find_codes(issues)
                check(code in codes, f"validate {name} reports {code} (got {sorted(codes)})")
            except Exception as exc:  # noqa: BLE001
                check(False, f"validate {name} JSON parse: {exc}")

        # V-20: direct CP->CP segment blocked by a new obstacle
        def mut_v20(d):
            cp0 = d["checkpoints"][0]["transform"]["position"]
            cp1 = d["checkpoints"][1]["transform"]["position"]
            mid = [(cp0[i] + cp1[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v20", mid, [2.0, 2.0, 2.0])
        d = copy.deepcopy(doc)
        mut_v20(d)
        p20 = tmp / "v20_blocked.json"
        p20.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n",
                       encoding="utf-8")
        r = run_tool(tool, ["validate", str(p20), "--json"])
        check(r.returncode == 0,
              f"validate v20_blocked exit 0 (heuristic warning) (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            v20_hits = [i for i in issues if i.get("code") == "V-20"
                        and "col_test_v20" in i.get("message", "")]
            check(bool(v20_hits), "validate v20_blocked reports V-20 for col_test_v20")
            check(all(i.get("severity") == "warning" for i in v20_hits),
                  "V-20 obstruction is reported as warning")
            check(any("at t=" in i.get("message", "") for i in v20_hits),
                  "V-20 message includes collider id and t")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate v20_blocked JSON parse: {exc}")

        # V-21: exactly one violation is allowed (<= 1 per research table)
        def mut_v21_one(d):
            cp = next(c for c in d["checkpoints"] if c["index"] == 3)
            cp["transform"]["position"][1] = 42.2
        d = copy.deepcopy(doc)
        mut_v21_one(d)
        p21 = tmp / "v21_single_violation.json"
        p21.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n",
                       encoding="utf-8")
        r = run_tool(tool, ["validate", str(p21), "--json"])
        check(r.returncode == 0,
              f"validate v21 single violation exit 0 (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            check(not any(i.get("code") == "V-21" and i.get("severity") == "error"
                          for i in issues),
                  "V-21 exactly one violation is not an error")
            check(any(i.get("code") == "V-21" and i.get("severity") == "warning"
                      for i in issues),
                  "V-21 exactly one violation reported as warning")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate v21_single JSON parse: {exc}")

        # compile invalid input: exit 1, no output file
        bad_dup = tmp / "bad_dup_id.json"
        out_bad = tmp / "should_not_exist.mtlvl"
        r = run_tool(tool, ["compile", str(bad_dup), "-o", str(out_bad), "--force"])
        check(r.returncode == 1, f"compile bad input exit 1 (got {r.returncode})")
        check(not out_bad.exists(), "compile bad input does not create output file")

        # 7. asset sections MESD/TEXI/TEXD/LMPI/LMPD (T-025)
        sys.path.insert(0, str(tool.parent))
        import mtlvl_hash  # noqa: E402
        xxh64 = mtlvl_hash.xxh64
        import importlib.util  # noqa: E402
        spec = importlib.util.spec_from_file_location("mtlvl_build_mod", tool)
        tool_mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool_mod)

        assets = tmp / "assets"
        asset_doc = copy.deepcopy(doc)
        asset_doc["meta"]["thumbnail"] = "tex://textures/test_tex.mttex"
        mesh_refs = set()
        tex_refs = set()
        collect_uris(asset_doc, "mesh", mesh_refs)
        collect_uris(asset_doc, "tex", tex_refs)
        tex_refs = sorted(t for t in tex_refs if t.lower().endswith(".mttex"))
        check(len(mesh_refs) > 0 and tex_refs == ["tex://textures/test_tex.mttex"],
              "asset clone references meshes and one .mttex")
        prop_meshes = {str(p.get("mesh")) for p in asset_doc.get("props", [])}
        static_meshes = {str(sg.get("mesh")) for sg in asset_doc.get("static_geometry", [])}
        trimesh_meshes = {
            str(c.get("mesh")) for c in asset_doc.get("colliders", [])
            if isinstance(c, dict) and c.get("type") == "trimesh" and c.get("mesh")
        }
        for ref in sorted(mesh_refs):
            rel = ref[len("mesh://"):]
            p = assets / Path(*rel.split("/"))
            p.parent.mkdir(parents=True, exist_ok=True)
            vfmt = 1 if (ref in prop_meshes and ref not in static_meshes) else 0
            if ref in trimesh_meshes:
                p.write_bytes(build_closed_mtmesh(xxh64, vertex_format=vfmt))
            else:
                p.write_bytes(build_mtmesh(xxh64, vertex_format=vfmt))
        expected_tri_count = len(mesh_refs) + 3 * len(trimesh_meshes)
        for ref in tex_refs:
            rel = ref[len("tex://"):]
            p = assets / Path(*rel.split("/"))
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(build_mttex(xxh64, width=64, height=64, fmt=2, mips=1, flags=1))
        asset_mesh_bounds = read_mesh_bounds(assets, sorted(mesh_refs))

        bake_surfs = 0
        for sg in asset_doc.get("static_geometry", []):
            m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
            lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
            if str(m.get("variant", "")) == "lightmap" and str(lm.get("mode", "bake")) == "bake":
                bake_surfs += 1
        check(bake_surfs > 0, "asset clone has lightmap bake surfaces")
        asset_json = tmp / "asset_level.json"
        asset_json.write_text(json.dumps(asset_doc, ensure_ascii=False, indent=2) + "\n",
                              encoding="utf-8")
        r = run_tool(tool, ["validate", str(asset_json), "--json"])
        check(r.returncode == 0, f"validate asset clone exit 0 (got {r.returncode}): {r.stderr}")

        a1 = tmp / "asset1.mtlvl"
        a2 = tmp / "asset2.mtlvl"
        cargs = ["--asset-dir", str(assets), "--synthetic-lightmaps", "--force"]
        r1 = run_tool(tool, ["compile", str(asset_json), "-o", str(a1)] + cargs)
        r2 = run_tool(tool, ["compile", str(asset_json), "-o", str(a2)] + cargs)
        check(r1.returncode == 0, f"asset compile 1 exit 0: {r1.stdout}{r1.stderr}")
        check(r2.returncode == 0, f"asset compile 2 exit 0: {r2.stdout}{r2.stderr}")
        ab1 = a1.read_bytes() if a1.exists() else b""
        ab2 = a2.read_bytes() if a2.exists() else b""
        check(len(ab1) > len(fixture), "asset compile produced larger file")
        check(ab1 == ab2, "asset compile deterministic (two runs byte-equal)")

        r = run_tool(tool, ["check-source", str(asset_json), str(a1)])
        check(r.returncode == 0, f"asset check-source exit 0: {r.stdout}{r.stderr}")
        r = run_tool(tool, ["info", str(a1), "--json"])
        check(r.returncode == 0, f"asset info exit 0: {r.stderr}")
        ainfo = json.loads(r.stdout) if r.stdout else {}
        check(all(ainfo.get("checks", {}).values()), f"asset info checks OK: {ainfo.get('checks')}")
        check(ainfo.get("mesh_count") == len(mesh_refs),
              f"asset mesh_count {len(mesh_refs)} (got {ainfo.get('mesh_count')})")
        check(ainfo.get("texture_count") == 1,
              f"asset texture_count 1 (got {ainfo.get('texture_count')})")
        check(ainfo.get("tri_count") == expected_tri_count,
              f"asset tri_count {expected_tri_count} (got {ainfo.get('tri_count')})")
        check(ainfo.get("lightmap_count") == bake_surfs,
              f"asset lightmap_count {bake_surfs} (got {ainfo.get('lightmap_count')})")
        check(ainfo.get("geometry_bytes", 0) > 0, "asset info geometry_bytes > 0")
        check(ainfo.get("texture_bytes", 0) > 0, "asset info texture_bytes > 0")
        check(ainfo.get("lightmap_bytes", 0) == bake_surfs * 256 * 256 * 2,
              "asset info lightmap_bytes == pages * 256x256x2")
        atags = [s["tag"] for s in ainfo.get("sections", [])]
        for t in ("MESD", "TEXI", "TEXD", "LMPI", "LMPD"):
            check(t in atags, f"asset section {t} present")
        order = ["MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD", "SURF"]
        present_order = [t for t in order if t in atags]
        idxs = [atags.index(t) for t in present_order]
        check(idxs == sorted(idxs), f"asset section order canonical: {present_order}")
        check(atags == sorted(atags, key=lambda t: (
            ["INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD",
             "SURF", "BSPL", "LEAF", "PVSD", "GRID", "PROP", "OCTR", "GATE", "CKPT",
             "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG"].index(t))),
            "asset sections follow canonical TAG_ORDER")
        secmap = {s["tag"]: s for s in ainfo.get("sections", [])}
        for s in ainfo.get("sections", []):
            check(s["offset"] % 16 == 0, f"asset section {s['tag']} 16-aligned")
        # internal block alignment/bounds
        mesi = secmap["MESI"]
        mesd = secmap["MESD"]
        for i in range(mesi["count"]):
            base = mesi["offset"] + 64 * i
            vc, ic = struct.unpack_from("<II", ab1, base + 8)
            voff, ioff = struct.unpack_from("<QQ", ab1, base + 16)
            check(vc > 0 and ic > 0 and ic % 3 == 0, f"MESI[{i}] counts")
            check(voff % 16 == 0 and ioff % 16 == 0, f"MESI[{i}] offsets 16-aligned")
            check(voff + vc * 32 <= mesd["size"] and ioff + ic * 2 <= mesd["size"],
                  f"MESI[{i}] blocks inside MESD")
        texi = secmap["TEXI"]
        texd = secmap["TEXD"]
        for i in range(texi["count"]):
            base = texi["offset"] + 40 * i
            doff = struct.unpack_from("<Q", ab1, base + 24)[0]
            dsz = struct.unpack_from("<I", ab1, base + 32)[0]
            check(doff % 16 == 0, "TEXI data 16-aligned")
            check(doff + dsz <= texd["size"] and dsz == 2048, "TEXI block inside TEXD")
        lmpi = secmap["LMPI"]
        lmpd = secmap["LMPD"]
        page_len = 256 * 256 * 2
        for i in range(lmpi["count"]):
            base = lmpi["offset"] + 32 * i
            pid, w, h, fmt_lm = struct.unpack_from("<4I", ab1, base)
            doff = struct.unpack_from("<Q", ab1, base + 16)[0]
            dsz, over = struct.unpack_from("<II", ab1, base + 24)
            check(pid == i and w == 256 and h == 256 and fmt_lm == 0, "LMPI entry fields")
            check(over == 512 and dsz == page_len, "LMPI overbright/data_size")
            check(doff % 16 == 0 and doff + dsz <= lmpd["size"], "LMPI block inside LMPD")

        # C loader/full unit test with base fixture + synthetic asset level
        if checker is not None and checker.exists():
            r = run_checker_args(checker, [mlvl_path, a1])
            check(r.returncode == 0 and "fails=0" in r.stdout,
                  f"C loader asset unit test PASS (got {r.returncode}): {r.stdout[-400:]}{r.stderr}")
            r = run_checker(checker, a1)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C check asset level OK: {r.stdout}{r.stderr}")

            def check_c_rejects(mut_bytes, label):
                mp = tmp / f"mut_{label}.mtlvl"
                mp.write_bytes(mut_bytes)
                rr = run_checker(checker, mp)
                check(rr.returncode != 0, f"C loader rejects {label}")

            mut = bytearray(ab1)
            struct.pack_into("<I", mut, secmap["TEXI"]["offset"] + 4, 9)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "bad_texture_format")

            mut = bytearray(ab1)
            m0 = secmap["MESI"]
            voff0, ioff0 = struct.unpack_from("<QQ", ab1, m0["offset"] + 16)
            idx_pos = secmap["MESD"]["offset"] + ioff0
            struct.pack_into("<H", mut, idx_pos, 0xFFFF)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "mesh_index_out_of_range")

            mut = bytearray(ab1)
            lm_off = secmap["LMPI"]["offset"]
            doff0 = struct.unpack_from("<Q", ab1, lm_off + 16)[0]
            struct.pack_into("<Q", mut, lm_off + 16, doff0 + 1)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "misaligned_lightmap")

        # negative asset resolution/format/budget cases
        missing_dir = tmp / "assets_missing"
        shutil.copytree(assets, missing_dir)
        some_mesh = sorted(mesh_refs)[0]
        (missing_dir / Path(*some_mesh[len("mesh://"):].split("/"))).unlink()
        out_missing = tmp / "out_missing.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_missing), "--force",
                            "--asset-dir", str(missing_dir)])
        check(r.returncode == 3, f"missing asset exit 3 (got {r.returncode}): {r.stderr}")
        check(not out_missing.exists(), "missing asset creates no output")
        check("MT-E-IO-NOTFOUND" in r.stderr, "missing asset error tag")

        bad_dir = tmp / "assets_badmagic"
        shutil.copytree(assets, bad_dir)
        bad_mesh_path = bad_dir / Path(*some_mesh[len("mesh://"):].split("/"))
        bad_bytes = bytearray(bad_mesh_path.read_bytes())
        bad_bytes[0:8] = b"BADMAGIC"
        bad_mesh_path.write_bytes(bytes(bad_bytes))
        out_badmagic = tmp / "out_badmagic.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badmagic), "--force",
                            "--asset-dir", str(bad_dir)])
        check(r.returncode == 1, f"bad mtmesh magic exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badmagic.exists(), "bad mtmesh magic creates no output")

        lake_dir = tmp / "assets_badindex"
        shutil.copytree(assets, lake_dir)
        good_mesh_bytes = (lake_dir / Path(*some_mesh[len("mesh://"):].split("/"))).read_bytes()
        gb = bytearray(good_mesh_bytes)
        vc_f = struct.unpack_from("<I", gb, 24)[0]
        lod_c = struct.unpack_from("<I", gb, 28)[0]
        voff_f = _align16(64 + 16 * lod_c)
        ioff_f = _align16(voff_f + vc_f * 32)
        struct.pack_into("<H", gb, ioff_f, 0xFFFE)
        struct.pack_into("<Q", gb, len(gb) - 8, xxh64(bytes(gb[:-8]), 0))
        (lake_dir / Path(*some_mesh[len("mesh://"):].split("/"))).write_bytes(bytes(gb))
        out_badidx = tmp / "out_badidx.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badidx), "--force",
                            "--asset-dir", str(lake_dir)])
        check(r.returncode == 1, f"bad mtmesh index exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badidx.exists(), "bad mtmesh index creates no output")

        badtex_dir = tmp / "assets_badtex"
        shutil.copytree(assets, badtex_dir)
        tex_rel = tex_refs[0][len("tex://"):]
        tex_path = badtex_dir / Path(*tex_rel.split("/"))
        tb = bytearray(tex_path.read_bytes())
        tb[-1] ^= 0xFF
        tex_path.write_bytes(bytes(tb))
        out_badtex = tmp / "out_badtex.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badtex), "--force",
                            "--asset-dir", str(badtex_dir)])
        check(r.returncode == 1, f"bad mttex hash exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badtex.exists(), "bad mttex hash creates no output")

        # budget: >16 synthetic lightmap pages -> exit 2, no output
        budget_doc = copy.deepcopy(asset_doc)
        bake_template = next(sg for sg in budget_doc["static_geometry"]
                             if str((sg.get("material") or {}).get("variant", "")) == "lightmap")
        extra = 0
        while bake_surfs + extra <= 16:
            clone = copy.deepcopy(bake_template)
            clone["id"] = f"sg_budget_lm_{extra}"
            budget_doc["static_geometry"].append(clone)
            extra += 1
        budget_json = tmp / "budget_lm.json"
        budget_json.write_text(json.dumps(budget_doc, ensure_ascii=False, indent=2) + "\n",
                               encoding="utf-8")
        out_budget = tmp / "out_budget.mtlvl"
        r = run_tool(tool, ["compile", str(budget_json), "-o", str(out_budget), "--force",
                            "--asset-dir", str(assets), "--synthetic-lightmaps"])
        check(r.returncode == 2, f"synthetic lightmap budget exit 2 (got {r.returncode}): {r.stderr}")
        check(not out_budget.exists(), "budget error creates no output")

        # resolver escapes asset-dir are rejected even without JSON validation
        for bad_uri in ("mesh://../evil.mtmesh", "mesh://a\\b.mtmesh",
                        "mesh:///abs.mtmesh", "mesh://a//b.mtmesh"):
            tiny = {"meta": {"id": "x"}, "static_geometry": [
                {"id": "sg", "mesh": bad_uri, "material": {"id": "m"}}]}
            try:
                tool_mod.compile_level(tiny, 0, asset_dir=assets)
                check(False, f"resolver rejects {bad_uri}")
            except tool_mod.CompileError:
                check(True, f"resolver rejects {bad_uri}")

        # 5b. synthetic bsp level: BSPL/LEAF/PVSD (T-027)
        bsp_doc = copy.deepcopy(doc)
        bsp_doc["world"]["geometry_mode"] = "bsp"
        bsp_doc["world"]["bsp"] = {
            "max_leaf_size_m": 32.0,
            "min_plane_thickness_m": 0.125,
            "pvs_compress": "rle",
            "max_leafs": 32,
        }
        bsp_json = tmp / "bsp_level.json"
        bsp_json.write_text(json.dumps(bsp_doc, ensure_ascii=False, indent=2) + "\n",
                            encoding="utf-8")
        r = run_tool(tool, ["validate", str(bsp_json), "--json"])
        check(r.returncode == 0, f"validate bsp clone exit 0 (got {r.returncode}): {r.stderr}")
        if r.returncode == 0:
            bissues = json.loads(r.stdout)
            check(all(i.get("severity") != "error" for i in bissues),
                  f"validate bsp clone has no errors: {bissues[:3]}")

        bsp1 = tmp / "bsp1.mtlvl"
        bsp2 = tmp / "bsp2.mtlvl"
        r1 = run_tool(tool, ["compile", str(bsp_json), "-o", str(bsp1), "--force"])
        r2 = run_tool(tool, ["compile", str(bsp_json), "-o", str(bsp2), "--force"])
        check(r1.returncode == 0, f"bsp compile 1 exit 0: {r1.stdout}{r1.stderr}")
        check(r2.returncode == 0, f"bsp compile 2 exit 0: {r2.stdout}{r2.stderr}")
        bsp_bytes = bsp1.read_bytes() if bsp1.exists() else b""
        bsp_bytes2 = bsp2.read_bytes() if bsp2.exists() else b""
        check(len(bsp_bytes) > 0, "bsp compile produced non-empty file")
        check(bsp_bytes == bsp_bytes2, "bsp compile deterministic (two runs byte-equal)")
        check(bsp_bytes != fixture, "bsp compile differs from grid fixture")
        r = run_tool(tool, ["check-source", str(bsp_json), str(bsp1)])
        check(r.returncode == 0, f"bsp check-source exit 0: {r.stdout}{r.stderr}")
        r = run_tool(tool, ["info", str(bsp1), "--json"])
        check(r.returncode == 0, f"bsp info exit 0: {r.stderr}")
        binfo = json.loads(r.stdout) if r.stdout else {}
        check(all(binfo.get("checks", {}).values()), f"bsp info checks OK: {binfo.get('checks')}")
        check((binfo.get("flags", 0) & 1) != 0, "bsp header LE flag set")
        check((binfo.get("flags", 0) & 8) != 0, "bsp header PVSD flag set")
        check((binfo.get("flags", 0) & 4) == 0, "bsp header GRID flag clear")
        btags = [s["tag"] for s in binfo.get("sections", [])]
        for t in ("BSPL", "LEAF", "PVSD"):
            check(t in btags, f"bsp section {t} present")
        check("GRID" not in btags, "bsp level omits GRID section")
        if all(t in btags for t in ("BSPL", "LEAF", "PVSD")):
            check(btags.index("BSPL") < btags.index("LEAF") < btags.index("PVSD"),
                  "bsp sections follow canonical order")
        bsecmap = {s["tag"]: s for s in binfo.get("sections", [])}
        boff = bsecmap.get("BSPL", {}).get("offset", 0)
        loff = bsecmap.get("LEAF", {}).get("offset", 0)
        poff = bsecmap.get("PVSD", {}).get("offset", 0)
        bcnt = bsecmap.get("BSPL", {}).get("count", 0)
        lcnt = bsecmap.get("LEAF", {}).get("count", 0)
        psz = bsecmap.get("PVSD", {}).get("size", 0)
        check(bsecmap.get("BSPL", {}).get("elem_size") == 32, "BSPL elem_size 32")
        check(bsecmap.get("LEAF", {}).get("elem_size") == 48, "LEAF elem_size 48")
        check(bsecmap.get("PVSD", {}).get("elem_size") == 0, "PVSD variable elem_size 0")
        check(2 <= lcnt <= 32, f"bsp leaf count {lcnt} within max_leafs")
        check(bcnt == 2 * lcnt - 1, f"BSPL count {bcnt} == 2*leaves-1")
        check(psz > 0 and psz % 2 == 0, "PVSD size positive and even")
        surf_count = bsecmap.get("SURF", {}).get("count", 0)
        if boff and loff and poff and bcnt > 0 and lcnt > 0:
            leaf_refs = 0
            internal = 0
            for i in range(bcnt):
                base = boff + 32 * i
                plane = struct.unpack_from("<4f", bsp_bytes, base)
                check(all(math.isfinite(x) for x in plane), f"BSPL[{i}] plane finite")
                nlen2 = plane[0] ** 2 + plane[1] ** 2 + plane[2] ** 2
                check(0.99 <= nlen2 <= 1.01, f"BSPL[{i}] unit normal")
                front, back, li, reserved = struct.unpack_from("<iiII", bsp_bytes, base + 16)
                check(reserved == 0, f"BSPL[{i}] reserved == 0")
                check(front == -1 or 0 <= front < bcnt, f"BSPL[{i}] front in range")
                check(back == -1 or 0 <= back < bcnt, f"BSPL[{i}] back in range")
                check(front != i and back != i, f"BSPL[{i}] no self reference")
                if li != 0xFFFFFFFF:
                    leaf_refs += 1
                    check(li < lcnt, f"BSPL[{i}] leaf_index in range")
                    check(front == -1 and back == -1, f"BSPL[{i}] leaf entry no children")
                else:
                    internal += 1
                    check(front != -1 or back != -1, f"BSPL[{i}] internal node has child")
            check(leaf_refs == lcnt, "BSPL references every leaf once")
            check(internal == lcnt - 1, "BSPL internal count == leaves-1")
            need_bytes = (lcnt + 7) // 8
            bitsets = []
            surf_total = 0
            expected_first = 0
            for i in range(lcnt):
                base = loff + 48 * i
                first_s, sc, mn0, mn1, mn2, mx0, mx1, mx2, pvs_off, pvs_sz, cluster, lflags = \
                    struct.unpack_from("<II3f3fIIII", bsp_bytes, base)
                check(first_s == expected_first,
                      f"LEAF[{i}] contiguous first_surface {first_s} == {expected_first}")
                check(first_s + sc <= surf_count, f"LEAF[{i}] surface range in SURF")
                expected_first += sc
                surf_total += sc
                check(mn0 <= mx0 and mn1 <= mx1 and mn2 <= mx2, f"LEAF[{i}] mins <= maxs")
                check((lflags & ~7) == 0, f"LEAF[{i}] flags reserved bits zero")
                check(pvs_sz > 0 and pvs_sz % 2 == 0, f"LEAF[{i}] pvs_size valid")
                check(pvs_off + pvs_sz <= psz, f"LEAF[{i}] pvs range in PVSD")
                expanded = bytearray()
                sum_run = 0
                for k in range(0, pvs_sz, 2):
                    run = bsp_bytes[poff + pvs_off + k]
                    val = bsp_bytes[poff + pvs_off + k + 1]
                    check(run != 0, f"LEAF[{i}] RLE run_len != 0")
                    if run == 0:
                        break
                    sum_run += run
                    expanded += bytes([val]) * run
                check(sum_run == need_bytes,
                      f"LEAF[{i}] RLE sum {sum_run} == ceil(leaf_count/8) {need_bytes}")
                check(len(expanded) == need_bytes, f"LEAF[{i}] RLE expands to bitset size")
                if len(expanded) == need_bytes:
                    check((expanded[i >> 3] & (1 << (i & 7))) != 0, f"LEAF[{i}] sees itself")
                    if (lcnt & 7) != 0:
                        mask = (1 << (lcnt & 7)) - 1
                        check((expanded[-1] & ~mask) == 0, f"LEAF[{i}] padding bits zero")
                    bitsets.append(bytes(expanded))
            check(surf_total == surf_count, "leaf surface ranges cover SURF")
            if len(bitsets) == lcnt:
                sym_ok = True
                for i in range(lcnt):
                    for j in range(lcnt):
                        bi = (bitsets[i][j >> 3] >> (j & 7)) & 1
                        bj = (bitsets[j][i >> 3] >> (i & 7)) & 1
                        if bi != bj:
                            sym_ok = False
                check(sym_ok, "PVS bitsets are symmetric")

        # pvs_compress="none" still uses canonical RLE pairs (run_len=1)
        bsp_none_doc = copy.deepcopy(bsp_doc)
        bsp_none_doc["world"]["bsp"]["pvs_compress"] = "none"
        bsp_none_json = tmp / "bsp_none.json"
        bsp_none_json.write_text(json.dumps(bsp_none_doc, ensure_ascii=False, indent=2) + "\n",
                                 encoding="utf-8")
        bsp_none = tmp / "bsp_none.mtlvl"
        r = run_tool(tool, ["compile", str(bsp_none_json), "-o", str(bsp_none), "--force"])
        check(r.returncode == 0, f"bsp pvs_compress=none compile exit 0: {r.stderr}")
        if bsp_none.exists():
            r = run_tool(tool, ["info", str(bsp_none), "--json"])
            bninfo = json.loads(r.stdout) if r.stdout else {}
            bnsmap = {s["tag"]: s for s in bninfo.get("sections", [])}
            if "PVSD" in bnsmap and "LEAF" in bnsmap:
                bn = bsp_none.read_bytes()
                npoff = bnsmap["PVSD"]["offset"]
                nloff = bnsmap["LEAF"]["offset"]
                noff0, nsz0 = struct.unpack_from("<II", bn, nloff + 32)
                check(nsz0 > 0 and all(bn[npoff + noff0 + k] == 1
                                       for k in range(0, nsz0, 2)),
                      "pvs_compress=none uses run_len=1 pairs")

        # 5c. T-030 GRID/SURF/PVSD/OCTR on the committed fixture + asset compile
        check(struct.unpack_from("<I", fixture, 16)[0] == 0xF,
              "fixture header flags == 0xF (LE|NAVG|GRID|PVSD)")
        check_grid_octree_structure(fixture, doc, "fixture", require_hidden=True)
        check_grid_octree_structure(ab1, asset_doc, "asset", require_hidden=True,
                                    mesh_bounds=asset_mesh_bounds)
        fix_secs = parse_mtlvl_sections(fixture)
        check("PVSD" in fix_secs and fix_secs["PVSD"]["offset"] < fix_secs["GRID"]["offset"],
              "fixture PVSD precedes GRID in canonical section order")
        check(fix_secs["OCTR"]["count"] == 5, "fixture OCTR has root + 4 octant leaves")

        # 5d. synthetic grid level (5x5 cells) with assets: deterministic, pvs none/compress none
        grid_doc = copy.deepcopy(asset_doc)
        grid_doc["world"]["grid"] = {
            "cell_size_m": 64.0, "pvs_mode": "heightfield", "pvs_eye_height_m": 1.5,
        }
        grid_json = tmp / "grid_level.json"
        grid_json.write_text(json.dumps(grid_doc, ensure_ascii=False, indent=2) + "\n",
                             encoding="utf-8")
        r = run_tool(tool, ["validate", str(grid_json), "--json"])
        check(r.returncode == 0, f"validate grid clone exit 0 (got {r.returncode}): {r.stderr}")
        gr1 = tmp / "grid1.mtlvl"
        gr2 = tmp / "grid2.mtlvl"
        gargs = ["--asset-dir", str(assets), "--synthetic-lightmaps", "--force"]
        r1 = run_tool(tool, ["compile", str(grid_json), "-o", str(gr1)] + gargs)
        r2 = run_tool(tool, ["compile", str(grid_json), "-o", str(gr2)] + gargs)
        check(r1.returncode == 0, f"grid compile 1 exit 0: {r1.stderr}")
        check(r2.returncode == 0, f"grid compile 2 exit 0: {r2.stderr}")
        gbytes1 = gr1.read_bytes() if gr1.exists() else b""
        gbytes2 = gr2.read_bytes() if gr2.exists() else b""
        check(len(gbytes1) > 0 and gbytes1 == gbytes2,
              "grid asset compile deterministic (two runs byte-equal)")
        gstruct = check_grid_octree_structure(gbytes1, grid_doc, "grid64", require_hidden=True,
                                              mesh_bounds=asset_mesh_bounds)
        check(gstruct and gstruct["cc"] == 25 and gstruct["dim_x"] == 5 and
              gstruct["dim_z"] == 5, "grid64 is 5x5 = 25 cells")
        check("PVSD" in parse_mtlvl_sections(gbytes1), "grid64 has PVSD")
        if checker is not None and checker.exists():
            r = run_checker(checker, gr1)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C loader accepts grid64 compile: {r.returncode} {r.stdout}{r.stderr}")

        grid_none_doc = copy.deepcopy(grid_doc)
        grid_none_doc["world"]["grid"]["pvs_mode"] = "none"
        grid_none_json = tmp / "grid_none.json"
        grid_none_json.write_text(
            json.dumps(grid_none_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        r = run_tool(tool, ["validate", str(grid_none_json), "--json"])
        check(r.returncode == 0, f"validate grid pvs_mode=none exit 0: {r.stderr}")
        grn = tmp / "grid_none.mtlvl"
        r = run_tool(tool, ["compile", str(grid_none_json), "-o", str(grn)] + gargs)
        check(r.returncode == 0, f"grid pvs_mode=none compile exit 0: {r.stderr}")
        gnbytes = grn.read_bytes() if grn.exists() else b""
        if gnbytes:
            check((struct.unpack_from("<I", gnbytes, 16)[0] & 8) == 0,
                  "grid pvs_mode=none clears PVSD header flag")
            check("PVSD" not in parse_mtlvl_sections(gnbytes),
                  "grid pvs_mode=none omits PVSD")
            check_grid_octree_structure(gnbytes, grid_none_doc, "grid_none",
                                        mesh_bounds=asset_mesh_bounds)
            if checker is not None and checker.exists():
                r = run_checker(checker, grn)
                check(r.returncode == 0 and "check: OK" in r.stdout,
                      f"C loader accepts grid pvs_mode=none: {r.returncode} {r.stdout}")

        # pvs_compress="none" (not in world.grid JSON schema yet; compiler API test)
        compress_doc = copy.deepcopy(grid_doc)
        compress_doc["world"]["grid"]["pvs_compress"] = "none"
        gc1 = tool_mod.compile_level(compress_doc, 0, asset_dir=assets)
        gc2 = tool_mod.compile_level(compress_doc, 0, asset_dir=assets)
        check(gc1 == gc2, "grid pvs_compress=none deterministic (two runs byte-equal)")
        gcsecs = parse_mtlvl_sections(gc1)
        gsec64 = parse_mtlvl_sections(gbytes1)
        check("PVSD" in gcsecs and "PVSD" in gsec64, "compress=none has PVSD")
        if "PVSD" in gcsecs and "PVSD" in gsec64:
            # visibility bitsets must match the RLE-compressed grid level
            vis_same = True
            run_one = True
            need64 = (25 + 7) // 8
            for cell_i in range(25):
                gcf = struct.unpack_from(
                    "<hhIII", gc1, gcsecs["GRID"]["offset"] + 32 + 16 * cell_i)
                gff = struct.unpack_from(
                    "<hhIII", gbytes1, gsec64["GRID"]["offset"] + 32 + 16 * cell_i)
                if gcf[4] == 0 or gff[4] == 0:
                    continue
                # synthetic grid likely has no all-visible cell; check RLE pairs
                pvs_off = gcsecs["PVSD"]["offset"] + gcf[4]
                for k in range(need64):
                    if gc1[pvs_off + 2 * k] != 1:
                        run_one = False
                b1v = expand_grid_vis(gc1, gcsecs, 25, gcf[4])
                b2v = expand_grid_vis(gbytes1, gsec64, 25, gff[4])
                if b1v != b2v:
                    vis_same = False
            check(run_one, "pvs_compress=none uses run_len=1 RLE pairs")
            check(vis_same, "pvs_compress=none keeps same visibility bitsets")
        gc_path = tmp / "grid_compress_none.mtlvl"
        gc_path.write_bytes(gc1)
        check_grid_octree_structure(gc1, compress_doc, "grid_compress_none",
                                    mesh_bounds=asset_mesh_bounds)
        if checker is not None and checker.exists():
            r = run_checker(checker, gc_path)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C loader accepts pvs_compress=none: {r.returncode} {r.stdout}")

            def check_c_rejects_t30(mut_bytes, label):
                mp = tmp / f"mut_t030_{label}.mtlvl"
                mp.write_bytes(mut_bytes)
                rr = run_checker(checker, mp)
                check(rr.returncode != 0, f"C loader rejects T-030 {label}")

            mut = bytearray(gc1)
            struct.pack_into("<B", mut, gcsecs["OCTR"]["offset"] + 22, 0xFF)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_t30(mut, "octr_child_mask_out_of_section")

            mut = bytearray(gc1)
            struct.pack_into("<I", mut, gcsecs["OCTR"]["offset"] + 24 * 1 + 12,
                             0x3F800000)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_t30(mut, "octr_child_half_mismatch")

            mut = bytearray(gc1)
            goff64 = gcsecs["GRID"]["offset"]
            voff0 = struct.unpack_from("<I", gc1, goff64 + 32 + 16 * 0 + 12)[0]
            struct.pack_into("<I", mut, goff64 + 32 + 12,
                             gcsecs["PVSD"]["size"] + 4)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_t30(mut, "grid_vis_offset_outside")

            mut = bytearray(gc1)
            if voff0:
                mut[gcsecs["PVSD"]["offset"] + voff0] = 0
            else:
                # find a cell with nonzero PVS offset
                first_v = next((struct.unpack_from("<I", gc1, goff64 + 32 + 16 * i + 12)[0]
                                for i in range(25)
                                if struct.unpack_from("<I", gc1, goff64 + 32 + 16 * i + 12)[0]),
                               None)
                if first_v:
                    mut[gcsecs["PVSD"]["offset"] + first_v] = 0
            fix_all_hashes(xxh64, mut)
            check_c_rejects_t30(mut, "grid_pvs_rle_run_zero")

            mut = bytearray(gc1)
            nz_cells = [i for i in range(25)
                        if struct.unpack_from("<I", gc1, goff64 + 32 + 16 * i + 8)[0] > 0]
            check(len(nz_cells) >= 1, "grid64 has at least one cell with surfaces")
            if nz_cells:
                c0 = nz_cells[0]
                fs0 = struct.unpack_from("<I", gc1, goff64 + 32 + 16 * c0 + 4)[0]
                sc0 = struct.unpack_from("<I", gc1, goff64 + 32 + 16 * c0 + 8)[0]
                if c0 + 1 < 25:
                    c1i = c0 + 1
                    struct.pack_into("<I", mut, goff64 + 32 + 16 * c1i + 4, fs0)
                    struct.pack_into("<I", mut, goff64 + 32 + 16 * c1i + 8, 1)
                else:
                    c1i = c0 - 1
                    struct.pack_into("<I", mut, goff64 + 32 + 16 * c1i + 4, 0)
                    struct.pack_into("<I", mut, goff64 + 32 + 16 * c1i + 8, 1)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_t30(mut, "grid_surf_ranges_overlap")

        # 5e. synthetic octree with props spread across all 8 octants
        oct_doc = copy.deepcopy(doc)
        oct_props = sorted(oct_doc["props"], key=lambda o: str(o.get("id", "")))
        for idx, pr in enumerate(oct_props):
            octv = idx % 8
            x = 50.0 if (octv & 1) else -50.0
            y = 60.0 if (octv & 2) else 5.0
            z = 50.0 if (octv & 4) else -50.0
            if idx == 8:
                x, y, z = -60.0, 10.0, -60.0
            pr.setdefault("transform", {})["position"] = [x, y, z]
        oct_json = tmp / "octree_all_octants.json"
        oct_json.write_text(json.dumps(oct_doc, ensure_ascii=False, indent=2) + "\n",
                            encoding="utf-8")
        r = run_tool(tool, ["validate", str(oct_json), "--json"])
        check(r.returncode == 0, f"validate octree clone exit 0 (got {r.returncode}): {r.stderr}")
        oc1 = tmp / "oct1.mtlvl"
        oc2 = tmp / "oct2.mtlvl"
        r1 = run_tool(tool, ["compile", str(oct_json), "-o", str(oc1), "--force"])
        r2 = run_tool(tool, ["compile", str(oct_json), "-o", str(oc2), "--force"])
        check(r1.returncode == 0 and r2.returncode == 0,
              f"octree compile exit 0: {r1.stderr}{r2.stderr}")
        ob1 = oc1.read_bytes() if oc1.exists() else b""
        ob2 = oc2.read_bytes() if oc2.exists() else b""
        check(len(ob1) > 0 and ob1 == ob2,
              "octree compile deterministic (two runs byte-equal)")
        ostruct = check_grid_octree_structure(ob1, oct_doc, "octree8")
        if ostruct:
            check(ostruct["oc"] == 9, "8-octant octree has 9 nodes (root + 8 leaves)")
            check(ostruct["nodes"][0]["mask"] == 0xFF,
                  "8-octant root child_mask == 0xFF")
        if checker is not None and checker.exists() and ob1:
            r = run_checker(checker, oc1)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C loader accepts 8-octant octree level: {r.returncode} {r.stdout}")

        # 5f. .mtmesh real LOD table + MESI lod_next/lod_distance_m chain
        lod_assets = tmp / "lod_assets"
        shutil.copytree(assets, lod_assets)
        multi_ref = sorted(mesh_refs)[0]
        multi_path = lod_assets / Path(*multi_ref[len("mesh://"):].split("/"))
        multi_vfmt = struct.unpack_from("<I", multi_path.read_bytes(), 20)[0]
        multi_bytes = build_mtmesh_lods(
            xxh64, vertex_format=multi_vfmt,
            lods=[(0, 3, 65536, 0), (3, 3, 32768, 0), (6, 3, 16384, 0)])
        multi_path.write_bytes(multi_bytes)

        lod_doc = copy.deepcopy(asset_doc)
        lod_sg = next(s for s in lod_doc["static_geometry"] if s["id"] == "sg_warehouse_a")
        base_ref = lod_sg["lod"]["meshes"][0]
        l1_ref = lod_sg["lod"]["meshes"][1]
        l2_ref = base_ref[:-len(".mtmesh")] + "_l2.mtmesh"
        lod_sg["lod"]["meshes"] = [base_ref, l1_ref, l2_ref]
        lod_sg["lod"]["distances_m"] = [40.0, 110.0]
        l2_path = lod_assets / Path(*l2_ref[len("mesh://"):].split("/"))
        l2_path.parent.mkdir(parents=True, exist_ok=True)
        l2_path.write_bytes(build_mtmesh(xxh64, vertex_format=0))
        lod_json = tmp / "lod_level.json"
        lod_json.write_text(json.dumps(lod_doc, ensure_ascii=False, indent=2) + "\n",
                            encoding="utf-8")
        r = run_tool(tool, ["validate", str(lod_json), "--json"])
        check(r.returncode == 0, f"validate lod clone exit 0 (got {r.returncode}): {r.stderr}")
        l1out = tmp / "lod1.mtlvl"
        l2out = tmp / "lod2.mtlvl"
        largs = ["--asset-dir", str(lod_assets), "--force"]
        r1 = run_tool(tool, ["compile", str(lod_json), "-o", str(l1out)] + largs)
        r2 = run_tool(tool, ["compile", str(lod_json), "-o", str(l2out)] + largs)
        check(r1.returncode == 0 and r2.returncode == 0,
              f"lod compile exit 0: {r1.stderr}{r2.stderr}")
        lb1 = l1out.read_bytes() if l1out.exists() else b""
        lb2 = l2out.read_bytes() if l2out.exists() else b""
        check(len(lb1) > 0 and lb1 == lb2, "lod compile deterministic (two runs byte-equal)")
        lsecs = parse_mtlvl_sections(lb1)
        lod_refs = doc_mesh_refs(lod_doc)
        mesi_sec = lsecs["MESI"]

        def mesi_entry(ref):
            idx = lod_refs.index(ref)
            off = mesi_sec["offset"] + 64 * idx
            vf, vc, ic = struct.unpack_from("<III", lb1, off + 4)
            nxt = struct.unpack_from("<I", lb1, off + 56)[0]
            dist = struct.unpack_from("<f", lb1, off + 60)[0]
            return idx, vf, vc, ic, nxt, dist

        bi, _bv, bvc, bic, bnext, bdist = mesi_entry(base_ref)
        li, _lv, lvc, lic, lnext, ldist = mesi_entry(l1_ref)
        l2i, _l2v, l2vc, l2ic, l2next, l2dist = mesi_entry(l2_ref)
        check(bnext == li and abs(bdist - 40.0) < 1e-4,
              f"MESI base lod_next/lod_distance_m (got {bnext}/{bdist}, want {li}/40)")
        check(lnext == l2i and abs(ldist - 110.0) < 1e-4,
              f"MESI L1 lod_next/lod_distance_m (got {lnext}/{ldist}, want {l2i}/110)")
        check(l2next == 0xFFFFFFFF and l2dist == 0.0,
              "MESI L2 terminates lod chain with distance 0")
        mi, _mv, mvc, mic, mnext, mdist = mesi_entry(multi_ref)
        check(mvc == 3 and mic == 3 and mnext == 0xFFFFFFFF,
              "multi-LOD .mtmesh exports LOD0 counts only (vc=3, ic=3)")
        linfo = tool_mod.inspect_mtlvl(lb1)
        check(all(linfo["checks"].values()), "lod level hashes check OK")
        if checker is not None and checker.exists():
            r = run_checker(checker, l1out)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C loader accepts multi-LOD level: {r.returncode} {r.stdout}")

            def check_c_rejects_lod(mut_bytes, label):
                mp = tmp / f"mut_lod_{label}.mtlvl"
                mp.write_bytes(mut_bytes)
                rr = run_checker(checker, mp)
                check(rr.returncode != 0, f"C loader rejects LOD {label}")

            b_off = mesi_sec["offset"] + 64 * bi
            mut = bytearray(lb1)
            struct.pack_into("<I", mut, b_off + 56, bi)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_lod(mut, "lod_next_self")

            mut = bytearray(lb1)
            l_off = mesi_sec["offset"] + 64 * li
            struct.pack_into("<I", mut, l_off + 56, bi)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_lod(mut, "lod_next_cycle")

            mut = bytearray(lb1)
            struct.pack_into("<I", mut, b_off + 60, 0xBF800000)
            fix_all_hashes(xxh64, mut)
            check_c_rejects_lod(mut, "lod_distance_negative")

        # negative .mtmesh LOD table mutations
        def mtmesh_lod_neg(label, mutate):
            mb = bytearray(multi_bytes)
            mutate(mb)
            fix_mtmesh_hash(xxh64, mb)
            multi_path.write_bytes(bytes(mb))
            out = tmp / f"lod_bad_{label}.mtlvl"
            r = run_tool(tool, ["compile", str(lod_json), "-o", str(out)] + largs)
            check(r.returncode == 1,
                  f"mtmesh LOD {label} exit 1 (got {r.returncode}): {r.stderr}")
            check(not out.exists(), f"mtmesh LOD {label} creates no output")

        mtmesh_lod_neg("flags_bit1_clear",
                       lambda b: struct.pack_into(
                           "<I", b, 16,
                           struct.unpack_from("<I", b, 16)[0] & ~2))
        mtmesh_lod_neg("first_index_out_of_range",
                       lambda b: struct.pack_into("<I", b, 64 + 16, 99))
        mtmesh_lod_neg("overlapping_ranges",
                       lambda b: struct.pack_into("<I", b, 64 + 16, 0))
        mtmesh_lod_neg("index_count_not_multiple3",
                       lambda b: struct.pack_into("<I", b, 64 + 16 + 4, 4))
        mtmesh_lod_neg("lod_reserved_nonzero",
                       lambda b: struct.pack_into("<I", b, 64 + 12, 1))
        mtmesh_lod_neg("lod2_index_count_zero",
                       lambda b: struct.pack_into("<I", b, 64 + 32 + 4, 0))
        mtmesh_lod_neg("sum_count_mismatch",
                       lambda b: struct.pack_into("<I", b, 64 + 32 + 4, 6))

        def bad_index_value(b):
            table_end = 64 + 16 * 3
            voff_m = _align16(table_end)
            ioff_m = _align16(voff_m + 3 * 32)
            struct.pack_into("<H", b, ioff_m, 0xFFFF)
        mtmesh_lod_neg("index_out_of_vertex_range", bad_index_value)
        multi_path.write_bytes(multi_bytes)

        # 5g. T-057: grid PVS >512 cells, budgets, AABB SURF binding
        large_doc = copy.deepcopy(doc)
        large_doc["world"]["grid"] = {
            "cell_size_m": 12.0, "pvs_mode": "heightfield",
            "pvs_eye_height_m": 1.5,
        }
        large_json = tmp / "grid576.json"
        large_json.write_text(
            json.dumps(large_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        r = run_tool(tool, ["validate", str(large_json), "--json"])
        check(r.returncode == 0,
              f"T-057 validate 576-cell clone exit 0: {r.stderr}")
        lg1 = tmp / "grid576_1.mtlvl"
        lg2 = tmp / "grid576_2.mtlvl"
        r1 = run_tool(tool, ["compile", str(large_json), "-o", str(lg1),
                             "--force"])
        r2 = run_tool(tool, ["compile", str(large_json), "-o", str(lg2),
                             "--force"])
        check(r1.returncode == 0 and r2.returncode == 0,
              f"T-057 576-cell compile exit 0: {r1.stderr}{r2.stderr}")
        lb1 = lg1.read_bytes() if lg1.exists() else b""
        lb2 = lg2.read_bytes() if lg2.exists() else b""
        check(len(lb1) > 0 and lb1 == lb2,
              "T-057 576-cell PVS deterministic (two runs byte-equal)")
        lsecs = parse_mtlvl_sections(lb1)
        check("PVSD" in lsecs and "GRID" in lsecs,
              "T-057 576-cell level has GRID and PVSD (not all-visible)")
        if "PVSD" in lsecs and "GRID" in lsecs:
            go = lsecs["GRID"]
            ox, oz, dim_x, dim_z, cell_m, cc, _res = struct.unpack_from(
                "<ffIIfIQ", lb1, go["offset"])
            check(cc > 512 and dim_x * dim_z == cc,
                  f"T-057 grid has >512 cells (got {cc})")
            any_partial = False
            hidden = False
            grid_cells = []
            for i in range(cc):
                cx, cz, fs, sc, voff = struct.unpack_from(
                    "<hhIII", lb1, go["offset"] + 32 + 16 * i)
                grid_cells.append((cx, cz, fs, sc, voff))
                if voff != 0:
                    any_partial = True
            check(any_partial, "T-057 576-cell PVS is not all-visible")
            for i, (_cx, _cz, _fs, _sc, voff) in enumerate(grid_cells):
                b = expand_grid_vis(lb1, lsecs, cc, voff)
                if b is None:
                    check(False, f"T-057 576-cell PVS cell {i} RLE valid")
                    break
                if not (b[i >> 3] & (1 << (i & 7))):
                    check(False, f"T-057 576-cell PVS cell {i} sees itself")
                    break
                if any(((b[j >> 3] >> (j & 7)) & 1) == 0 for j in range(cc)):
                    hidden = True
            check(hidden, "T-057 576-cell PVS hides at least one cell pair")
            lstruct = check_grid_octree_structure(
                lb1, large_doc, "grid576", require_hidden=True)
            check(lstruct is not None and lstruct["cc"] == 576,
                  "T-057 576-cell structure/partition/PVS checks")
            if checker is not None and checker.exists():
                r = run_checker(checker, lg1)
                check(r.returncode == 0 and "check: OK" in r.stdout,
                      f"C loader accepts 576-cell level: {r.returncode} "
                      f"{r.stdout}{r.stderr}")

        # T-057: explicit compile budgets instead of silent all-visible
        huge_doc = copy.deepcopy(doc)
        huge_doc["world"]["bounds"] = {"min": [-384.0, -2.0, -384.0],
                                       "max": [384.0, 80.0, 384.0]}
        huge_doc["world"]["grid"] = {
            "cell_size_m": 8.0, "pvs_mode": "heightfield",
            "pvs_eye_height_m": 1.5,
        }
        huge_json = tmp / "grid_huge_cells.json"
        huge_json.write_text(
            json.dumps(huge_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        huge_out = tmp / "grid_huge_cells.mtlvl"
        r = run_tool(tool, ["compile", str(huge_json), "-o", str(huge_out),
                            "--force"])
        check(r.returncode == 2,
              f"T-057 >8192 cells budget exit 2 (got {r.returncode}): {r.stderr}")
        check("MT-E-BUDGET" in r.stderr and "cells" in r.stderr,
              f"T-057 >8192 cells error names budget/cells: {r.stderr}")
        check(not huge_out.exists(), "T-057 >8192 cells creates no output")

        pair_doc = copy.deepcopy(doc)
        pair_doc["world"]["bounds"] = {"min": [-200.0, -2.0, -200.0],
                                       "max": [200.0, 80.0, 200.0]}
        pair_doc["world"]["grid"] = {
            "cell_size_m": 8.0, "pvs_mode": "heightfield",
            "pvs_eye_height_m": 1.5,
        }
        pair_json = tmp / "grid_pair_budget.json"
        pair_json.write_text(
            json.dumps(pair_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        pair_out = tmp / "grid_pair_budget.mtlvl"
        r = run_tool(tool, ["compile", str(pair_json), "-o", str(pair_out),
                            "--force"])
        check(r.returncode == 2,
              f"T-057 pair budget exit 2 (got {r.returncode}): {r.stderr}")
        check("MT-E-BUDGET" in r.stderr and "LOS pairs" in r.stderr,
              f"T-057 pair budget error names LOS pairs: {r.stderr}")
        check(not pair_out.exists(), "T-057 pair budget creates no output")

        pair_none = copy.deepcopy(pair_doc)
        pair_none["world"]["grid"]["pvs_mode"] = "none"
        pn_bytes = tool_mod.compile_level(pair_none, 0)
        pn_secs = parse_mtlvl_sections(pn_bytes)
        check("GRID" in pn_secs and "PVSD" not in pn_secs,
              "T-057 pvs_mode=none explicit opt-out omits PVSD on 50x50 grid")
        pn_flags = struct.unpack_from("<I", pn_bytes, 16)[0]
        check((pn_flags & 8) == 0 and (pn_flags & 4) != 0,
              "T-057 pvs_mode=none GRID flag set, PVSD flag clear")
        pn_go = pn_secs["GRID"]
        pn_all_zero = all(
            struct.unpack_from("<I", pn_bytes,
                               pn_go["offset"] + 32 + 16 * i + 12)[0] == 0
            for i in range(pn_go["count"]))
        check(pn_all_zero, "T-057 pvs_mode=none all vis_offset=0")

        # T-057: pvs_compress schema/validator alignment (canon rle|none)
        comp_ok_doc = copy.deepcopy(doc)
        comp_ok_doc["format_version"] = "1.1"
        comp_ok_doc["world"]["grid"]["pvs_compress"] = "none"
        comp_ok_json = tmp / "grid_compress_schema.json"
        comp_ok_json.write_text(
            json.dumps(comp_ok_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        r = run_tool(tool, ["validate", str(comp_ok_json), "--json"])
        check(r.returncode == 0,
              f"T-057 validate grid.pvs_compress=none exit 0: {r.stderr}")
        comp_out = tmp / "grid_compress_schema.mtlvl"
        r = run_tool(tool, ["compile", str(comp_ok_json), "-o", str(comp_out),
                            "--force"])
        check(r.returncode == 0,
              f"T-057 CLI compile grid.pvs_compress=none exit 0: {r.stderr}")
        if comp_out.exists():
            cbytes = comp_out.read_bytes()
            csecs = parse_mtlvl_sections(cbytes)
            if "PVSD" in csecs:
                run_one_ok = True
                go = csecs["GRID"]
                pvs = csecs["PVSD"]
                for i in range(go["count"]):
                    voff = struct.unpack_from(
                        "<I", cbytes, go["offset"] + 32 + 16 * i + 12)[0]
                    if voff == 0:
                        continue
                    pos = pvs["offset"] + voff
                    end = pvs["offset"] + pvs["size"]
                    while pos < end:
                        if cbytes[pos] != 1:
                            run_one_ok = False
                            break
                        pos += 2
                    if not run_one_ok:
                        break
                check(run_one_ok,
                      "T-057 grid.pvs_compress=none emits run_len=1 RLE pairs")
        comp_bad_doc = copy.deepcopy(doc)
        comp_bad_doc["format_version"] = "1.1"
        comp_bad_doc["world"]["grid"]["pvs_compress"] = "bogus"
        comp_bad_json = tmp / "grid_compress_bad.json"
        comp_bad_json.write_text(
            json.dumps(comp_bad_doc, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8")
        r = run_tool(tool, ["validate", str(comp_bad_json), "--json"])
        check(r.returncode == 1,
              f"T-057 validate bad grid.pvs_compress exit 1 (got {r.returncode})")
        try:
            bad_issues = json.loads(r.stdout)
            check("V-01" in find_codes(bad_issues),
                  f"T-057 bad grid.pvs_compress reports V-01 "
                  f"({sorted(find_codes(bad_issues))})")
        except Exception as exc:  # noqa: BLE001
            check(False, f"T-057 bad pvs_compress JSON parse: {exc}")

        # T-057: SURF->GRID by .mtmesh AABB (anchor far from actual geometry)
        aabb_assets = tmp / "aabb_assets"
        (aabb_assets / "t057").mkdir(parents=True, exist_ok=True)
        (aabb_assets / "t057" / "small.mtmesh").write_bytes(
            build_mtmesh(xxh64, vertex_format=0,
                         aabb_min=(20.0, 0.0, 20.0),
                         aabb_max=(24.0, 2.0, 24.0)))
        (aabb_assets / "t057" / "wide.mtmesh").write_bytes(
            build_mtmesh(xxh64, vertex_format=0,
                         aabb_min=(-10.0, 0.0, -4.0),
                         aabb_max=(10.0, 2.0, 4.0)))
        aabb_doc = {
            "meta": {"id": "t057_aabb"},
            "world": {
                "bounds": {"min": [-32.0, -2.0, -32.0],
                           "max": [32.0, 10.0, 32.0]},
                "geometry_mode": "grid",
                "grid": {"cell_size_m": 8.0, "pvs_mode": "heightfield",
                         "pvs_eye_height_m": 1.5},
            },
            "static_geometry": [
                {"id": "sg_a", "mesh": "mesh://t057/small.mtmesh",
                 "material": {"id": "m_a", "variant": "vertexlit"},
                 "transform": {"position": [-28.0, 0.0, -28.0]}},
                {"id": "sg_b", "mesh": "mesh://t057/wide.mtmesh",
                 "material": {"id": "m_b", "variant": "vertexlit"},
                 "transform": {"position": [28.0, 0.0, 28.0]}},
            ],
            "colliders": [
                {"id": "ground", "type": "box",
                 "transform": {"position": [0.0, -1.0, 0.0]},
                 "half_extents": [32.0, 1.0, 32.0]},
                {"id": "wall", "type": "box",
                 "transform": {"position": [0.0, 5.0, -16.0]},
                 "half_extents": [16.0, 5.0, 1.0]},
            ],
        }
        aabb_bytes = tool_mod.compile_level(aabb_doc, 0,
                                            asset_dir=aabb_assets)
        aabb_secs = parse_mtlvl_sections(aabb_bytes)
        ago = aabb_secs["GRID"]
        agrid = []
        for i in range(ago["count"]):
            cx, cz, fs, sc, voff = struct.unpack_from(
                "<hhIII", aabb_bytes, ago["offset"] + 32 + 16 * i)
            agrid.append((cx, cz, fs, sc, voff))
        mesh_refs_a = doc_mesh_refs(aabb_doc)
        mesh_refs_a = sorted({ref for ref in mesh_refs_a
                              if ref.startswith("mesh://t057/")})
        check(len(mesh_refs_a) == 2, "T-057 AABB test has two mesh refs")
        cell_a = 6 + 6 * 8
        cell_b = 4 + 4 * 8
        check(agrid[cell_a][2:4] == (1, 1),
              f"T-057 sg_a bound by AABB to cell 54 (got {agrid[cell_a][2:4]})")
        check(agrid[cell_b][2:4] == (0, 1),
              f"T-057 sg_b bound by AABB to owner cell 36 "
              f"(got {agrid[cell_b][2:4]})")
        check(agrid[0][3] == 0 and agrid[63][3] == 0,
              "T-057 anchor cells (0,0)/(7,7) are empty under AABB binding")
        surg = aabb_bytes
        surf_off = aabb_secs["SURF"]["offset"]
        m0 = struct.unpack_from("<I", surg, surf_off + 4)[0]
        m1 = struct.unpack_from("<I", surg, surf_off + 48 + 4)[0]
        check(mesh_refs_a[m0] == "mesh://t057/wide.mtmesh"
              and mesh_refs_a[m1] == "mesh://t057/small.mtmesh",
              "T-057 SURF order follows owner cells (wide=36, small=54)")
        # spilling wide surface: owner cell 36 sees all and is seen by all
        a_need = (ago["count"] + 7) // 8
        owner_bits = expand_grid_vis(aabb_bytes, aabb_secs, ago["count"],
                                     agrid[cell_b][4])
        check(owner_bits is not None
              and all(x == 0xFF for x in owner_bits[:-1])
              and owner_bits[-1] == 0xFF,
              "T-057 spilling SURF owner cell is all-visible (vis_offset=0)")
        all_see_owner = True
        hidden_pairs = False
        for i in range(ago["count"]):
            b = expand_grid_vis(aabb_bytes, aabb_secs, ago["count"],
                                agrid[i][4])
            if b is None or not (b[cell_b >> 3] & (1 << (cell_b & 7))):
                all_see_owner = False
            if b is not None and any(
                    ((b[j >> 3] >> (j & 7)) & 1) == 0
                    for j in range(ago["count"])):
                hidden_pairs = True
        check(all_see_owner, "T-057 every cell sees spilling SURF owner cell")
        check(hidden_pairs, "T-057 PVS still hides blocked cell pairs")

        # without --asset-dir the legacy anchor binding is preserved
        anchor_bytes = tool_mod.compile_level(aabb_doc, 0)
        anchor_secs = parse_mtlvl_sections(anchor_bytes)
        hgo = anchor_secs["GRID"]
        hgrid = []
        for i in range(hgo["count"]):
            cx, cz, fs, sc, voff = struct.unpack_from(
                "<hhIII", anchor_bytes, hgo["offset"] + 32 + 16 * i)
            hgrid.append((cx, cz, fs, sc, voff))
        check(hgrid[0][2:4] == (0, 1) and hgrid[63][2:4] == (1, 1),
              "T-057 no-asset fallback binds SURF by anchor cells 0 and 63")
        check(hgrid[cell_a][3] == 0 and hgrid[cell_b][3] == 0,
              "T-057 no-asset fallback leaves AABB cells empty")

        # 6. C loader cross-check
        if checker is not None and checker.exists():
            r = run_checker(checker, c1)
            check(r.returncode == 0, f"C loader accepts compiled level (got {r.returncode}): "
                                     f"{r.stdout}{r.stderr}")
            check("check: OK" in r.stdout, "C checker prints check: OK")
            if c3.exists():
                r = run_checker(checker, c3)
                check(r.returncode == 0, f"C loader accepts license-modified compile: {r.stderr}")
            corrupt = tmp / "corrupt.mtlvl"
            cb = bytearray(b1)
            if len(cb) > 0:
                cb[0] ^= 0xFF
            corrupt.write_bytes(bytes(cb))
            r = run_checker(checker, corrupt)
            check(r.returncode != 0, "C loader rejects corrupt magic")

            if bsp_bytes and bsecmap and "BSPL" in bsecmap and "LEAF" in bsecmap \
                    and "PVSD" in bsecmap:
                r = run_checker(checker, bsp1)
                check(r.returncode == 0 and "check: OK" in r.stdout,
                      f"C loader accepts bsp compile: {r.returncode} {r.stdout}{r.stderr}")
                r = run_checker_args(checker, [mlvl_path, "--bsp", str(bsp1)])
                check(r.returncode == 0 and "fails=0" in r.stdout,
                      f"C loader bsp unit test PASS: {r.returncode} {r.stdout[-400:]}{r.stderr}")

                def check_c_rejects_bsp(mut_bytes, label):
                    mp = tmp / f"mut_bsp_{label}.mtlvl"
                    mp.write_bytes(mut_bytes)
                    rr = run_checker(checker, mp)
                    check(rr.returncode != 0, f"C loader rejects bsp {label}")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, 16,
                                 struct.unpack_from("<I", mut, 16)[0] & ~8)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "pvsd_flag_mismatch")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<i", mut, boff + 16, 0x7FFFFFFF)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "front_out_of_range")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<i", mut, boff + 20, 0x7FFFFFFF)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "back_out_of_range")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, boff + 28, 1)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "bsp_reserved")

                for i in range(bcnt):
                    base = boff + 32 * i
                    li = struct.unpack_from("<I", bsp_bytes, base + 24)[0]
                    if li != 0xFFFFFFFF:
                        mut = bytearray(bsp_bytes)
                        struct.pack_into("<I", mut, base + 24, 9999)
                        fix_all_hashes(xxh64, mut)
                        check_c_rejects_bsp(mut, "leaf_index_out_of_range")
                        break

                leaf0_off, leaf0_sz = struct.unpack_from("<II", bsp_bytes, loff + 32)
                mut = bytearray(bsp_bytes)
                mut[poff + leaf0_off] = 0
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "rle_run_zero")

                mut = bytearray(bsp_bytes)
                orig_run = bsp_bytes[poff + leaf0_off]
                mut[poff + leaf0_off] = 2 if orig_run == 1 else 1
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "rle_sum_mismatch")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, loff + 32, psz + 2)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "pvs_range_outside")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<f", mut, loff + 8, 1.0e9)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "leaf_mins_gt_maxs")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, loff + 44, 8)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "leaf_flags_reserved")

                check_c_rejects_bsp(bsp_bytes[:-1], "truncated")
        elif checker is not None:
            check(False, f"C checker not found: {checker}")

        # 6b. T-036 validator checks: V-05..V-10, V-23..V-29, V-31/V-32, V-41
        schema_mod = tool_mod.schema_mod

        class _FakeBuild:
            def __init__(self, hashes):
                self.hashes = list(hashes)
                self.calls = 0

            def compile_level(self, level_doc, flags=0, **kwargs):
                h = self.hashes[min(self.calls, len(self.hashes) - 1)]
                self.calls += 1
                buf = bytearray(40)
                struct.pack_into("<Q", buf, 32, h)
                return bytes(buf)

        class _RaisingBuild:
            def compile_level(self, level_doc, flags=0, **kwargs):
                raise RuntimeError("synthetic compile failure")

        r = run_tool(tool, ["validate", str(json_path), "--json"])
        check(r.returncode == 0, f"T-036 fixture validate exit 0 (got {r.returncode}): {r.stderr}")
        base_issues = json.loads(r.stdout) if r.stdout else []
        base_codes = find_codes(base_issues)
        check(not any(i.get("severity") == "error" for i in base_issues),
              f"T-036 fixture has no errors: {[i for i in base_issues if i.get('severity') == 'error'][:3]}")
        fixture_warn_codes = {i.get("code") for i in base_issues
                              if i.get("severity") == "warning"}
        for code, want_path in (
                ("V-05", "$.colliders"), ("V-06", "$.colliders"),
                ("V-07", "$.colliders"), ("V-08", "$.colliders"),
                ("V-09", "$.colliders"), ("V-10", "$.colliders"),
                ("V-23", "$.static_geometry"), ("V-24", "$.static_geometry"),
                ("V-26", "$.world.lightmap"), ("V-27", "$"),
                ("V-28", "$.static_geometry"), ("V-29", "$.static_geometry"),
                ("V-41", "$.world.lightmap")):
            hits = [i for i in base_issues if i.get("code") == code]
            check(bool(hits) and all(i.get("severity") == "warning" for i in hits),
                  f"T-036 fixture reports {code} as warning (got {hits[:1]})")
            check(any(i.get("path") == want_path for i in hits),
                  f"T-036 fixture {code} path {want_path} (got {[i.get('path') for i in hits]})")
            check(any(("unavailable" in i.get("message", "")
                       or "not evaluated" in i.get("message", "")
                       or "skipped" in i.get("message", "")
                       or "not computed" in i.get("message", "")
                       or "not fully verified" in i.get("message", ""))
                      for i in hits),
                  f"T-036 {code} warning explains missing asset data")
        for reserved in ("V-13", "V-14", "V-15", "V-16", "V-17", "V-18", "V-19"):
            check(reserved not in base_codes, f"reserved code {reserved} not emitted")
        check("V-31" not in base_codes, "V-31 deterministic build emits no finding on fixture")
        check("V-32" not in base_codes,
              "T-063 default validate emits no V-32 finding (round-trip is --full)")
        check("V-25" not in base_codes, "V-25 draw-call estimate passes on fixture")
        check(any(i.get("code") == "V-20" and i.get("severity") == "warning"
                  and "col_warehouse_02" in i.get("message", "")
                  and "checkpoint 2->3" in i.get("message", "")
                  for i in base_issues),
              "T-036 preserves V-20 warning (CP2->CP3 x col_warehouse_02)")
        check(any(i.get("code") == "V-41" and "known part" in i.get("message", "")
                  for i in base_issues), "V-41 warning reports known VRAM part")

        # V-05..V-08 negative: no trimesh colliders -> no mesh-skip warnings.
        no_trimesh = copy.deepcopy(doc)
        no_trimesh["colliders"] = [c for c in no_trimesh["colliders"]
                                   if c.get("type") != "trimesh"]
        nt_issues = schema_mod.semantic_validate(no_trimesh, build_mod=_FakeBuild([7, 7]))
        for code in ("V-05", "V-06", "V-07", "V-08"):
            check(not any(i.get("code") == code for i in nt_issues),
                  f"T-036 {code} not emitted without trimesh colliders")

        # V-06 negative: duplicate convex vertex -> error.
        dupv = copy.deepcopy(doc)
        ramp = next(c for c in dupv["colliders"] if c["id"] == "col_ramp")
        ramp["vertices"][1] = list(ramp["vertices"][0])
        p_v06 = tmp / "t036_v06.json"
        p_v06.write_text(json.dumps(dupv, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v06), "--json"])
        check(r.returncode == 1, f"T-036 V-06 negative exit 1 (got {r.returncode}): {r.stderr}")
        v06_issues = json.loads(r.stdout) if r.stdout else []
        v06_hits = [i for i in v06_issues if i.get("code") == "V-06"
                    and i.get("severity") == "error"]
        check(bool(v06_hits), "T-036 V-06 duplicate convex vertex reported as error")
        check(any(i.get("path", "").startswith("$.colliders[")
                  and i.get("path", "").endswith(".vertices") for i in v06_hits),
              f"T-036 V-06 error path points to collider vertices "
              f"(got {[i.get('path') for i in v06_hits]})")

        # V-07 negative: degenerate box zero extent -> error.
        deg = copy.deepcopy(doc)
        box = next(c for c in deg["colliders"] if c["id"] == "col_container_00")
        box["half_extents"] = [6.1, 0.0, 2.45]
        p_v07 = tmp / "t036_v07.json"
        p_v07.write_text(json.dumps(deg, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v07), "--json"])
        check(r.returncode == 1, f"T-036 V-07 negative exit 1 (got {r.returncode}): {r.stderr}")
        v07_issues = json.loads(r.stdout) if r.stdout else []
        v07_hits = [i for i in v07_issues if i.get("code") == "V-07"
                    and i.get("severity") == "error"]
        check(bool(v07_hits), "T-036 V-07 degenerate collider reported as error")
        check(any(i.get("path", "").startswith("$.colliders[")
                  and i.get("path", "").endswith(".half_extents") for i in v07_hits),
              f"T-036 V-07 error path points to half_extents "
              f"(got {[i.get('path') for i in v07_hits]})")

        # V-09 negative: penetrating colliders -> error; merge tag exempts pair.
        ov = copy.deepcopy(doc)
        ov["colliders"].append({
            "id": "col_test_v09_overlap",
            "type": "box",
            "transform": {"position": [-46.0, 1.3, 79.6743]},
            "half_extents": [1.0, 1.0, 1.0],
            "material": {"surface": "metal"},
            "flags": ["solid"],
        })
        p_v09 = tmp / "t036_v09.json"
        p_v09.write_text(json.dumps(ov, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v09), "--json"])
        check(r.returncode == 1, f"T-036 V-09 negative exit 1 (got {r.returncode}): {r.stderr}")
        v09_issues = json.loads(r.stdout) if r.stdout else []
        v09_hits = [i for i in v09_issues if i.get("code") == "V-09"
                    and i.get("severity") == "error"]
        check(bool(v09_hits), "T-036 V-09 collider penetration reported as error")
        check(any(i.get("path", "").startswith("$.colliders[")
                  and "col_test_v09_overlap" in i.get("message", "")
                  and "col_container_00" in i.get("message", "") for i in v09_hits),
              f"T-036 V-09 error names both colliders and index path "
              f"(got {[(i.get('path'), i.get('message')) for i in v09_hits]})")
        mg = copy.deepcopy(ov)
        mg["colliders"][-1]["merge"] = True
        mg_issues = schema_mod.semantic_validate(mg, build_mod=_FakeBuild([7, 7]))
        check(not any(i.get("code") == "V-09" and i.get("severity") == "error"
                      for i in mg_issues),
              "T-036 V-09 merge-tag collider pair is exempt")

        # V-10 negative: remove floor collider -> no ground hit under track.
        hole = copy.deepcopy(doc)
        hole["colliders"] = [c for c in hole["colliders"] if c["id"] != "col_ground"]
        p_v10 = tmp / "t036_v10.json"
        p_v10.write_text(json.dumps(hole, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v10), "--json"])
        check(r.returncode == 1, f"T-036 V-10 negative exit 1 (got {r.returncode}): {r.stderr}")
        v10_issues = json.loads(r.stdout) if r.stdout else []
        v10_hits = [i for i in v10_issues if i.get("code") == "V-10"
                    and i.get("severity") == "error"]
        check(bool(v10_hits), "T-036 V-10 missing floor reported as error")
        check(any(i.get("path") == "$.checkpoints"
                  and "no ground hit" in i.get("message", "") for i in v10_hits),
              "T-036 V-10 error path/message describe missing ground hit")

        # V-25 negative: too many material batches -> budget exit 2.
        dc = copy.deepcopy(doc)
        for k in range(260):
            dc["static_geometry"].append({
                "id": f"sg_t036_m{k:03d}",
                "mesh": f"mesh://t036/m{k:03d}.mtmesh",
                "material": {"id": f"mat://t036/m{k:03d}", "variant": "lightmap"},
                "transform": {"position": [0.0, 0.0, 0.0]},
            })
        p_v25 = tmp / "t036_v25.json"
        p_v25.write_text(json.dumps(dc, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v25), "--json"])
        check(r.returncode == 2, f"T-036 V-25 negative exit 2 (got {r.returncode}): {r.stderr}")
        v25_issues = json.loads(r.stdout) if r.stdout else []
        v25_hits = [i for i in v25_issues if i.get("code") == "V-25"
                    and i.get("severity") == "error"]
        check(bool(v25_hits), "T-036 V-25 draw-call budget reported as error")
        check(any(i.get("path") == "$.static_geometry"
                  and (i.get("measured") or 0) > 250 for i in v25_hits),
              f"T-036 V-25 error has path/measured > 250 "
              f"(got {[(i.get('path'), i.get('measured')) for i in v25_hits]})")

        # V-26 negative: declared lightmap.max_pages > 8 -> budget exit 2.
        lp = copy.deepcopy(doc)
        lp["world"]["lightmap"]["max_pages"] = 12
        p_v26 = tmp / "t036_v26.json"
        p_v26.write_text(json.dumps(lp, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v26), "--json"])
        check(r.returncode == 2, f"T-036 V-26 negative exit 2 (got {r.returncode}): {r.stderr}")
        v26_issues = json.loads(r.stdout) if r.stdout else []
        check(any(i.get("code") == "V-26" and i.get("severity") == "error"
                  and i.get("path") == "$.world.lightmap.max_pages"
                  and i.get("measured") == 12.0 for i in v26_issues),
              "T-036 V-26 max_pages error path/measured")

        # V-27/V-28/V-29 negative: no texture/mesh refs -> no skip warnings.
        empty_doc = {"meta": {"mode": "freestyle"}, "world": {},
                     "static_geometry": [], "spawn_points": [], "race": {}}
        empty_issues = schema_mod.semantic_validate(empty_doc, build_mod=_FakeBuild([7, 7]))
        for code in ("V-23", "V-24", "V-27", "V-28", "V-29"):
            check(not any(i.get("code") == code for i in empty_issues),
                  f"T-036 {code} not emitted without mesh/tex refs")
        check(any(i.get("code") == "V-32" and i.get("severity") == "warning"
                  for i in empty_issues),
              "T-036 V-32 remains conservative warning")

        # V-31 positive/negative via injected build module.
        real_v31 = schema_mod._v31_findings(doc, build_mod=tool_mod)
        check(not real_v31,
              f"T-036 V-31 real compile twice deterministic (got {real_v31})")
        det_issues = schema_mod.semantic_validate(doc, build_mod=_FakeBuild([11, 11]))
        check(not any(i.get("code") == "V-31" for i in det_issues),
              "T-036 V-31 deterministic two runs emit no finding")
        nondet_issues = schema_mod.semantic_validate(doc, build_mod=_FakeBuild([11, 22]))
        v31_hits = [i for i in nondet_issues if i.get("code") == "V-31"]
        check(bool(v31_hits) and all(i.get("severity") == "error" for i in v31_hits),
              "T-036 V-31 differing content_hash reported as error")
        check(any(i.get("path") == "$" and "differ" in i.get("message", "")
                  for i in v31_hits),
              "T-036 V-31 error path/message describe determinism failure")
        skip_issues = schema_mod.semantic_validate(doc, build_mod=_RaisingBuild())
        check(any(i.get("code") == "V-31" and i.get("severity") == "warning"
                  and i.get("path") == "$" for i in skip_issues),
              "T-036 V-31 compile failure reported as conservative warning")

        # V-41 negative: declared lightmaps alone exceed 96 MiB -> budget exit 2.
        vrdoc = copy.deepcopy(doc)
        vrdoc["world"]["lightmap"]["page_size"] = 2048
        vrdoc["world"]["lightmap"]["max_pages"] = 16
        vrdoc["world"]["lightmap"]["format"] = "rgba4444"
        p_v41 = tmp / "t036_v41.json"
        p_v41.write_text(json.dumps(vrdoc, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        r = run_tool(tool, ["validate", str(p_v41), "--json"])
        check(r.returncode == 2, f"T-036 V-41 negative exit 2 (got {r.returncode}): {r.stderr}")
        v41_issues = json.loads(r.stdout) if r.stdout else []
        v41_hits = [i for i in v41_issues if i.get("code") == "V-41"
                    and i.get("severity") == "error"]
        check(bool(v41_hits), "T-036 V-41 VRAM budget reported as error")
        check(any(i.get("path") == "$.world.lightmap" and (i.get("measured") or 0) > 96.0
                  for i in v41_hits),
              f"T-036 V-41 error path/measured > 96 MiB "
              f"(got {[(i.get('path'), i.get('measured')) for i in v41_hits]})")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
