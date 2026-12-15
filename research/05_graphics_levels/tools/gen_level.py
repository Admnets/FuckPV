#!/usr/bin/env python3
"""Generate example_level.json for the Agent 05 deliverable and self-check it.

Deterministic: no randomness, no time. Re-running produces byte-identical output
(except no timestamps are written at all).

Rules enforced by this script (same ones the real validator V-* implements):
  G1  gate inner opening >= 0.60 m
  G2  drone envelope radius 0.16 m, required clearance >= 0.10 m per side
  G3  pass_direction == normalize(rot * (0,0,-1)) within 1e-3
  G4  consecutive gate centres 8..120 m apart
  G5  horizontal turn at a gate <= 90 deg
  G6  gate corridor (radius, approach, exit) intersects no collider AABB
  G7  every gate is inside world.bounds
"""
import json
import math
import os
import sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "example_level.json")

DRONE_R = 0.16

# --- loop definition -------------------------------------------------------
# (angle_deg, radius_m, centre_height_m, width_m, height_m, kind, checkpoint)
GATE_DEFS = [
    (150.0, 58.0, 2.60, 2.00, 2.00, "start_finish", 0),
    (88.0, 66.0, 3.20, 1.50, 1.50, "race", 1),
    (25.0, 54.0, 2.20, 1.50, 1.50, "race", 2),
    (-40.0, 46.0, 5.00, 1.60, 1.60, "race", 3),
    (-105.0, 60.0, 2.40, 1.50, 1.50, "race", 4),
    (-170.0, 68.0, 3.00, 1.50, 1.50, "race", 5),
]


def gate_centre(angle_deg, radius, height):
    a = math.radians(angle_deg)
    return [radius * math.cos(a), height, radius * math.sin(a)]


def sub(a, b):
    return [a[i] - b[i] for i in range(3)]


def norm(v):
    n = math.sqrt(sum(c * c for c in v))
    return [c / n for c in v] if n > 1e-12 else [0.0, 0.0, 0.0]


def quat_yaw_from_dir(d):
    """Rotation about +Y such that rot*(0,0,-1) == d (d horizontal)."""
    yaw = math.atan2(-d[0], -d[2])
    return [0.0, math.sin(yaw * 0.5), 0.0, math.cos(yaw * 0.5)]


def quat_rotate(q, v):
    x, y, z, w = q
    # v' = v + 2 * cross(q.xyz, cross(q.xyz, v) + w*v)
    cx = y * v[2] - z * v[1]
    cy = z * v[0] - x * v[2]
    cz = x * v[1] - y * v[0]
    tx = cx + w * v[0]
    ty = cy + w * v[1]
    tz = cz + w * v[2]
    return [
        v[0] + 2.0 * (y * tz - z * ty),
        v[1] + 2.0 * (z * tx - x * tz),
        v[2] + 2.0 * (x * ty - y * tx),
    ]


def r3(x):
    return round(float(x), 4)


def vec(v):
    return [r3(c) for c in v]


def circle(angle_deg, radius):
    a = math.radians(angle_deg)
    return radius * math.cos(a), radius * math.sin(a)


# --- gate build ------------------------------------------------------------
centres = [gate_centre(a, r, h) for a, r, h, *_ in GATE_DEFS]
n = len(centres)

gates = []
for i, (angle, radius, height, w, h, kind, cp) in enumerate(GATE_DEFS):
    nxt = centres[(i + 1) % n]
    prv = centres[(i - 1) % n]
    chord = sub(nxt, centres[i])
    d = norm([chord[0], 0.0, chord[2]])          # gates are vertical: heading is horizontal
    chord_in = sub(centres[i], prv)
    din = norm([chord_in[0], 0.0, chord_in[2]])
    q = quat_yaw_from_dir(d)
    corridor_r = round(min(w, h) / 2.0 - 0.20, 3)
    gates.append(
        {
            "id": "gate_%02d" % i,
            "kind": kind,
            "transform": {"position": vec(centres[i]), "rotation": [r3(c) for c in q]},
            "inner_size": {"width_m": w, "height_m": h},
            "frame": {"thickness_m": 0.09, "depth_m": 0.12, "feet": "poles" if height < 4.0 else "none"},
            "pass_direction": vec(d),
            "corridor": {"radius_m": corridor_r, "approach_m": 18.0, "exit_m": 12.0},
            "checkpoint": cp,
            "style": {
                "number": i,
                "light_color": [0.2, 1.6, 2.4] if kind == "start_finish" else [2.4, 0.9, 0.15],
                "light_mode": "chase",
                "light_intensity": 2.5,
                "arrow": True,
                "banner_text": "START" if kind == "start_finish" else None,
            },
        }
    )
    # G5: turn angle between incoming and outgoing heading
    dot = max(-1.0, min(1.0, sum(din[k] * d[k] for k in range(3))))
    turn = math.degrees(math.acos(dot))
    assert turn <= 90.0, "gate %d turn %.1f deg" % (i, turn)
    # G3: quaternion consistency
    p = quat_rotate(q, [0.0, 0.0, -1.0])
    assert sum((p[k] - d[k]) ** 2 for k in range(3)) < 1e-6, "gate %d direction mismatch" % i
    # G4: spacing
    dist = math.dist(centres[i], nxt)
    assert 8.0 <= dist <= 120.0, "gate %d spacing %.1f" % (i, dist)
    # G1/G2
    assert w >= 0.60 and h >= 0.60
    assert min(w, h) / 2.0 - DRONE_R >= 0.10

# banner_text null is not in the schema (type string) -> drop when None
for g in gates:
    if g["style"].get("banner_text") is None:
        del g["style"]["banner_text"]

# --- checkpoints -----------------------------------------------------------
checkpoints = []
for i, g in enumerate(gates):
    checkpoints.append(
        {
            "index": i,
            "gate_id": g["id"],
            "transform": {"position": g["transform"]["position"], "rotation": g["transform"]["rotation"]},
            "radius_m": round(min(g["inner_size"]["width_m"], g["inner_size"]["height_m"]) / 2.0, 3),
            "kind": "gate",
            "direction": g["pass_direction"],
            "angle_tolerance_deg": 75.0,
        }
    )

# --- spawn ---------------------------------------------------------------
g0 = gates[0]
d0 = g0["pass_direction"]
spawn_pos = [centres[0][k] - d0[k] * 16.0 for k in range(3)]
spawn_pos[1] = 1.20

spawn_points = [
    {
        "id": "sp_race_a",
        "transform": {"position": vec(spawn_pos), "rotation": g0["transform"]["rotation"]},
        "kind": "race",
        "drone_class": "5inch_open",
        "altitude_agl_m": 1.2,
        "clearance_check": True,
    },
    {
        "id": "sp_race_b",
        "transform": {
            "position": vec([spawn_pos[0] + 2.5, 1.2, spawn_pos[2] + 2.5]),
            "rotation": g0["transform"]["rotation"],
        },
        "kind": "race",
        "drone_class": "5inch_open",
        "altitude_agl_m": 1.2,
        "clearance_check": True,
    },
    {
        "id": "sp_freestyle",
        "transform": {"position": [0.0, 1.2, 22.0], "rotation": [0.0, 1.0, 0.0, 0.0]},
        "kind": "freestyle",
        "drone_class": "5inch_freestyle",
        "altitude_agl_m": 1.2,
        "clearance_check": True,
    },
]

# --- colliders -------------------------------------------------------------
colliders = [
    {
        "id": "col_ground",
        "type": "box",
        "transform": {"position": [0.0, -0.5, 0.0]},
        "half_extents": [132.0, 0.5, 132.0],
        "material": {"friction": 0.85, "restitution": 0.10, "surface": "dirt"},
        "flags": ["solid"],
    },
    {
        "id": "col_start_gantry",
        "type": "box",
        "transform": {"position": vec([centres[0][0], 6.2, centres[0][2]]), "rotation": g0["transform"]["rotation"]},
        "half_extents": [2.6, 0.45, 0.35],
        "material": {"friction": 0.5, "restitution": 0.15, "surface": "metal"},
        "flags": ["solid"],
    },
]

# Warehouse block inside the loop (radius 12..30), never on the racing line.
for k, (ang, rad, sx, sy, sz) in enumerate(
    [(60.0, 22.0, 9.0, 3.5, 7.0), (140.0, 26.0, 11.0, 4.0, 8.0), (-10.0, 28.0, 12.0, 5.0, 9.0)]
):
    x, z = circle(ang, rad)
    colliders.append(
        {
            "id": "col_warehouse_%02d" % k,
            "type": "box",
            "transform": {"position": [r3(x), r3(sy), r3(z)], "rotation": [0.0, 0.3827, 0.0, 0.9239]},
            "half_extents": [sx, sy, sz],
            "material": {"friction": 0.7, "restitution": 0.05, "surface": "concrete"},
            "flags": ["solid"],
        }
    )

# Container stacks outside the loop.
for k, (ang, rad, h) in enumerate([(120.0, 92.0, 1.3), (-75.0, 88.0, 2.6), (10.0, 95.0, 1.3)]):
    x, z = circle(ang, rad)
    colliders.append(
        {
            "id": "col_container_%02d" % k,
            "type": "box",
            "transform": {"position": [r3(x), r3(h), r3(z)]},
            "half_extents": [6.1, 1.3, 2.45],
            "material": {"friction": 0.55, "restitution": 0.12, "surface": "metal"},
            "flags": ["solid"],
        }
    )

# Convex ramp near the elevated gate (approximation of a wedge, 8 points).
ramp_x, ramp_z = circle(-40.0, 66.0)
colliders.append(
    {
        "id": "col_ramp",
        "type": "convex",
        "transform": {"position": [r3(ramp_x), 0.0, r3(ramp_z)], "rotation": [0.0, 0.7071, 0.0, 0.7071]},
        "vertices": [
            [-4.0, 0.0, -3.0],
            [4.0, 0.0, -3.0],
            [4.0, 0.0, 3.0],
            [-4.0, 0.0, 3.0],
            [-4.0, 2.4, 3.0],
            [4.0, 2.4, 3.0],
            [-4.0, 2.4, 2.2],
            [4.0, 2.4, 2.2],
        ],
        "material": {"friction": 0.9, "restitution": 0.05, "surface": "wood"},
        "flags": ["solid"],
    }
)

# Rock arch over the northern straight, trimesh collider.
colliders.append(
    {
        "id": "col_rock_arch",
        "type": "trimesh",
        "transform": {"position": vec([circle(88.0, 74.0)[0], 0.0, circle(88.0, 74.0)[1]])},
        "mesh": "mesh://levels/ridge_loop/meshes/rock_arch.mtmesh",
        "material": {"friction": 0.8, "restitution": 0.08, "surface": "dirt"},
        "flags": ["solid"],
    }
)

# --- gate corridor vs collider AABB (G6) -----------------------------------
for g in gates:
    c = g["transform"]["position"]
    d = g["pass_direction"]
    r = g["corridor"]["radius_m"]
    a = g["corridor"]["approach_m"]
    e = g["corridor"]["exit_m"]
    lo = [min(c[k] - d[k] * a, c[k] + d[k] * e) - r for k in range(3)]
    hi = [max(c[k] - d[k] * a, c[k] + d[k] * e) + r for k in range(3)]
    for col in colliders:
        if col["type"] not in ("box", "convex"):
            continue
        cp = col["transform"]["position"]
        he = col.get("half_extents", [3.0, 3.0, 3.0])
        clo = [cp[k] - he[k] for k in range(3)]
        chi = [cp[k] + he[k] for k in range(3)]
        overlap = all(lo[k] <= chi[k] and hi[k] >= clo[k] for k in range(3))
        assert not overlap, "gate %s corridor overlaps %s" % (g["id"], col["id"])
    # G7
    for k in range(3):
        assert -140.0 <= c[k] <= 140.0

# --- static geometry -------------------------------------------------------
static_geometry = [
    {
        "id": "sg_terrain",
        "mesh": "mesh://levels/ridge_loop/meshes/terrain.mtmesh",
        "material": {"id": "mat://shared/terrain_dirt", "variant": "lightmap", "uv_scale": [1.0, 1.0]},
        "transform": {"position": [0.0, 0.0, 0.0]},
        "lightmap": {"mode": "bake", "luxels_per_meter": 6.0, "cast_shadow": False, "receive_shadow": True},
        "collision": "mesh",
        "flags": [],
    },
    {
        "id": "sg_race_surface",
        "mesh": "mesh://levels/ridge_loop/meshes/track_ribbon.mtmesh",
        "material": {"id": "mat://shared/asphalt_worn", "variant": "lightmap", "uv_scale": [0.5, 0.5]},
        "transform": {"position": [0.0, 0.02, 0.0]},
        "lightmap": {"mode": "bake", "luxels_per_meter": 12.0},
        "collision": "mesh",
        "flags": ["detail"],
    },
    {
        "id": "sg_warehouse_a",
        "mesh": "mesh://levels/ridge_loop/meshes/warehouse_a.mtmesh",
        "material": {"id": "mat://shared/concrete_panel", "variant": "lightmap"},
        "transform": {"position": [0.0, 0.0, 0.0]},
        "lightmap": {"mode": "bake", "luxels_per_meter": 8.0},
        "collision": "box",
        "flags": [],
        "lod": {"distances_m": [40.0, 110.0], "meshes": ["mesh://levels/ridge_loop/meshes/warehouse_a.mtmesh", "mesh://levels/ridge_loop/meshes/warehouse_a_l1.mtmesh"], "screen_min_px": 140.0, "cull_distance_m": 260.0},
    },
    {
        "id": "sg_wall_north",
        "mesh": "mesh://levels/ridge_loop/meshes/perimeter_wall.mtmesh",
        "material": {"id": "mat://shared/concrete_block", "variant": "lightmap"},
        "transform": {"position": [0.0, 0.0, -96.0]},
        "lightmap": {"mode": "bake", "luxels_per_meter": 4.0},
        "collision": "convex",
        "flags": [],
    },
    {
        "id": "sg_gantry_frame",
        "mesh": "mesh://shared/meshes/start_gantry.mtmesh",
        "material": {"id": "mat://shared/steel_painted", "variant": "lightmap", "tint": [0.9, 0.9, 0.95, 1.0]},
        "transform": {"position": vec([centres[0][0], 0.0, centres[0][2]]), "rotation": g0["transform"]["rotation"]},
        "lightmap": {"mode": "bake", "luxels_per_meter": 16.0},
        "collision": "none",
        "flags": [],
    },
    {
        "id": "sg_rock_arch",
        "mesh": "mesh://levels/ridge_loop/meshes/rock_arch.mtmesh",
        "material": {"id": "mat://shared/rock_cliff", "variant": "lightmap"},
        "transform": {"position": vec([circle(88.0, 74.0)[0], 0.0, circle(88.0, 74.0)[1]])},
        "lightmap": {"mode": "bake", "luxels_per_meter": 8.0},
        "collision": "mesh",
        "flags": [],
    },
    {
        "id": "sg_spectator_stand",
        "mesh": "mesh://levels/ridge_loop/meshes/spectator_stand.mtmesh",
        "material": {"id": "mat://shared/wood_planks", "variant": "vertexlit"},
        "transform": {"position": vec([centres[0][0] + 18.0, 0.0, centres[0][2] + 6.0])},
        "lightmap": {"mode": "vertex"},
        "collision": "convex",
        "flags": [],
    },
]

# --- props -----------------------------------------------------------------
props = []
prop_specs = [
    ("pr_flag_a", "mesh://shared/meshes/flag_2x1.mtmesh", [centres[0][0] + 4.5, 2.5, centres[0][2] + 3.0], "flag"),
    ("pr_flag_b", "mesh://shared/meshes/flag_2x1.mtmesh", [centres[0][0] - 4.5, 2.5, centres[0][2] + 3.0], "flag"),
    ("pr_tent_a", "mesh://shared/meshes/tent_3x3.mtmesh", [centres[0][0] + 14.0, 0.0, centres[0][2] + 14.0], "none"),
    ("pr_generator", "mesh://shared/meshes/generator_box.mtmesh", [centres[0][0] + 11.0, 0.0, centres[0][2] + 17.0], "none"),
    ("pr_light_tower_a", "mesh://shared/meshes/light_tower.mtmesh", [circle(25.0, 40.0)[0], 0.0, circle(25.0, 40.0)[1]], "none"),
    ("pr_light_tower_b", "mesh://shared/meshes/light_tower.mtmesh", [circle(-105.0, 44.0)[0], 0.0, circle(-105.0, 44.0)[1]], "none"),
    ("pr_barrel_a", "mesh://shared/meshes/barrel.mtmesh", [circle(25.0, 38.0)[0], 0.0, circle(25.0, 38.0)[1]], "none"),
    ("pr_barrel_b", "mesh://shared/meshes/barrel.mtmesh", [circle(25.0, 39.5)[0], 0.0, circle(25.0, 39.5)[1]], "none"),
    ("pr_tower_crate", "mesh://shared/meshes/crate.mtmesh", [circle(-40.0, 66.0)[0], 2.45, circle(-40.0, 66.0)[1]], "none"),
]
for pid, mesh, pos, anim in prop_specs:
    p = {
        "id": pid,
        "mesh": mesh,
        "material": {"id": "mat://shared/prop_atlas", "variant": "vertexlit"},
        "transform": {"position": vec(pos)},
        "static": anim == "none",
        "shadow": "blob",
        "collider": {"type": "box", "half_extents": [0.4, 0.6, 0.4], "offset": [0.0, 0.6, 0.0]},
    }
    if anim != "none":
        p["animation"] = {"kind": anim, "amplitude_m": 0.12, "frequency_hz": 1.4, "axis": [0.0, 0.0, 1.0]}
    props.append(p)

# --- triggers --------------------------------------------------------------
triggers = []
for i, g in enumerate(gates):
    triggers.append(
        {
            "id": "trg_cp_%02d" % i,
            "shape": {
                "type": "box",
                "transform": {"position": g["transform"]["position"], "rotation": g["transform"]["rotation"]},
                "size": [g["inner_size"]["width_m"] + 0.6, g["inner_size"]["height_m"] + 0.6, 1.2],
            },
            "action": {"type": "checkpoint", "checkpoint_index": i},
            "once": False,
            "cooldown_s": 1.0,
        }
    )

triggers.append(
    {
        "id": "trg_finish",
        "shape": {
            "type": "box",
            "transform": {"position": g0["transform"]["position"], "rotation": g0["transform"]["rotation"]},
            "size": [g0["inner_size"]["width_m"] + 0.6, g0["inner_size"]["height_m"] + 0.6, 1.2],
        },
        "action": {"type": "finish"},
        "once": False,
        "cooldown_s": 2.0,
    }
)

triggers.append(
    {
        "id": "trg_reset_pit",
        "shape": {"type": "box", "transform": {"position": [0.0, -6.0, 0.0]}, "size": [260.0, 8.0, 260.0]},
        "action": {"type": "reset"},
        "once": False,
        "cooldown_s": 1.0,
    }
)

triggers.append(
    {
        "id": "trg_audio_crowd",
        "shape": {"type": "sphere", "transform": {"position": vec([centres[0][0] + 18.0, 2.0, centres[0][2] + 10.0])}, "radius_m": 22.0},
        "action": {"type": "audio", "sound": "snd://shared/crowd_loop.ogg", "gain_db": -6.0},
        "once": False,
        "cooldown_s": 0.0,
    }
)

triggers.append(
    {
        "id": "trg_msg_final_lap",
        "shape": {"type": "box", "transform": {"position": g0["transform"]["position"], "rotation": g0["transform"]["rotation"]}, "size": [4.0, 4.0, 2.0]},
        "action": {"type": "message", "text": "FINAL LAP"},
        "once": False,
        "cooldown_s": 30.0,
    }
)

# --- audio -----------------------------------------------------------------
audio_emitters = [
    {"id": "au_crowd", "position": vec([centres[0][0] + 18.0, 2.0, centres[0][2] + 10.0]), "sound": "snd://shared/crowd_loop.ogg", "gain_db": -4.0, "radius_m": 45.0, "loop": True},
    {"id": "au_generator", "position": vec([centres[0][0] + 11.0, 0.6, centres[0][2] + 17.0]), "sound": "snd://shared/generator_loop.ogg", "gain_db": -10.0, "radius_m": 18.0, "loop": True, "cone": {"direction": [0.0, 0.0, -1.0], "inner_deg": 70.0, "outer_deg": 140.0, "outer_gain_db": -9.0}},
    {"id": "au_wind_ridge", "position": [0.0, 22.0, -88.0], "sound": "snd://shared/wind_ridge_loop.ogg", "gain_db": -14.0, "radius_m": 120.0, "loop": True, "pitch_jitter": 0.05},
]

# --- nav -------------------------------------------------------------------
nav_nodes = []
nav_edges = []
for i in range(n):
    c = centres[i]
    d = gates[i]["pass_direction"]
    pre = [c[k] - d[k] * 9.0 for k in range(3)]
    post = [c[k] + d[k] * 9.0 for k in range(3)]
    nav_nodes.append({"id": i * 2, "position": vec(pre), "clearance_m": 0.8, "flags": ["gate"]})
    nav_nodes.append({"id": i * 2 + 1, "position": vec(post), "clearance_m": 0.8, "flags": ["gate"]})
for i in range(n):
    nav_edges.append({"a": i * 2, "b": i * 2 + 1, "speed_hint_m_s": 14.0, "bidirectional": False})
    nav_edges.append({"a": i * 2 + 1, "b": ((i + 1) % n) * 2, "speed_hint_m_s": 18.0, "bidirectional": False})

# --- assembly --------------------------------------------------------------
level = {
    "format_version": "1.0",
    "meta": {
        "id": "ridge_loop",
        "name": "Ridge Loop",
        "mode": "race",
        "author": "mt_levelgen",
        "license": "CC0-1.0",
        "description": "Six-gate technical loop on a wind-swept ridge: open terrain, three warehouse blocks inside the loop, one elevated gate on a wooden ramp, spectator stand and start gantry at the line.",
        "created": "2026-12-14",
        "modified": "2026-12-14",
        "difficulty": 3,
        "tags": ["race", "outdoor", "6-gate", "wind"],
        "class": "5inch_open",
        "thumbnail": "tex://levels/ridge_loop/thumb.png",
        "preview_camera": {"position": [-38.0, 26.0, 74.0], "yaw_deg": 232.0, "pitch_deg": -16.0, "roll_deg": 0.0, "fov_h_deg": 90.0, "cam_tilt_deg": 0.0},
        "build": {"lightmap_quality": "normal", "bake_bounce": 1, "detail_props": True, "merge_static_props": True},
    },
    "world": {
        "bounds": {"min": [-140.0, -2.0, -140.0], "max": [140.0, 80.0, 140.0]},
        "geometry_mode": "grid",
        "grid": {"cell_size_m": 24.0, "pvs_mode": "heightfield", "pvs_eye_height_m": 1.5},
        "sky": {
            "kind": "gradient",
            "zenith_color": [0.10, 0.20, 0.42],
            "horizon_color": [0.62, 0.58, 0.50],
            "ground_color": [0.16, 0.14, 0.12],
            "sun": {"direction": [-0.42, 0.72, 0.55], "color": [1.0, 0.92, 0.78], "intensity": 2.2, "angular_radius_deg": 0.8, "disc": True},
            "clouds": {"coverage": 0.42, "scale": 1.3, "speed_m_s": 3.0, "height_m": 1100.0},
            "stars": False,
        },
        "fog": {"mode": "exp2", "color": [0.58, 0.56, 0.52], "start_m": 60.0, "end_m": 240.0, "density": 0.0045, "height_falloff": 0.35, "ground_z": 0.0},
        "ambient": {"color": [0.24, 0.27, 0.33], "intensity": 1.0, "cube_map": "tex://shared/sky_probe_16.ktx"},
        "wind_volumes": [
            {"id": "wv_ridge", "shape": "aabb", "aabb": {"min": [-140.0, 8.0, -140.0], "max": [140.0, 60.0, 140.0]}, "direction": [0.82, 0.0, 0.57], "speed_m_s": 6.5, "gust_m_s": 3.0, "turbulence": 0.25, "priority": 0},
            {"id": "wv_gully", "shape": "cylinder", "center": [40.0, 0.0, -70.0], "radius_m": 26.0, "height_m": 14.0, "direction": [0.0, 0.0, -1.0], "speed_m_s": 9.0, "gust_m_s": 4.5, "turbulence": 0.4, "priority": 10},
        ],
        "lightmap": {"page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 8.0, "overbright_scale": 2.0, "bounce": 1},
        "detail_props": {
            "enabled": True,
            "max_instances": 3500,
            "cell_m": 6.0,
            "rules": [
                {"mesh": "mesh://shared/meshes/grass_tuft.mtmesh", "density_per_m2": 0.35, "scale_range": [0.7, 1.3], "material": "mat://shared/foliage_atlas", "on_material": "mat://shared/terrain_dirt", "max_slope_deg": 30.0},
                {"mesh": "mesh://shared/meshes/rock_small.mtmesh", "density_per_m2": 0.02, "scale_range": [0.5, 1.8], "material": "mat://shared/prop_atlas", "max_slope_deg": 45.0},
            ],
        },
    },
    "static_geometry": static_geometry,
    "props": props,
    "gates": gates,
    "checkpoints": checkpoints,
    "spawn_points": spawn_points,
    "triggers": triggers,
    "colliders": colliders,
    "audio_emitters": audio_emitters,
    "race": {
        "laps": 3,
        "time_limit_s": 210.0,
        "class": "5inch_open",
        "require_gate_order": True,
        "countdown_s": 3.0,
        "start_gate": "gate_00",
        "finish_gate": "gate_00",
        "respawn": {"mode": "last_checkpoint", "delay_s": 1.5, "max_respawns": 3},
        "penalties": {"missed_gate_s": 5.0, "wrong_direction": "ignore"},
        "leaderboard": {"track_id": "ridge_loop_v1"},
    },
    "nav": {"agent_radius_m": 0.25, "max_climb_deg": 35.0, "nodes": nav_nodes, "edges": nav_edges},
    "editor_hints": {
        "grid_m": 1.0,
        "snap_m": 0.25,
        "notes": "Racing line is counter-clockwise seen from above (+X to +Z). Gate 03 sits at 5 m on the ramp; keep approach clear for 18 m.",
        "camera_bookmarks": [
            {"name": "start", "pose": {"position": [-30.0, 3.0, 30.0], "yaw_deg": 210.0, "pitch_deg": -4.0, "fov_h_deg": 120.0, "cam_tilt_deg": 25.0}},
            {"name": "ramp", "pose": {"position": [-20.0, 18.0, -48.0], "yaw_deg": 300.0, "pitch_deg": -22.0, "fov_h_deg": 90.0, "cam_tilt_deg": 0.0}},
        ],
        "hidden": False,
    },
}

os.makedirs(os.path.dirname(OUT), exist_ok=True)
with open(OUT, "w", encoding="utf-8", newline="\n") as f:
    json.dump(level, f, indent=2, ensure_ascii=False)
    f.write("\n")

print("wrote", os.path.normpath(OUT))
print("gates", len(gates), "checkpoints", len(checkpoints), "colliders", len(colliders), "props", len(props), "triggers", len(triggers))

# --- schema validation -----------------------------------------------------
try:
    import jsonschema
except ImportError:
    print("jsonschema not installed; skipped")
    sys.exit(0)

here = os.path.dirname(os.path.abspath(__file__))
schema = json.load(open(os.path.join(here, "..", "level_schema.json"), encoding="utf-8"))
validator = jsonschema.Draft202012Validator(schema)
errors = sorted(validator.iter_errors(level), key=lambda e: list(e.path))
if errors:
    for e in errors[:20]:
        print("SCHEMA ERROR at", "/".join(map(str, e.path)), ":", e.message)
    sys.exit(1)
print("schema OK (Draft 2020-12)")

# --- cross-file invariants -------------------------------------------------
assert len(gates) == 6
assert [c["index"] for c in checkpoints] == list(range(6))
assert len({g["id"] for g in gates}) == 6
for g in gates:
    assert g["checkpoint"] < len(checkpoints)
    cp = checkpoints[g["checkpoint"]]
    assert cp["gate_id"] == g["id"]
    assert cp["transform"]["position"] == g["transform"]["position"]
print("cross-refs OK; total path length %.1f m" % sum(
    math.dist(centres[i], centres[(i + 1) % n]) for i in range(n)))
