"""Reference-vector generator for core_math / core_body (Agent 04).

Produces deterministic JSON fixtures consumed by CI on all four platforms
(win-x64, linux-x64, linux-arm64, wasm32).  All arithmetic below mirrors the
operation order fixed in det_math.md / physics_model.md; a mismatch between
this script and the C implementation means the C implementation is wrong.
"""
import json
import math
import os
import struct

import numpy as np
import _detmath as dm

F = np.float32
OUT = os.path.dirname(os.path.abspath(__file__))

MASK64 = (1 << 64) - 1
P1 = 11400714785074694791
P2 = 14029467366897019727
P3 = 1609587929392839161
P4 = 9650029242287828579
P5 = 2870177450012600261


def rotl(x, r):
    return ((x << r) | (x >> (64 - r))) & MASK64


def xxh64(data: bytes, seed: int = 0) -> int:
    n = len(data)
    i = 0

    def rnd(acc, lane):
        acc = (acc + lane * P2) & MASK64
        acc = rotl(acc, 31)
        return (acc * P1) & MASK64

    if n >= 32:
        v1 = (seed + P1 + P2) & MASK64
        v2 = (seed + P2) & MASK64
        v3 = seed & MASK64
        v4 = (seed - P1) & MASK64
        while i <= n - 32:
            v1 = rnd(v1, int.from_bytes(data[i:i + 8], "little")); i += 8
            v2 = rnd(v2, int.from_bytes(data[i:i + 8], "little")); i += 8
            v3 = rnd(v3, int.from_bytes(data[i:i + 8], "little")); i += 8
            v4 = rnd(v4, int.from_bytes(data[i:i + 8], "little")); i += 8
        h = (rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18)) & MASK64
        for v in (v1, v2, v3, v4):
            v = (v * P2) & MASK64
            v = rotl(v, 31)
            v = (v * P1) & MASK64
            h ^= v
            h = (h * P1 + P4) & MASK64
    else:
        h = (seed + P5) & MASK64
    h = (h + n) & MASK64
    while i <= n - 8:
        k = int.from_bytes(data[i:i + 8], "little")
        k = (k * P2) & MASK64
        k = rotl(k, 31)
        k = (k * P1) & MASK64
        h ^= k
        h = (rotl(h, 27) * P1 + P4) & MASK64
        i += 8
    if i <= n - 4:
        h ^= (int.from_bytes(data[i:i + 4], "little") * P1) & MASK64
        h = (rotl(h, 23) * P2 + P3) & MASK64
        i += 4
    while i < n:
        h ^= (data[i] * P5) & MASK64
        h = (rotl(h, 11) * P1) & MASK64
        i += 1
    h ^= h >> 33
    h = (h * P2) & MASK64
    h ^= h >> 29
    h = (h * P3) & MASK64
    h ^= h >> 32
    return h


def u32(x):
    return int(np.float32(x).view(np.uint32))


def le32(x):
    return struct.pack("<I", u32(x))


def pack_floats(vals):
    return b"".join(le32(v) for v in vals)


def hx(x):
    return "0x%08X" % u32(x)


def fnv1a(s: str) -> int:
    h = 0xCBF29CE484222325
    for ch in s.encode():
        h ^= ch
        h = (h * 0x100000001B3) & MASK64
    return h


# ------------------------------------------------------------------ grids
def grid_main():
    xs = []
    for i in range(2048):
        t = -math.pi + (i + 0.5) * (2 * math.pi / 2048)
        xs.append(F(t))
    for i in range(2048):
        mag = 10.0 ** (-38.0 + (i + 0.5) * 41.0 / 2048.0)
        xs.append(F(mag if (i & 1) == 0 else -mag))
    return xs


def grid_far():
    xs = []
    for i in range(512):
        t = -8192.0 + (i + 0.5) * (16384.0 / 512)
        xs.append(F(t))
    return xs


def grid_exp():
    xs = [F(-87.30 + (i + 0.5) * (176.0 / 4096)) for i in range(4096)]
    return xs


def grid_log():
    xs = [F(10.0 ** (-38.0 + (i + 0.5) * 76.0 / 4096)) for i in range(4096)]
    return xs


def grid_small():
    xs = []
    for i in range(4096):
        mag = 10.0 ** (-8.0 + (i + 0.5) * 16.0 / 4096)
        xs.append(F(mag if (i & 1) == 0 else -mag))
    return xs


EDGES = [
    0.0, -0.0, 1.401298464324817e-45, -1.401298464324817e-45,
    1.1754943508222875e-38, -1.1754943508222875e-38,
    1.1754942106924411e-38, 1e-38, -1e-38, 1e-30, 1e-20, 1e-10,
    0.5, -0.5, 1.0, -1.0, 1.5, 2.0, 3.1415927, 6.2831855,
    1e10, 1e20, 3.4028234663852886e38, -3.4028234663852886e38,
    float("inf"), float("-inf"), float("nan"), 8192.0, -8192.0, 8192.0009765625,
    88.72283935546875, 88.72284, -87.3365478515625, -87.33655,
]


def rows_unary(name, xs, fn, maxulp=None, note=None, domain=None):
    ys = []
    for x in xs:
        try:
            y = fn(F(x))
        except Exception:
            y = F(np.nan)
        ys.append(F(y))
    payload = b"".join(le32(x) + le32(y) for x, y in zip(xs, ys))
    return {
        "name": name,
        "domain": domain,
        "note": note,
        "count": len(xs),
        "hash_xxh64": "0x%016X" % xxh64(payload),
        "x_hex": [hx(x) for x in xs],
        "y_hex": [hx(y) for y in ys],
    }


def ulp_max(xs, ys):
    worst = 0.0
    for x, y in zip(xs, ys):
        xf = float(np.float32(x))
        yf = float(np.float32(y))
        if not math.isfinite(xf):
            continue
        try:
            ref = math.sin(xf) if FUNC_REF["sin"] else None
        except Exception:
            ref = None
    return worst


def build_math_vectors():
    main = grid_main()
    far = grid_main()[:0] + grid_far()
    small = grid_small()

    entries = []
    entries.append(rows_unary("mt_sin", main + far, dm.mt_sin,
                              note="grid=2048 uniform [-pi,pi] + 2048 log-magnitudes + 512 far [-8192,8192]; order preserved",
                              domain=[-8192.0, 8192.0]))
    entries.append(rows_unary("mt_cos", main + far, dm.mt_cos, domain=[-8192.0, 8192.0]))
    entries.append(rows_unary("mt_tan", main + far, dm.mt_tan, domain=[-8192.0, 8192.0]))
    entries.append(rows_unary("mt_exp", grid_exp(), dm.mt_exp, domain=[-87.33655, 88.72284]))
    entries.append(rows_unary("mt_log", grid_log(), dm.mt_log, domain=[1.1754944e-38, 3.4028235e38]))
    entries.append(rows_unary("mt_log2", grid_log(), dm.mt_log2, domain=[1.1754944e-38, 3.4028235e38]))
    entries.append(rows_unary("mt_rsqrt", grid_log(), dm.mt_rsqrt, domain=[1.0e-38, 3.4e38]))
    entries.append(rows_unary("mt_floorf", small + main, dm.mt_floorf))
    entries.append(rows_unary("mt_ceilf", small + main, dm.mt_ceilf))
    entries.append(rows_unary("mt_roundf", small + main, dm.mt_roundf))
    entries.append(rows_unary("mt_rintf", small + main, dm.mt_rintf))

    edges = {
        "name": "edges",
        "note": "edge cases: +-0, denormals, FLT_MIN, 1e-38, 3.4e38, NaN, +-Inf, domain bounds",
        "x_hex": [hx(F(e)) for e in EDGES],
        "sin": [hx(dm.mt_sin(F(e))) for e in EDGES],
        "cos": [hx(dm.mt_cos(F(e))) for e in EDGES],
        "tan": [hx(dm.mt_tan(F(e))) for e in EDGES],
        "exp": [hx(dm.mt_exp(F(e))) for e in EDGES],
        "log": [hx(dm.mt_log(F(e))) for e in EDGES],
        "rsqrt": [hx(dm.mt_rsqrt(F(e))) for e in EDGES],
        "floor": [hx(dm.mt_floorf(F(e))) for e in EDGES],
        "ceil": [hx(dm.mt_ceilf(F(e))) for e in EDGES],
        "round": [hx(dm.mt_roundf(F(e))) for e in EDGES],
        "rint": [hx(dm.mt_rintf(F(e))) for e in EDGES],
    }
    return {
        "$schema": "https://multitool.local/schemas/det_math_vectors.schema.json",
        "format_version": 1,
        "kind": "det_math_vectors",
        "status": "reference_for_implementation",
        "model": "binary32 IEEE-754, round-nearest-even, no FMA contraction",
        "generator": {
            "script": "test_vectors/gen_vectors.py",
            "float_model": "numpy %s, float32 scalars, explicit rounding per operation" % np.__version__,
            "source_hash_fnv1a64": "0x%016X" % fnv1a(open(os.path.join(OUT, "_detmath.py"), encoding="utf-8").read()),
        },
        "hash_rule": "xxHash64(seed=0) over the concatenation, in listed order, of u32_le(x_bits)||u32_le(y_bits) for every vector of the function",
        "functions": entries,
        "edges": edges,
    }


def build_atan2():
    ys, xs = [], []
    for i in range(4096):
        t = -math.pi + (i + 0.5) * (2 * math.pi / 4096)
        m = 10.0 ** (-2.0 + (i % 23) * 0.25)
        ys.append(F(math.sin(t) * m))
        xs.append(F(math.cos(t) * m))
    extra = [(0.0, 0.0), (-0.0, -0.0), (1.0, 0.0), (-1.0, 0.0), (0.0, 1.0), (0.0, -1.0),
             (1e-38, 1.0), (1.0, 1e-38), (-1e-38, -1.0), (3.4e38, 1.0), (1.0, 3.4e38),
             (float("inf"), 1.0), (1.0, float("inf")), (float("nan"), 1.0)]
    for a, b in extra:
        ys.append(F(a)); xs.append(F(b))
    zs = [F(dm.mt_atan2(y, x)) for y, x in zip(ys, xs)]
    payload = b"".join(le32(y) + le32(x) + le32(z) for y, x, z in zip(ys, xs, zs))
    return {
        "$schema": "https://multitool.local/schemas/det_math_vectors.schema.json",
        "format_version": 1,
        "kind": "det_math_atan2_vectors",
        "status": "reference_for_implementation",
        "note": "4096 points on a spiral (all quadrants, |x|,|y| in 1e-2..1e3.5) + axis/Inf/NaN cases",
        "count": len(ys),
        "hash_xxh64": "0x%016X" % xxh64(payload),
        "y_hex": [hx(v) for v in ys],
        "x_hex": [hx(v) for v in xs],
        "r_hex": [hx(v) for v in zs],
    }


def build_pow():
    us, vs = [], []
    for i in range(1024):
        b = 10.0 ** (-3.0 + (i + 0.5) * 6.0 / 1024)
        e = -3.0 + (i % 37) * 0.1666
        us.append(F(b))
        vs.append(F(e))
    extra = [(1.0, 0.0), (1.0, 5.0), (0.0, 0.0), (0.0, 2.0), (0.0, -2.0),
             (-2.0, 2.0), (-2.0, 3.0), (-2.0, 0.5), (2.0, 0.5), (2.0, 0.8),
             (1.225, 0.8), (2.0, 10.0), (2.0, -10.0), (1e-30, 3.0), (1e30, 3.0),
             (float("inf"), 2.0), (2.0, float("inf"))]
    for a, b in extra:
        us.append(F(a)); vs.append(F(b))
    ws = [F(dm.mt_pow(a, b)) for a, b in zip(us, vs)]
    payload = b"".join(le32(a) + le32(b) + le32(c) for a, b, c in zip(us, vs, ws))
    return {
        "$schema": "https://multitool.local/schemas/det_math_vectors.schema.json",
        "format_version": 1,
        "kind": "det_math_pow_vectors",
        "status": "reference_for_implementation",
        "note": "1024 base/exponent pairs (base 1e-3..1e3, exponent -3..3) + special cases",
        "count": len(us),
        "hash_xxh64": "0x%016X" % xxh64(payload),
        "x_hex": [hx(v) for v in us],
        "y_hex": [hx(v) for v in vs],
        "r_hex": [hx(v) for v in ws],
    }


# ------------------------------------------------------------------ physics
DT = F(1.0 / 8000.0)


def pose_record(pos, q, vel, w, tick):
    out = b""
    for t in (pos, q, vel, w):
        out += pack_floats(t)
    out += struct.pack("<Q", tick)
    return out


def quat_mul(a, b):
    aw, ax, ay, az = a
    bw, bx, by, bz = b
    return (
        F(F(F(aw * bw) - F(ax * bx)) - F(F(ay * by) + F(az * bz))),
        F(F(F(F(aw * bx) + F(ax * bw)) + F(ay * bz)) - F(az * by)),
        F(F(F(F(aw * by) - F(ax * bz)) + F(ay * bw)) + F(az * bx)),
        F(F(F(F(aw * bz) + F(ax * by)) - F(ay * bx)) + F(az * bw)),
    )


def quat_norm(q):
    s = F(F(F(q[0] * q[0]) + F(q[1] * q[1])) + F(F(q[2] * q[2]) + F(q[3] * q[3])))
    n = F(math.sqrt(float(s))) if s > 0 else F(0.0)
    inv = F(F(1.0) / n)
    return tuple(F(c * inv) for c in q)


def quat_exp(w, dt):
    wx, wy, wz = F(w[0] * dt), F(w[1] * dt), F(w[2] * dt)
    ang2 = F(F(F(wx * wx) + F(wy * wy)) + F(wz * wz))
    ang = F(math.sqrt(float(ang2)))
    thresh = F(1e-3)
    if ang < thresh:
        a2 = ang2
        c = F(F(1.0) - F(a2 * F(0.125)))
        s = F(F(0.5) - F(F(a2 * ang2) * F(0.020833334)))
    else:
        half = F(ang * F(0.5))
        c = F(dm.mt_cos(half))
        s = F(F(dm.mt_sin(half)) / ang)
    return (c, F(s * wx), F(s * wy), F(s * wz))


def traj_quat(rate, ticks=8000, step_hash=100):
    q = (F(1.0), F(0.0), F(0.0), F(0.0))
    pos = (F(0.0), F(0.0), F(0.0))
    vel = (F(0.0), F(0.0), F(0.0))
    w = tuple(F(v) for v in rate)
    rows = []
    hashes = []
    for t in range(1, ticks + 1):
        dq = quat_exp(w, DT)
        q = quat_mul(q, dq)
        if (t & 63) == 0:
            q = quat_norm(q)
        if t % step_hash == 0:
            rec = pose_record(pos, q, vel, w, t)
            hashes.append({"tick": t, "xxh64": "0x%016X" % xxh64(rec)})
            if t in (step_hash, 1000, 4000, 8000):
                rows.append({"tick": t, "q_hex": [hx(c) for c in q]})
    return {
        "rate_rad_s": [float(v) for v in rate],
        "dt_hex": hx(DT),
        "renorm_interval": 64,
        "q_initial_hex": [hx(F(1.0)), hx(F(0.0)), hx(F(0.0)), hx(F(0.0))],
        "samples": rows,
        "hashes": hashes[:20] + hashes[-3:],
        "hash_count": len(hashes),
        "final_hash": hashes[-1]["xxh64"],
    }


def traj_free_fall(dt, ticks=8000, step_hash=100):
    g_dt = F(F(-9.80665) * dt)
    pos = [F(0.0), F(0.0), F(0.0)]
    vel = [F(0.0), F(0.0), F(0.0)]
    q = (F(1.0), F(0.0), F(0.0), F(0.0))
    w = (F(0.0), F(0.0), F(0.0))
    hashes = []
    samples = {}
    for t in range(1, ticks + 1):
        vel[1] = F(vel[1] + g_dt)
        pos[0] = F(pos[0] + F(vel[0] * dt))
        pos[1] = F(pos[1] + F(vel[1] * dt))
        pos[2] = F(pos[2] + F(vel[2] * dt))
        if t % step_hash == 0:
            rec = pose_record(tuple(pos), q, tuple(vel), w, t)
            hashes.append({"tick": t, "xxh64": "0x%016X" % xxh64(rec)})
            if t in (1, 100, 1000, 8000):
                samples[str(t)] = {
                    "pos_hex": [hx(c) for c in pos],
                    "vel_hex": [hx(c) for c in vel],
                }
    return {
        "dt_hex": hx(dt),
        "gravity_m_s2_hex": hx(F(9.80665)),
        "g_dt_hex": hx(g_dt),
        "samples": samples,
        "hashes": hashes[:10] + hashes[-2:],
        "hash_count": len(hashes),
        "final_hash": hashes[-1]["xxh64"],
    }


def traj_vertical_drag(dt, ticks=8000, step_hash=100):
    rho = F(1.225)
    cda = F(0.0200)
    mass = F(0.600)
    inv_m = F(F(1.0) / mass)
    qd = F(F(0.5) * rho)
    g_down = F(9.80665)
    pos = [F(0.0), F(0.0), F(0.0)]
    vel = [F(0.0), F(0.0), F(0.0)]
    q = (F(1.0), F(0.0), F(0.0), F(0.0))
    w = (F(0.0), F(0.0), F(0.0))
    hashes = []
    samples = {}
    for t in range(1, ticks + 1):
        vz = vel[2]
        speed = F(abs(float(vz)))
        k = F(qd * speed)
        fd = F(-F(k * cda) * vz)
        a = F(F(fd * inv_m) + g_down)
        vel[2] = F(vz + F(a * dt))
        pos[2] = F(pos[2] + F(vel[2] * dt))
        if t % step_hash == 0:
            rec = pose_record(tuple(pos), q, tuple(vel), w, t)
            hashes.append({"tick": t, "xxh64": "0x%016X" % xxh64(rec)})
            if t in (1, 100, 1000, 4000, 8000):
                samples[str(t)] = {"pos_z_hex": hx(pos[2]), "vel_z_hex": hx(vel[2])}
    return {
        "params": {"rho_hex": hx(rho), "cda_z_hex": hx(cda), "mass_kg_hex": hx(mass)},
        "samples": samples,
        "hashes": hashes[:10] + hashes[-2:],
        "hash_count": len(hashes),
        "final_hash": hashes[-1]["xxh64"],
    }


def main():
    mv = build_math_vectors()
    with open(os.path.join(OUT, "det_math_vectors.json"), "w", encoding="utf-8") as fh:
        json.dump(mv, fh, ensure_ascii=False, separators=(",", ":"))
    at = build_atan2()
    with open(os.path.join(OUT, "det_math_atan2.json"), "w", encoding="utf-8") as fh:
        json.dump(at, fh, ensure_ascii=False, separators=(",", ":"))
    pw = build_pow()
    with open(os.path.join(OUT, "det_math_pow.json"), "w", encoding="utf-8") as fh:
        json.dump(pw, fh, ensure_ascii=False, separators=(",", ":"))

    traj = {
        "$schema": "https://multitool.local/schemas/trajectory_vectors.schema.json",
        "format_version": 1,
        "kind": "trajectory_vectors",
        "status": "reference_for_implementation",
        "hash_rule": ("xxHash64(seed=0) over the canonical 60-byte pose record: "
                      "pos.xyz, quat.wxyz, vel.xyz, omega.xyz as u32_le, then tick as u64_le"),
        "integrator": "semi-implicit Euler (v += a*dt; p += v*dt), exponential-map quaternion",
        "cases": {
            "free_fall_dt125us": traj_free_fall(F(1.0 / 8000.0)),
            "free_fall_dt250us": traj_free_fall(F(1.0 / 4000.0)),
            "vertical_drag_dt125us": traj_vertical_drag(F(1.0 / 8000.0)),
            "quat_spin_slow": traj_quat((F(1.0), F(-2.0), F(0.5))),
            "quat_spin_fast": traj_quat((F(30.0), F(-8.0), F(12.0))),
        },
    }
    with open(os.path.join(OUT, "trajectories.json"), "w", encoding="utf-8") as fh:
        json.dump(traj, fh, ensure_ascii=False, separators=(",", ":"))

    summary = {
        "format_version": 1,
        "kind": "hash_manifest",
        "status": "reference_for_implementation",
        "files": {
            "det_math_vectors.json": {
                fn["name"]: fn["hash_xxh64"] for fn in mv["functions"]
            },
            "det_math_atan2.json": {"mt_atan2": at["hash_xxh64"]},
            "det_math_pow.json": {"mt_pow": pw["hash_xxh64"]},
            "trajectories.json": {k: v["final_hash"] for k, v in traj["cases"].items()},
        },
    }
    with open(os.path.join(OUT, "hashes.json"), "w", encoding="utf-8") as fh:
        json.dump(summary, fh, ensure_ascii=False, indent=2)
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
