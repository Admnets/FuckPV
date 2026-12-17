#!/usr/bin/env python3
"""mtlvl_decode.py — deterministic .mtlvl v1 -> JSON-representation decoder.

Canon: research/05_graphics_levels/binary_format_mtlvl.md (version 1, LE).
Standard library only.  Verifies header/table hashes, section bounds and
alignment, then decodes every canonical section into a JSON-serialisable
dict:

  INFO/STRT -> meta/world/race + strings
  MATL/MESI/TEXI/LMPI -> materials/meshes/textures/lightmaps
  SURF/PROP/GRID/OCTR/GATE/CKPT/SPWN/TRIG/COLL/CBVH/AUDI/NAVG -> entities
  BSPL/LEAF -> bsp nodes/leafs; PVSD -> size/count summary
  MESD/TEXD/LMPD -> payload size + xxh64 digest (bulk data is not inlined)

Data that the v1 binary does not carry (meta.id string, license, editor_hints,
track layer, prefab URIs, material_ref.diffuse/detail URIs, convex-tail
per-collider split, lightmap config) is reported in `unrecoverable` so
callers do not mistake the decoded JSON for a lossless source round-trip.
"""
from __future__ import annotations

import struct

from mtlvl_hash import xxh64

MAGIC = b"MTLVL\x00\x00\x00"
MESH_MAGIC = b"MTMSH\x00\x00\x00"
TEX_MAGIC = b"MTTEX\x00\x00\x00"
HEADER_SIZE = 128
SECTION_ENTRY_SIZE = 32

TAG_ORDER = [
    "INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD",
    "SURF", "BSPL", "LEAF", "PVSD", "GRID", "PROP", "OCTR", "GATE", "CKPT",
    "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG",
]

MODE_NAMES = {0: "race", 1: "freestyle", 2: "training"}
DRONE_CLASS_NAMES = {0: "5inch_open", 1: "5inch_spec", 2: "5inch_freestyle",
                     3: "3inch", 4: "whoop"}
SURFACE_NAMES = {0: "concrete", 1: "metal", 2: "wood", 3: "dirt",
                 4: "grass", 5: "plastic", 6: "glass", 7: "carpet"}
COLLIDER_TYPES = {0: "box", 1: "convex", 2: "trimesh"}
COLLIDER_FLAGS = {1: "solid", 2: "one_way", 4: "kill", 8: "water", 16: "no_drone"}
NAV_NODE_FLAGS = {1: "gate", 2: "turn", 4: "boost", 8: "slow"}
ANIM_KINDS = {0: "none", 1: "flag", 2: "rotor", 3: "sway", 4: "blink"}
SHAPE_NAMES = {0: "box", 1: "sphere", 2: "convex"}
ACTION_NAMES = {0: "checkpoint", 1: "finish", 2: "reset", 3: "audio",
                4: "teleport", 5: "respawn", 6: "message"}
GATE_KINDS = {0: "race", 1: "freestyle", 2: "start_finish"}
CKPT_KINDS = {0: "gate", 1: "waypoint"}
SPAWN_KINDS = {0: "race", 1: "freestyle", 2: "respawn"}
TEX_FORMATS = {0: "rgba8", 1: "rgb565", 2: "dxt1", 3: "dxt5", 4: "etc1",
               5: "etc1_alpha", 6: "astc4x4", 7: "r8"}
LM_FORMATS = {0: "rgb565", 1: "dxt1", 2: "rgba4444"}

NEAR_F = "<" + "f" * 48

UNRECOVERABLE = [
    "meta.id (only xxHash32 level_id is stored)",
    "meta.license / meta.build / thumbnail / editor_hints",
    "track layer and prefab:// references",
    "material_ref.diffuse/detail URIs (only TEXI indices are stored)",
    "world.lightmap configuration and geometry_mode (section presence only)",
    "per-collider convex vertex/plane split (COLL tail is an opaque blob in v1)",
    "prop animation axis and prop.collider.offset (not stored)",
    "original array ids/strings not linked by explicit STRT offsets "
    "(material_id strings, mesh URIs, gate/trigger/collider/audio ids)",
]


class DecodeError(ValueError):
    pass


def _need(cond, msg):
    if not cond:
        raise DecodeError(msg)


def _farr(fmt, buf, off, n):
    return list(struct.unpack_from(fmt, buf, off)) if n else []


def _flags_names(value, table):
    return [name for bit, name in sorted(table.items()) if value & bit]


def _strt_strings(payload: bytes):
    _need(len(payload) >= 4, "STRT: truncated header")
    total = struct.unpack_from("<I", payload, 0)[0]
    _need(total <= len(payload), "STRT: total_size exceeds section size")
    data = payload[4:total]
    strings = {}
    order = []
    pos = 0
    while pos < len(data):
        end = data.find(b"\x00", pos)
        if end < 0:
            end = len(data)
        raw = data[pos:end]
        offset = 4 + pos
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise DecodeError(f"STRT: invalid UTF-8 at offset {offset}") from exc
        strings[offset] = text
        order.append({"offset": offset, "text": text})
        pos = end + 1
    return strings, order


def _get_str(strings, offset):
    if offset == 0xFFFFFFFF:
        return None
    _need(offset in strings, f"STRT: offset {offset} does not point to a string")
    return strings[offset]


def decode_mtlvl(data: bytes) -> dict:
    """Decode a .mtlvl v1 buffer into a deterministic JSON-serialisable dict."""
    _need(isinstance(data, (bytes, bytearray)), "input must be bytes")
    data = bytes(data)
    _need(len(data) >= 136, "file too small (< 136 bytes)")
    magic = data[0:8]
    _need(magic == MAGIC, "bad magic")
    version, header_size, flags, section_count, file_size, content_hash, \
        source_hash, build_tool_version, build_flags = struct.unpack_from(
            "<4I3Q2I", data, 8)
    _need(version == 1, f"unsupported version {version}")
    _need(header_size == HEADER_SIZE, f"bad header_size {header_size}")
    _need(flags & 1, "flags bit0 (little-endian) must be set")
    _need(flags & ~0xF == 0, "reserved header flag bits set")
    _need(1 <= section_count <= 32, f"section_count {section_count} out of 1..32")
    _need(file_size == len(data), f"file_size {file_size} != actual {len(data)}")
    bmin = list(struct.unpack_from("<3f", data, 56))
    bmax = list(struct.unpack_from("<3f", data, 68))
    level_id, lightmap_count, mesh_count, texture_count, tri_count, table_off = \
        struct.unpack_from("<6I", data, 80)
    _need(table_off == HEADER_SIZE, f"section_table_offset {table_off} != 128")
    uuid = data[104:120].hex()
    header_hash = struct.unpack_from("<Q", data, 120)[0]
    trailer = struct.unpack_from("<Q", data, len(data) - 8)[0]
    _need(header_hash == xxh64(data[:120], 0), "header_hash mismatch")
    _need(trailer == xxh64(data[:len(data) - 8], 0), "file_hash mismatch")
    data_start = (HEADER_SIZE + SECTION_ENTRY_SIZE * section_count + 15) & ~15
    _need(data_start <= len(data) - 8,
          f"section table overflow ({data_start} > {len(data) - 8})")
    _need(content_hash == xxh64(data[data_start:len(data) - 8], 0),
          "content_hash mismatch")

    sections = {}
    section_list = []
    prev_end = data_start
    for i in range(section_count):
        off = HEADER_SIZE + SECTION_ENTRY_SIZE * i
        raw_tag = data[off:off + 4]
        idx, soff, size, cnt, esz = struct.unpack_from("<IQQII", data, off + 4)
        try:
            tag = raw_tag.decode("ascii")
        except UnicodeDecodeError as exc:
            raise DecodeError(f"section {i}: non-ASCII tag") from exc
        _need(len(tag) == 4 and all(32 <= ord(ch) <= 126 for ch in tag),
              f"section {i}: invalid tag {raw_tag!r}")
        _need(soff % 16 == 0, f"section {tag}[{idx}]: offset {soff} not 16-aligned")
        _need(soff >= data_start, f"section {tag}[{idx}]: offset before data_start")
        _need(soff + size <= len(data) - 8,
              f"section {tag}[{idx}]: out of file bounds")
        _need(soff >= prev_end, f"section {tag}[{idx}]: overlaps previous section")
        _need(esz == 0 or size == cnt * esz,
              f"section {tag}[{idx}]: size {size} != count*elem_size {cnt}*{esz}")
        _need(tag not in sections, f"duplicate section tag {tag}")
        if tag in TAG_ORDER:
            _need(idx == 0, f"section {tag}: index {idx} != 0")
        prev_end = soff + size
        entry = {"tag": tag, "index": idx, "offset": soff, "size": size,
                 "count": cnt, "elem_size": esz}
        section_list.append(entry)
        sections[tag] = (entry, data[soff:soff + size])

    out: dict = {
        "format": "mtlvl-json-1.0",
        "header": {
            "magic": "MTLVL",
            "version": version,
            "header_size": header_size,
            "flags": flags,
            "section_count": section_count,
            "file_size": file_size,
            "content_hash": f"0x{content_hash:016x}",
            "source_hash": f"0x{source_hash:016x}",
            "build_tool_version": f"0x{build_tool_version:08x}",
            "build_flags": build_flags,
            "bounds_min": bmin,
            "bounds_max": bmax,
            "level_id": f"0x{level_id:08x}",
            "lightmap_count": lightmap_count,
            "mesh_count": mesh_count,
            "texture_count": texture_count,
            "tri_count": tri_count,
            "uuid": uuid,
            "header_hash": f"0x{header_hash:016x}",
            "file_hash": f"0x{trailer:016x}",
        },
        "sections": section_list,
        "unrecoverable": list(UNRECOVERABLE),
    }

    strings: dict = {}
    string_order: list = []
    if "STRT" in sections:
        strings, string_order = _strt_strings(sections["STRT"][1])
    out["strings"] = string_order

    # --- INFO --------------------------------------------------------------
    if "INFO" in sections:
        entry, payload = sections["INFO"]
        _need(entry["count"] == 1 and len(payload) >= 160,
              "INFO: expected count=1, 160 bytes")
        (name_off, desc_off, author_off, mode, difficulty, drone_class, laps) = \
            struct.unpack_from("<7I", payload, 0)
        time_limit, countdown = struct.unpack_from("<2f", payload, 28)
        spawn_default, spawn_freestyle = struct.unpack_from("<2I", payload, 36)
        fog_start, fog_end, fog_density = struct.unpack_from("<3f", payload, 44)
        fog_color = list(struct.unpack_from("<3f", payload, 56))
        ambient_color = list(struct.unpack_from("<3f", payload, 68))
        ambient_intensity = struct.unpack_from("<f", payload, 80)[0]
        sun_dir = list(struct.unpack_from("<3f", payload, 84))
        sun_color = list(struct.unpack_from("<3f", payload, 96))
        sun_intensity = struct.unpack_from("<f", payload, 108)[0]
        gate_count, checkpoint_count, trigger_count, race_flags, sky_kind = \
            struct.unpack_from("<5I", payload, 112)
        zenith = list(struct.unpack_from("<3f", payload, 132))
        horizon = list(struct.unpack_from("<3f", payload, 144))
        cloud_cov = struct.unpack_from("<f", payload, 156)[0]
        out["meta"] = {
            "name": _get_str(strings, name_off),
            "description": _get_str(strings, desc_off),
            "author": _get_str(strings, author_off),
            "mode": MODE_NAMES.get(mode, f"unknown_{mode}"),
            "difficulty": difficulty,
            "drone_class": DRONE_CLASS_NAMES.get(drone_class,
                                                 f"unknown_{drone_class}"),
        }
        out["world"] = {
            "bounds": {"min": bmin, "max": bmax},
            "fog": {"start_m": fog_start, "end_m": fog_end,
                    "density": fog_density, "color": fog_color},
            "ambient": {"color": ambient_color, "intensity": ambient_intensity},
            "sky": {
                "kind": "cubemap" if sky_kind == 1 else "gradient",
                "zenith_color": zenith,
                "horizon_color": horizon,
                "clouds_coverage": cloud_cov,
                "sun": {"direction": sun_dir, "color": sun_color,
                        "intensity": sun_intensity},
            },
        }
        out["race"] = {
            "laps": laps,
            "time_limit_s": time_limit,
            "countdown_s": countdown,
            "require_gate_order": bool(race_flags & 1),
            "respawn_mode": "last_checkpoint" if race_flags & 2 else "start",
            "no_laps": bool(race_flags & 4),
            "spawn_default": None if spawn_default == 0xFFFFFFFF else spawn_default,
            "spawn_freestyle": (None if spawn_freestyle == 0xFFFFFFFF
                                else spawn_freestyle),
            "gate_count": gate_count,
            "checkpoint_count": checkpoint_count,
            "trigger_count": trigger_count,
        }

    # --- MATL --------------------------------------------------------------
    materials = []
    if "MATL" in sections:
        entry, payload = sections["MATL"]
        _need(entry["elem_size"] == 64 and len(payload) == entry["count"] * 64,
              "MATL: expected 64-byte elements")
        for i in range(entry["count"]):
            o = i * 64
            mid, mclass, diffuse, detail, mflags = struct.unpack_from(
                "<5I", payload, o)
            alpha_ref = struct.unpack_from("<f", payload, o + 20)[0]
            tint = list(struct.unpack_from("<4f", payload, o + 24))
            emissive = struct.unpack_from("<f", payload, o + 40)[0]
            uv_scale = list(struct.unpack_from("<2f", payload, o + 44))
            uv_offset = list(struct.unpack_from("<2f", payload, o + 52))
            program_hash = struct.unpack_from("<I", payload, o + 60)[0]
            materials.append({
                "material_id": mid,
                "mat_class": mclass,
                "diffuse_tex": None if diffuse == 0xFFFFFFFF else diffuse,
                "detail_tex": None if detail == 0xFFFFFFFF else detail,
                "flags": mflags,
                "alpha_ref": alpha_ref,
                "tint": tint,
                "emissive": emissive,
                "uv_scale": uv_scale,
                "uv_offset": uv_offset,
                "program_hash": program_hash,
            })
    out["materials"] = materials

    # --- MESI / MESD -------------------------------------------------------
    meshes = []
    if "MESI" in sections:
        entry, payload = sections["MESI"]
        _need(entry["elem_size"] == 64 and len(payload) == entry["count"] * 64,
              "MESI: expected 64-byte elements")
        for i in range(entry["count"]):
            o = i * 64
            mesh_id, vfmt, vc, ic = struct.unpack_from("<4I", payload, o)
            voff, ioff = struct.unpack_from("<2Q", payload, o + 16)
            amin = list(struct.unpack_from("<3f", payload, o + 32))
            amax = list(struct.unpack_from("<3f", payload, o + 44))
            lod_next = struct.unpack_from("<I", payload, o + 56)[0]
            lod_dist = struct.unpack_from("<f", payload, o + 60)[0]
            meshes.append({
                "mesh_id": mesh_id,
                "vertex_format": vfmt,
                "vertex_count": vc,
                "index_count": ic,
                "vertex_offset": voff,
                "index_offset": ioff,
                "aabb_min": amin,
                "aabb_max": amax,
                "lod_next": None if lod_next == 0xFFFFFFFF else lod_next,
                "lod_distance_m": lod_dist,
            })
    out["meshes"] = meshes

    # --- TEXI / LMPI -------------------------------------------------------
    textures = []
    if "TEXI" in sections:
        entry, payload = sections["TEXI"]
        _need(entry["elem_size"] == 40 and len(payload) == entry["count"] * 40,
              "TEXI: expected 40-byte elements")
        for i in range(entry["count"]):
            o = i * 40
            tid, fmt, w, h, mips, tflags = struct.unpack_from("<6I", payload, o)
            doff, dsize, res = struct.unpack_from("<QII", payload, o + 24)
            textures.append({
                "tex_id": tid,
                "format": TEX_FORMATS.get(fmt, f"unknown_{fmt}"),
                "width": w, "height": h, "mip_count": mips,
                "flags": tflags, "data_offset": doff, "data_size": dsize,
                "reserved": res,
            })
    out["textures"] = textures

    lightmaps = []
    if "LMPI" in sections:
        entry, payload = sections["LMPI"]
        _need(entry["elem_size"] == 32 and len(payload) == entry["count"] * 32,
              "LMPI: expected 32-byte elements")
        for i in range(entry["count"]):
            o = i * 32
            pid, w, h, fmt = struct.unpack_from("<4I", payload, o)
            doff, dsize, ob = struct.unpack_from("<QII", payload, o + 16)
            lightmaps.append({
                "page_id": pid, "width": w, "height": h,
                "format": LM_FORMATS.get(fmt, f"unknown_{fmt}"),
                "data_offset": doff, "data_size": dsize,
                "overbright_scale_q8": ob,
            })
    out["lightmaps"] = lightmaps

    # --- SURF --------------------------------------------------------------
    surfaces = []
    if "SURF" in sections:
        entry, payload = sections["SURF"]
        _need(entry["elem_size"] == 48 and len(payload) == entry["count"] * 48,
              "SURF: expected 48-byte elements")
        for i in range(entry["count"]):
            o = i * 48
            sid, mesh_id = struct.unpack_from("<2I", payload, o)
            material_id, lm_page = struct.unpack_from("<2H", payload, o + 8)
            lm_rect = list(struct.unpack_from("<4f", payload, o + 12))
            first_index, index_count, sflags, leaf, batch = struct.unpack_from(
                "<5I", payload, o + 28)
            surfaces.append({
                "surface_id": sid, "mesh_id": mesh_id,
                "material_id": material_id,
                "lightmap_page": None if lm_page == 0xFFFF else lm_page,
                "lightmap_rect": lm_rect,
                "first_index": first_index, "index_count": index_count,
                "flags": sflags,
                "leaf_index": None if leaf == 0xFFFFFFFF else leaf,
                "batch_group": batch,
            })
    out["surfaces"] = surfaces

    # --- GRID --------------------------------------------------------------
    if "GRID" in sections:
        entry, payload = sections["GRID"]
        _need(len(payload) >= 32, "GRID: truncated header")
        origin_x, origin_z, dim_x, dim_z, cell_size, cell_count, reserved = \
            struct.unpack_from("<ffIIfIQ", payload, 0)
        _need(cell_count == dim_x * dim_z, "GRID: cell_count != dim_x*dim_z")
        _need(len(payload) == 32 + 16 * cell_count,
              "GRID: size does not match 32+16*cell_count")
        cells = []
        for i in range(cell_count):
            o = 32 + i * 16
            cx, cz = struct.unpack_from("<hh", payload, o)
            first_surf, surf_count, vis_offset = struct.unpack_from(
                "<3I", payload, o + 4)
            cells.append({"cx": cx, "cz": cz, "first_surf": first_surf,
                          "surf_count": surf_count, "vis_offset": vis_offset})
        out["grid"] = {
            "origin_x": origin_x, "origin_z": origin_z,
            "dim_x": dim_x, "dim_z": dim_z, "cell_size_m": cell_size,
            "cell_count": cell_count, "reserved": reserved, "cells": cells,
        }

    # --- PROP --------------------------------------------------------------
    props = []
    if "PROP" in sections:
        entry, payload = sections["PROP"]
        _need(entry["elem_size"] == 80 and len(payload) == entry["count"] * 80,
              "PROP: expected 80-byte elements")
        for i in range(entry["count"]):
            o = i * 80
            prop_id, mesh_id = struct.unpack_from("<2I", payload, o)
            material_id, pflags, anim_kind = struct.unpack_from("<HBB", payload, o + 8)
            position = list(struct.unpack_from("<3f", payload, o + 12))
            rotation = list(struct.unpack_from("<4f", payload, o + 24))
            scale = list(struct.unpack_from("<3f", payload, o + 40))
            amp, freq = struct.unpack_from("<2f", payload, o + 52)
            collider_id = struct.unpack_from("<I", payload, o + 60)[0]
            collider_half = list(struct.unpack_from("<3f", payload, o + 64))
            batch = struct.unpack_from("<I", payload, o + 76)[0]
            props.append({
                "prop_id": prop_id, "mesh_id": mesh_id,
                "material_id": material_id,
                "flags": pflags,
                "static": bool(pflags & 1),
                "blob_shadow": bool(pflags & 2),
                "animated": bool(pflags & 4),
                "has_lod": bool(pflags & 8),
                "anim_kind": ANIM_KINDS.get(anim_kind, f"unknown_{anim_kind}"),
                "position": position, "rotation": rotation, "scale": scale,
                "anim_amplitude": amp, "anim_frequency_hz": freq,
                "collider_id": None if collider_id == 0xFFFFFFFF else collider_id,
                "collider_half": collider_half, "batch_group": batch,
            })
    out["props"] = props

    # --- OCTR --------------------------------------------------------------
    if "OCTR" in sections:
        entry, payload = sections["OCTR"]
        _need(entry["elem_size"] == 24 and len(payload) == entry["count"] * 24,
              "OCTR: expected 24-byte elements")
        nodes = []
        for i in range(entry["count"]):
            o = i * 24
            center = list(struct.unpack_from("<3f", payload, o))
            half = struct.unpack_from("<f", payload, o + 12)[0]
            first_prop = struct.unpack_from("<I", payload, o + 16)[0]
            prop_count, mask, depth = struct.unpack_from(
                "<HBB", payload, o + 20)
            nodes.append({"center": center, "half_extent": half,
                          "first_prop": first_prop, "prop_count": prop_count,
                          "child_mask": mask, "depth": depth})
        out["octree"] = {"node_count": entry["count"], "nodes": nodes}

    # --- GATE --------------------------------------------------------------
    gates = []
    if "GATE" in sections:
        entry, payload = sections["GATE"]
        _need(entry["elem_size"] == 96 and len(payload) == entry["count"] * 96,
              "GATE: expected 96-byte elements")
        for i in range(entry["count"]):
            o = i * 96
            gate_id, kind = struct.unpack_from("<2I", payload, o)
            position = list(struct.unpack_from("<3f", payload, o + 8))
            rotation = list(struct.unpack_from("<4f", payload, o + 20))
            w, h = struct.unpack_from("<2f", payload, o + 36)
            pass_dir = list(struct.unpack_from("<3f", payload, o + 44))
            radius, approach, exit_m = struct.unpack_from("<3f", payload, o + 56)
            checkpoint, sflags = struct.unpack_from("<2I", payload, o + 68)
            light_color = list(struct.unpack_from("<3f", payload, o + 76))
            banner_tex, number = struct.unpack_from("<2I", payload, o + 88)
            gates.append({
                "gate_id": gate_id,
                "kind": GATE_KINDS.get(kind, f"unknown_{kind}"),
                "position": position, "rotation": rotation,
                "inner_size": [w, h],
                "pass_direction": pass_dir,
                "corridor_radius": radius, "approach_m": approach,
                "exit_m": exit_m, "checkpoint": checkpoint,
                "style_flags": sflags,
                "arrow": bool(sflags & 1), "banner": bool(sflags & 2),
                "light_mode": ("pulse" if sflags & 4 else
                               ("chase" if sflags & 8 else "solid")),
                "light_color": light_color,
                "banner_tex": None if banner_tex == 0xFFFFFFFF else banner_tex,
                "number": number,
            })
    out["gates"] = gates

    # --- CKPT --------------------------------------------------------------
    checkpoints = []
    if "CKPT" in sections:
        entry, payload = sections["CKPT"]
        _need(entry["elem_size"] == 64 and len(payload) == entry["count"] * 64,
              "CKPT: expected 64-byte elements")
        for i in range(entry["count"]):
            o = i * 64
            index, gate_idx = struct.unpack_from("<2I", payload, o)
            position = list(struct.unpack_from("<3f", payload, o + 8))
            rotation = list(struct.unpack_from("<4f", payload, o + 20))
            radius_m = struct.unpack_from("<f", payload, o + 36)[0]
            direction = list(struct.unpack_from("<3f", payload, o + 40))
            angle_tol = struct.unpack_from("<f", payload, o + 52)[0]
            kind = struct.unpack_from("<I", payload, o + 56)[0]
            checkpoints.append({
                "index": index,
                "gate_index": None if gate_idx == 0xFFFFFFFF else gate_idx,
                "position": position, "rotation": rotation,
                "radius_m": radius_m, "direction": direction,
                "angle_tolerance_deg": angle_tol,
                "kind": CKPT_KINDS.get(kind, f"unknown_{kind}"),
            })
    out["checkpoints"] = checkpoints

    # --- SPWN --------------------------------------------------------------
    spawns = []
    if "SPWN" in sections:
        entry, payload = sections["SPWN"]
        _need(entry["elem_size"] == 64 and len(payload) == entry["count"] * 64,
              "SPWN: expected 64-byte elements")
        for i in range(entry["count"]):
            o = i * 64
            spawn_id, kind = struct.unpack_from("<2I", payload, o)
            position = list(struct.unpack_from("<3f", payload, o + 8))
            rotation = list(struct.unpack_from("<4f", payload, o + 20))
            drone_class = struct.unpack_from("<I", payload, o + 36)[0]
            altitude = struct.unpack_from("<f", payload, o + 40)[0]
            sflags = struct.unpack_from("<I", payload, o + 44)[0]
            spawns.append({
                "spawn_id": spawn_id,
                "kind": SPAWN_KINDS.get(kind, f"unknown_{kind}"),
                "position": position, "rotation": rotation,
                "drone_class": DRONE_CLASS_NAMES.get(drone_class,
                                                     f"unknown_{drone_class}"),
                "altitude_agl_m": altitude, "flags": sflags,
            })
    out["spawns"] = spawns

    # --- TRIG --------------------------------------------------------------
    triggers = []
    if "TRIG" in sections:
        entry, payload = sections["TRIG"]
        count = entry["count"]
        _need(len(payload) >= count * 80, "TRIG: truncated element array")
        tail = payload[count * 80:]
        planes_all = []
        _need(len(tail) % 16 == 0, "TRIG: tail is not f32[4] aligned")
        for o in range(0, len(tail), 16):
            planes_all.append(list(struct.unpack_from("<4f", tail, o)))
        for i in range(count):
            o = i * 80
            tid = struct.unpack_from("<I", payload, o)[0]
            shape = payload[o + 4]
            action = payload[o + 5]
            once = payload[o + 6]
            position = list(struct.unpack_from("<3f", payload, o + 8))
            rotation = list(struct.unpack_from("<4f", payload, o + 20))
            size = list(struct.unpack_from("<3f", payload, o + 36))
            radius_m = struct.unpack_from("<f", payload, o + 48)[0]
            action_index = struct.unpack_from("<I", payload, o + 52)[0]
            cooldown = struct.unpack_from("<f", payload, o + 56)[0]
            sound_id = struct.unpack_from("<I", payload, o + 60)[0]
            plane_offset, plane_count = struct.unpack_from("<2I", payload, o + 64)
            _need(plane_offset + plane_count <= len(planes_all),
                  f"TRIG[{i}]: plane range out of tail bounds")
            action_name = ACTION_NAMES.get(action, f"unknown_{action}")
            planes = planes_all[plane_offset:plane_offset + plane_count]
            sound = _get_str(strings, sound_id)
            text = (_get_str(strings, action_index)
                    if action_name == "message" else None)
            triggers.append({
                "trigger_id": tid,
                "shape": SHAPE_NAMES.get(shape, f"unknown_{shape}"),
                "action": action_name,
                "once": bool(once),
                "position": position, "rotation": rotation, "size": size,
                "radius_m": radius_m, "action_index": action_index,
                "text": text, "cooldown_s": cooldown, "sound": sound,
                "plane_offset": plane_offset, "plane_count": plane_count,
                "planes": planes,
            })
    out["triggers"] = triggers

    # --- COLL / CBVH -------------------------------------------------------
    colliders = []
    if "COLL" in sections:
        entry, payload = sections["COLL"]
        count = entry["count"]
        _need(len(payload) >= count * 64, "COLL: truncated element array")
        tail = payload[count * 64:]
        _need(len(tail) % 4 == 0, "COLL: tail is not f32 aligned")
        for i in range(count):
            o = i * 64
            cid, ctype, surface, cflags = struct.unpack_from("<IBBH", payload, o)
            position = list(struct.unpack_from("<3f", payload, o + 8))
            rotation = list(struct.unpack_from("<4f", payload, o + 20))
            half = list(struct.unpack_from("<3f", payload, o + 36))
            friction, restitution = struct.unpack_from("<2f", payload, o + 48)
            prim_offset, prim_count = struct.unpack_from("<2I", payload, o + 56)
            colliders.append({
                "collider_id": cid,
                "type": COLLIDER_TYPES.get(ctype, f"unknown_{ctype}"),
                "surface": SURFACE_NAMES.get(surface, f"unknown_{surface}"),
                "flags": cflags,
                "flag_names": _flags_names(cflags, COLLIDER_FLAGS),
                "position": position, "rotation": rotation,
                "half_extents": half, "friction": friction,
                "restitution": restitution, "prim_offset": prim_offset,
                "prim_count": prim_count,
            })
        out["collider_tail"] = {"size": len(tail),
                                "xxh64": f"0x{xxh64(tail, 0):016x}"}
    out["colliders"] = colliders

    if "CBVH" in sections:
        entry, payload = sections["CBVH"]
        _need(entry["elem_size"] == 32 and len(payload) == entry["count"] * 32,
              "CBVH: expected 32-byte elements")
        nodes = []
        for i in range(entry["count"]):
            o = i * 32
            mn = list(struct.unpack_from("<3f", payload, o))
            mx = list(struct.unpack_from("<3f", payload, o + 12))
            a, b = struct.unpack_from("<2I", payload, o + 24)
            nodes.append({"mins": mn, "maxs": mx, "a": a, "b": b})
        out["collider_bvh"] = {"node_count": entry["count"], "nodes": nodes}

    # --- AUDI --------------------------------------------------------------
    audio = []
    if "AUDI" in sections:
        entry, payload = sections["AUDI"]
        _need(entry["elem_size"] == 64 and len(payload) == entry["count"] * 64,
              "AUDI: expected 64-byte elements")
        for i in range(entry["count"]):
            o = i * 64
            aid = struct.unpack_from("<I", payload, o)[0]
            position = list(struct.unpack_from("<3f", payload, o + 4))
            sound_id = struct.unpack_from("<I", payload, o + 16)[0]
            gain_db, radius_m = struct.unpack_from("<2f", payload, o + 20)
            loop, has_cone = struct.unpack_from("<2B", payload, o + 28)
            cone_dir = list(struct.unpack_from("<3f", payload, o + 32))
            inner, outer, outer_gain, jitter = struct.unpack_from(
                "<4f", payload, o + 44)
            audio.append({
                "id": aid, "position": position,
                "sound": _get_str(strings, sound_id),
                "gain_db": gain_db, "radius_m": radius_m,
                "loop": bool(loop), "has_cone": bool(has_cone),
                "cone_dir": cone_dir, "cone_inner_deg": inner,
                "cone_outer_deg": outer, "cone_outer_gain_db": outer_gain,
                "pitch_jitter": jitter,
            })
    out["audio_emitters"] = audio

    # --- NAVG --------------------------------------------------------------
    if "NAVG" in sections:
        entry, payload = sections["NAVG"]
        _need(len(payload) >= 16, "NAVG: truncated header")
        agent_radius, max_climb, node_count, edge_count = struct.unpack_from(
            "<ffII", payload, 0)
        _need(len(payload) == 16 + 24 * node_count + 12 * edge_count,
              "NAVG: size does not match header counts")
        nodes = []
        for i in range(node_count):
            o = 16 + 24 * i
            position = list(struct.unpack_from("<3f", payload, o))
            clearance = struct.unpack_from("<f", payload, o + 12)[0]
            nflags = struct.unpack_from("<I", payload, o + 16)[0]
            nodes.append({
                "position": position, "clearance_m": clearance,
                "flags": nflags, "flag_names": _flags_names(nflags, NAV_NODE_FLAGS),
            })
        ebase = 16 + 24 * node_count
        edges = []
        for i in range(edge_count):
            o = ebase + 12 * i
            a, b = struct.unpack_from("<2H", payload, o)
            speed = struct.unpack_from("<f", payload, o + 4)[0]
            eflags = struct.unpack_from("<I", payload, o + 8)[0]
            edges.append({"a": a, "b": b, "speed_hint_m_s": speed,
                          "bidirectional": bool(eflags & 1), "flags": eflags})
        out["nav"] = {
            "agent_radius_m": agent_radius,
            "max_climb_deg": max_climb,
            "node_count": node_count,
            "edge_count": edge_count,
            "nodes": nodes,
            "edges": edges,
        }

    # --- BSPL / LEAF / PVSD ------------------------------------------------
    if "BSPL" in sections:
        entry, payload = sections["BSPL"]
        _need(entry["elem_size"] == 32 and len(payload) == entry["count"] * 32,
              "BSPL: expected 32-byte elements")
        nodes = []
        for i in range(entry["count"]):
            o = i * 32
            plane = list(struct.unpack_from("<4f", payload, o))
            front, back, leaf = struct.unpack_from("<iiI", payload, o + 16)
            nodes.append({"plane": plane, "front": front, "back": back,
                          "leaf_index": None if leaf == 0xFFFFFFFF else leaf})
        out["bsp"] = {"nodes": nodes}
    if "LEAF" in sections:
        entry, payload = sections["LEAF"]
        _need(entry["elem_size"] == 48 and len(payload) == entry["count"] * 48,
              "LEAF: expected 48-byte elements")
        leafs = []
        for i in range(entry["count"]):
            o = i * 48
            first_surf, surf_count = struct.unpack_from("<2I", payload, o)
            mins = list(struct.unpack_from("<3f", payload, o + 8))
            maxs = list(struct.unpack_from("<3f", payload, o + 20))
            pvs_off, pvs_size, cluster, lflags = struct.unpack_from(
                "<4I", payload, o + 32)
            leafs.append({"first_surface": first_surf,
                          "surface_count": surf_count, "mins": mins,
                          "maxs": maxs, "pvs_offset": pvs_off,
                          "pvs_size": pvs_size, "cluster_id": cluster,
                          "flags": lflags})
        out.setdefault("bsp", {})["leafs"] = leafs
    if "PVSD" in sections:
        entry, payload = sections["PVSD"]
        out["pvsd"] = {"size": len(payload),
                       "xxh64": f"0x{xxh64(payload, 0):016x}",
                       "byte_count": len(payload)}

    # --- bulk payload digests ----------------------------------------------
    digests = {}
    for tag in ("MESD", "TEXD", "LMPD"):
        if tag in sections:
            payload = sections[tag][1]
            digests[tag] = {"size": len(payload),
                            "xxh64": f"0x{xxh64(payload, 0):016x}"}
    out["payload_digests"] = digests

    return out
