# SPDX-License-Identifier: MIT
"""Shared parameter helpers and geometry utilities for mtgen mesh generators."""
from __future__ import annotations

from .meshlib import (PI, TWO_PI, dcos, dsin, dsqrt, vadd, vdot, vlen, vmul,
                      vnorm, vsub)


def is_num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def getp(params, keys, default=None):
    if isinstance(keys, str):
        keys = (keys,)
    for k in keys:
        if k in params and params[k] is not None:
            return params[k]
    return default


def pnum(params, keys, default, lo=None, hi=None, name=None):
    v = getp(params, keys, default)
    if not is_num(v):
        raise ValueError("parameter %s must be a number" % (name or keys[0]))
    v = float(v)
    if v != v or v in (float("inf"), float("-inf")):
        raise ValueError("parameter %s must be finite" % (name or keys[0]))
    if lo is not None and v < lo:
        raise ValueError("parameter %s must be >= %s" % (name or keys[0], lo))
    if hi is not None and v > hi:
        raise ValueError("parameter %s must be <= %s" % (name or keys[0], hi))
    return v


def pint(params, keys, default, lo=None, hi=None, name=None):
    v = getp(params, keys, default)
    if isinstance(v, bool) or not isinstance(v, int):
        if is_num(v) and float(v).is_integer():
            v = int(v)
        else:
            raise ValueError("parameter %s must be an integer" % (name or keys[0]))
    if lo is not None and v < lo:
        raise ValueError("parameter %s must be >= %s" % (name or keys[0], lo))
    if hi is not None and v > hi:
        raise ValueError("parameter %s must be <= %s" % (name or keys[0], hi))
    return v


def pbool(params, keys, default):
    v = getp(params, keys, default)
    if not isinstance(v, bool):
        raise ValueError("parameter %s must be a boolean" % (keys[0] if not isinstance(keys, str) else keys))
    return v


def pstr(params, keys, default, allowed=None):
    v = getp(params, keys, default)
    if not isinstance(v, str):
        raise ValueError("parameter %s must be a string" % (keys[0] if not isinstance(keys, str) else keys))
    if allowed is not None and v not in allowed:
        raise ValueError("parameter %s must be one of %s"
                         % (keys[0] if not isinstance(keys, str) else keys,
                            "/".join(allowed)))
    return v


def pvec(params, keys, default, n, name=None, positive=False):
    v = getp(params, keys, None)
    if v is None:
        out = list(default)
    elif isinstance(v, (list, tuple)) and len(v) == n:
        out = []
        for x in v:
            if not is_num(x):
                raise ValueError("parameter %s must contain numbers" % (name or keys[0]))
            out.append(float(x))
    else:
        raise ValueError("parameter %s must be an array of %d numbers"
                         % (name or keys[0], n))
    for x in out:
        if x != x or abs(x) == float("inf"):
            raise ValueError("parameter %s must be finite" % (name or keys[0]))
        if positive and x <= 0.0:
            raise ValueError("parameter %s must be > 0" % (name or keys[0]))
    return out


def psub(params, key, default=None):
    v = params.get(key)
    if v is None:
        return {} if default is None else default
    if not isinstance(v, dict):
        raise ValueError("parameter %s must be an object" % key)
    return v


def unique_sorted(vals):
    out = []
    for v in sorted(vals):
        if not out or abs(v - out[-1]) > 1e-6:
            out.append(v)
    return out


# ------------------------------------------------------ gate contours

def gate_contour(shape, w, h, arc_segments=8, hoop_segments=12):
    if shape == "square":
        return [(-w / 2.0, -h / 2.0), (w / 2.0, -h / 2.0),
                (w / 2.0, h / 2.0), (-w / 2.0, h / 2.0)]
    if shape == "hex":
        return [(w / 2.0, -h / 4.0), (w / 2.0, h / 4.0), (0.0, h / 2.0),
                (-w / 2.0, h / 4.0), (-w / 2.0, -h / 4.0), (0.0, -h / 2.0)]
    if shape == "hoop":
        r = min(w, h) / 2.0
        pts = []
        for i in range(hoop_segments):
            ang = TWO_PI * i / hoop_segments
            pts.append((r * dcos(ang), r * dsin(ang)))
        return pts
    if shape == "arch":
        a = min(w / 2.0, 0.45 * h)
        y0 = h / 2.0 - a
        pts = [(-w / 2.0, -h / 2.0), (w / 2.0, -h / 2.0),
               (w / 2.0, y0)]
        for k in range(1, arc_segments):
            ang = PI * k / arc_segments
            pts.append((w / 2.0 * dcos(ang), y0 + a * dsin(ang)))
        pts.append((-w / 2.0, y0))
        return pts
    raise ValueError("unknown gate shape %r" % (shape,))


def polygon_inradius(poly, rays=32):
    minr = 1e30
    n = len(poly)
    for k in range(rays):
        ang = TWO_PI * k / rays
        dx = dcos(ang)
        dy = dsin(ang)
        best = 1e30
        for i in range(n):
            ax, ay = poly[i]
            bx, by = poly[(i + 1) % n]
            ex, ey = bx - ax, by - ay
            den = dx * ey - dy * ex
            if abs(den) < 1e-12:
                continue
            t = (ax * ey - ay * ex) / den
            u = (ax * dy - ay * dx) / den
            if t > 1e-9 and -1e-9 <= u <= 1.0 + 1e-9 and t < best:
                best = t
        if best < minr:
            minr = best
    return minr


# --------------------------------------------------- value noise (mesh)

def _hash_unit(seed, ix, iz):
    from .texcore import cell_hash
    h = cell_hash(seed & 0xFFFFFFFF, 0x51, ix, iz)
    return ((h >> 24) & 0xFFFFFF) / 16777216.0


def _fadef(t):
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def value_noise2(x, z, seed):
    ix = int(x // 1) if x >= 0 else int(x // 1)
    if x < 0 and x != int(x):
        ix = int(x) - 1
    iz = int(z // 1)
    if z < 0 and z != int(z):
        iz = int(z) - 1
    fx = x - ix
    fz = z - iz
    v00 = _hash_unit(seed, ix, iz)
    v10 = _hash_unit(seed, ix + 1, iz)
    v01 = _hash_unit(seed, ix, iz + 1)
    v11 = _hash_unit(seed, ix + 1, iz + 1)
    u = _fadef(fx)
    v = _fadef(fz)
    a = v00 + (v10 - v00) * u
    b = v01 + (v11 - v01) * u
    return a + (b - a) * v


def fbm2(x, z, seed, octaves=5, gain=0.5):
    acc = 0.0
    amp = 1.0
    tot = 0.0
    fx = x
    fz = z
    for o in range(max(1, octaves)):
        acc += amp * value_noise2(fx, fz, (seed + o * 1013) & 0xFFFFFFFF)
        tot += amp
        amp *= gain
        fx *= 2.0
        fz *= 2.0
    return acc / tot if tot > 0 else 0.0


def smoothstep01(t):
    if t < 0.0:
        t = 0.0
    elif t > 1.0:
        t = 1.0
    return t * t * (3.0 - 2.0 * t)
