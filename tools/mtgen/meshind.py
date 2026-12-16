# SPDX-License-Identifier: MIT
"""Industrial mesh generators: buildings/hangars, frame, scaffold, silo, pipes."""
from __future__ import annotations

from .meshlib import (PI, TWO_PI, MeshBuilder, dcos, dsin, dsqrt, vadd,
                      vmul, vnorm, vsub)
from .meshcommon import (getp, is_num, pbool, pint, pnum, pstr, psub,
                         pvec, unique_sorted)


def _wall_map(side, u, v, off, W, D):
    if side == "n":
        return (u, v, D / 2.0 - off)
    if side == "s":
        return (u, v, -D / 2.0 + off)
    if side == "e":
        return (W / 2.0 - off, v, u)
    return (-W / 2.0 + off, v, u)


def _wall_normal(side):
    return {"n": (0.0, 0.0, 1.0), "s": (0.0, 0.0, -1.0),
            "e": (1.0, 0.0, 0.0), "w": (-1.0, 0.0, 0.0)}[side]


def _wall_tangent(side):
    return {"n": (1.0, 0.0, 0.0), "s": (1.0, 0.0, 0.0),
            "e": (0.0, 0.0, 1.0), "w": (0.0, 0.0, 1.0)}[side]


def _world_to_wall(side, W, D, H, point, eps=1e-4):
    """Map a world point on the outer wall plane to local (u, v) or None."""
    x, y, z = point
    if side == "n" and abs(z - D / 2.0) <= eps * 10:
        return (x, y)
    if side == "s" and abs(z + D / 2.0) <= eps * 10:
        return (x, y)
    if side == "e" and abs(x - W / 2.0) <= eps * 10:
        return (z, y)
    if side == "w" and abs(x + W / 2.0) <= eps * 10:
        return (z, y)
    return None


def _parse_openings(params, W, D, H, default_openings):
    raw = params.get("openings")
    if raw is None:
        raw = default_openings
    if raw is None:
        raw = []
    if not isinstance(raw, list):
        raise ValueError("openings must be an array")
    out = []
    for i, o in enumerate(raw):
        if not isinstance(o, dict):
            raise ValueError("openings[%d] must be an object" % i)
        side = pstr(o, ("side",), "s", allowed=("n", "s", "e", "w", "roof"))
        kind = pstr(o, ("kind",), "door",
                    allowed=("door", "window", "garage", "hatch", "opening"))
        if side == "roof":
            width = pnum(o, ("width_m", "width", "size_m"), 2.0, lo=0.05)
            if isinstance(o.get("size_m"), list):
                raise ValueError("roof opening size_m must be a number")
            depth = pnum(o, ("depth_m", "depth"), width, lo=0.05)
            x = pnum(o, ("x_m", "x", "offset_x_m"), 0.0)
            z = pnum(o, ("z_m", "z", "offset_z_m"), 0.0)
            if x - width / 2 < -W / 2 - 1e-6 or x + width / 2 > W / 2 + 1e-6:
                raise ValueError("roof opening x exceeds building bounds")
            if z - depth / 2 < -D / 2 - 1e-6 or z + depth / 2 > D / 2 + 1e-6:
                raise ValueError("roof opening z exceeds building bounds")
            out.append({"side": "roof", "kind": kind, "x": x, "z": z,
                        "w": width, "d": depth})
            continue
        L = W if side in ("n", "s") else D
        width = pnum(o, ("width_m", "width"), 1.5, lo=0.05)
        height = pnum(o, ("height_m", "height"), 2.0, lo=0.05)
        off = pnum(o, ("offset_m", "offset"), 0.0)
        if "sill_m" in o or "bottom_m" in o:
            sill = pnum(o, ("sill_m", "bottom_m"), 0.0)
        elif kind in ("door", "garage", "opening"):
            sill = 0.0
        else:
            sill = min(1.0, max(0.0, H - height))
        u0 = off - width / 2.0
        u1 = off + width / 2.0
        v0 = sill
        v1 = sill + height
        if u0 < -L / 2.0 - 1e-6 or u1 > L / 2.0 + 1e-6:
            raise ValueError("opening %d exceeds wall %s bounds" % (i, side))
        if v0 < -1e-6 or v1 > H + 1e-6:
            raise ValueError("opening %d exceeds building height" % i)
        out.append({"side": side, "kind": kind, "u0": max(-L / 2.0, u0),
                    "u1": min(L / 2.0, u1), "v0": max(0.0, v0),
                    "v1": min(H, v1)})
    return out


def _wall_breaks(length, start, module, extra):
    n = max(1, int(round(length / module)))
    vals = [start + length * k / n for k in range(n + 1)]
    for e in extra:
        if start - 1e-9 <= e <= start + length + 1e-9:
            vals.append(e)
    return unique_sorted(vals)


def _build_wall(builder, side, W, D, H, thickness, module, openings,
                interior, tile_m):
    L = W if side in ("n", "s") else D
    us = _wall_breaks(L, -L / 2.0, module,
                      [x for o in openings for x in (o["u0"], o["u1"])])
    vs = _wall_breaks(H, 0.0, module,
                      [x for o in openings for x in (o["v0"], o["v1"])])
    nrm = _wall_normal(side)
    tan = _wall_tangent(side)
    for iu in range(len(us) - 1):
        u0, u1 = us[iu], us[iu + 1]
        um = (u0 + u1) * 0.5
        for iv in range(len(vs) - 1):
            v0, v1 = vs[iv], vs[iv + 1]
            vm = (v0 + v1) * 0.5
            if any(o["u0"] < um < o["u1"] and o["v0"] < vm < o["v1"]
                   for o in openings):
                continue
            pts = [_wall_map(side, u0, v0, 0.0, W, D),
                   _wall_map(side, u1, v0, 0.0, W, D),
                   _wall_map(side, u1, v1, 0.0, W, D),
                   _wall_map(side, u0, v1, 0.0, W, D)]
            uvs = [(u0 / tile_m, v0 / tile_m), (u1 / tile_m, v0 / tile_m),
                   (u1 / tile_m, v1 / tile_m), (u0 / tile_m, v1 / tile_m)]
            uv1s = [((u0 + L / 2) / L, v0 / H), ((u1 + L / 2) / L, v0 / H),
                    ((u1 + L / 2) / L, v1 / H), ((u0 + L / 2) / L, v1 / H)]
            builder.add_quad(pts[0], pts[1], pts[2], pts[3], normal=nrm,
                             uvs=uvs, uv1s=uv1s)
            if interior:
                pts_i = [_wall_map(side, u0, v0, thickness, W, D),
                         _wall_map(side, u1, v0, thickness, W, D),
                         _wall_map(side, u1, v1, thickness, W, D),
                         _wall_map(side, u0, v1, thickness, W, D)]
                builder.add_quad(pts_i[0], pts_i[1], pts_i[2], pts_i[3],
                                 normal=vmul(nrm, -1.0), uvs=uvs, uv1s=uv1s)
    for o in openings:
        u0, u1, v0, v1 = o["u0"], o["u1"], o["v0"], o["v1"]
        # left jamb (+tan), right jamb (-tan), bottom (+Y), top (-Y)
        jamb_specs = [
            (u0, u0, tan, [(u0, v0, 0.0), (u0, v1, 0.0), (u0, v1, thickness),
                           (u0, v0, thickness)]),
            (u1, u1, vmul(tan, -1.0), [(u1, v0, 0.0), (u1, v1, 0.0),
                                       (u1, v1, thickness), (u1, v0, thickness)]),
        ]
        for (_ua, _ub, jn, coords) in jamb_specs:
            pp = [_wall_map(side, c[0], c[1], c[2], W, D) for c in coords]
            builder.add_quad(pp[0], pp[1], pp[2], pp[3], normal=jn)
        if v0 > 1e-6:
            pp = [_wall_map(side, u0, v0, 0.0, W, D),
                  _wall_map(side, u1, v0, 0.0, W, D),
                  _wall_map(side, u1, v0, thickness, W, D),
                  _wall_map(side, u0, v0, thickness, W, D)]
            builder.add_quad(pp[0], pp[1], pp[2], pp[3], normal=(0, 1, 0))
        pp = [_wall_map(side, u0, v1, 0.0, W, D),
              _wall_map(side, u1, v1, 0.0, W, D),
              _wall_map(side, u1, v1, thickness, W, D),
              _wall_map(side, u0, v1, thickness, W, D)]
        builder.add_quad(pp[0], pp[1], pp[2], pp[3], normal=(0, -1, 0))


def _parse_building_dims(params, default_W, default_D, default_H):
    fp = params.get("footprint_m")
    sm = params.get("size_m", params.get("size"))
    if fp is not None:
        W, D = pvec(params, ("footprint_m",), [default_W, default_D], 2,
                    positive=True)
        H = pnum(params, ("height_m", "height"),
                 sm[2] if isinstance(sm, (list, tuple)) and len(sm) == 3
                 else default_H, lo=0.5)
    elif sm is not None:
        W, D, H = pvec(params, ("size_m", "size"),
                       [default_W, default_D, default_H],
                       3, name="size_m", positive=True)
        if "height_m" in params:
            H = pnum(params, ("height_m",), H, lo=0.5)
    else:
        W = pnum(params, ("width_m", "length_m", "width"), default_W, lo=0.5)
        D = pnum(params, ("depth_m", "length_m_z", "depth"), default_D, lo=0.5)
        H = pnum(params, ("height_m", "height"), default_H, lo=0.5)
    if W > 500 or D > 500 or H > 200:
        raise ValueError("building dimensions too large")
    return W, D, H


def _default_door(width_max, height_max):
    return [{"side": "s", "kind": "door", "offset_m": 0.0,
             "width_m": width_max, "height_m": height_max}]


def gen_building(params, b: MeshBuilder, default_W=12.0, default_D=8.0,
                 default_H=6.0, default_openings=None):
    W, D, H = _parse_building_dims(params, default_W, default_D, default_H)
    module = pnum(params, ("module_m", "module"), 2.0, lo=0.25, hi=10.0)
    thickness = pnum(params, ("wall_thickness_m", "wall_thickness"), 0.3,
                     lo=0.05, hi=2.0)
    if thickness > min(W, D) * 0.45:
        raise ValueError("wall_thickness_m too large for footprint")
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    interior = pbool(params, ("interior",), True)
    door = pbool(params, ("door",), True)
    if default_openings is None:
        if door:
            w_door = min(3.0, W * 0.4)
            h_door = min(2.5, H * 0.6)
            default_openings = _default_door(w_door, h_door)
        else:
            default_openings = []
    openings = _parse_openings(params, W, D, H, default_openings)
    wall_ops = {}
    roof_ops = []
    for o in openings:
        if o["side"] == "roof":
            roof_ops.append(o)
        else:
            wall_ops.setdefault(o["side"], []).append(o)
    for side in ("n", "s", "e", "w"):
        _build_wall(b, side, W, D, H, thickness, module,
                    wall_ops.get(side, []), interior, tile_m)
    # ---- roof ----
    roof_kind = pstr(params, ("roof", "roof_kind"), "flat",
                     allowed=("flat", "gable"))
    roof_t = pnum(params, ("roof_thickness_m",), max(0.15, thickness),
                  lo=0.05, hi=2.0)
    if roof_kind == "flat":
        xs = _wall_breaks(W, -W / 2.0, module,
                          [x for o in roof_ops for x in
                           (o["x"] - o["w"] / 2, o["x"] + o["w"] / 2)])
        zs = _wall_breaks(D, -D / 2.0, module,
                          [z for o in roof_ops for z in
                           (o["z"] - o["d"] / 2, o["z"] + o["d"] / 2)])
        for ix in range(len(xs) - 1):
            x0, x1 = xs[ix], xs[ix + 1]
            xm = (x0 + x1) * 0.5
            for iz in range(len(zs) - 1):
                z0, z1 = zs[iz], zs[iz + 1]
                zm = (z0 + z1) * 0.5
                if any(abs(xm - o["x"]) < o["w"] / 2 and
                       abs(zm - o["z"]) < o["d"] / 2 for o in roof_ops):
                    continue
                uvs = [(x0 / tile_m, z0 / tile_m), (x1 / tile_m, z0 / tile_m),
                       (x1 / tile_m, z1 / tile_m), (x0 / tile_m, z1 / tile_m)]
                uv1s = [((x0 + W / 2) / W, (z0 + D / 2) / D),
                        ((x1 + W / 2) / W, (z0 + D / 2) / D),
                        ((x1 + W / 2) / W, (z1 + D / 2) / D),
                        ((x0 + W / 2) / W, (z1 + D / 2) / D)]
                b.add_quad((x0, H, z1), (x1, H, z1), (x1, H, z0),
                           (x0, H, z0), normal=(0, 1, 0), uvs=uvs,
                           uv1s=uv1s)
                if interior:
                    b.add_quad((x0, H - roof_t, z1), (x1, H - roof_t, z1),
                               (x1, H - roof_t, z0), (x0, H - roof_t, z0),
                               normal=(0, -1, 0), uvs=uvs, uv1s=uv1s)
        # roof opening reveals
        for o in roof_ops:
            x0, x1 = o["x"] - o["w"] / 2, o["x"] + o["w"] / 2
            z0, z1 = o["z"] - o["d"] / 2, o["z"] + o["d"] / 2
            y0, y1 = H - roof_t, H
            b.add_quad((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0),
                       normal=(1, 0, 0))
            b.add_quad((x1, y0, z0), (x1, y0, z1), (x1, y1, z1), (x1, y1, z0),
                       normal=(-1, 0, 0))
            b.add_quad((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                       normal=(0, 0, 1))
            b.add_quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1),
                       normal=(0, 0, -1))
    else:
        rise = pnum(params, ("roof_rise_m",), D * 0.25, lo=0.1, hi=10.0)
        xs = _wall_breaks(W, -W / 2.0, module, [])
        for ix in range(len(xs) - 1):
            x0, x1 = xs[ix], xs[ix + 1]
            # -Z slope
            b.add_quad((x0, H, -D / 2), (x1, H, -D / 2),
                       (x1, H + rise, 0.0), (x0, H + rise, 0.0),
                       normal=(0.0, D / 2.0, -rise))
            # +Z slope
            b.add_quad((x0, H, D / 2), (x1, H, D / 2),
                       (x1, H + rise, 0.0), (x0, H + rise, 0.0),
                       normal=(0.0, D / 2.0, rise))
        for sgn in (-1.0, 1.0):
            x = sgn * W / 2.0
            b.add_tri((x, H, -D / 2), (x, H, D / 2), (x, H + rise, 0.0),
                      normal=(sgn, 0, 0))
    # ---- floor ----
    if pbool(params, ("floor",), True):
        ft = pnum(params, ("floor_thickness_m",), 0.15, lo=0.01, hi=1.0)
        xs = _wall_breaks(W, -W / 2.0, module, [])
        zs = _wall_breaks(D, -D / 2.0, module, [])
        for ix in range(len(xs) - 1):
            x0, x1 = xs[ix], xs[ix + 1]
            for iz in range(len(zs) - 1):
                z0, z1 = zs[iz], zs[iz + 1]
                uvs = [(x0 / tile_m, z0 / tile_m),
                       (x1 / tile_m, z0 / tile_m),
                       (x1 / tile_m, z1 / tile_m),
                       (x0 / tile_m, z1 / tile_m)]
                b.add_quad((x0, ft, z1), (x1, ft, z1), (x1, ft, z0),
                           (x0, ft, z0), normal=(0, 1, 0), uvs=uvs)
                b.add_quad((x0, 0.0, z1), (x1, 0.0, z1), (x1, 0.0, z0),
                           (x0, 0.0, z0), normal=(0, -1, 0), uvs=uvs)
    # ---- extra floors ----
    floors = pint(params, ("floors",), 1, lo=1, hi=3)
    if floors > 1:
        for k in range(1, floors):
            y = H * k / floors
            xs = _wall_breaks(W, -W / 2.0, module, [])
            zs = _wall_breaks(D, -D / 2.0, module, [])
            for ix in range(len(xs) - 1):
                x0, x1 = xs[ix], xs[ix + 1]
                for iz in range(len(zs) - 1):
                    z0, z1 = zs[iz], zs[iz + 1]
                    b.add_quad((x0, y, z1), (x1, y, z1), (x1, y, z0),
                               (x0, y, z0), normal=(0, 1, 0))
                    b.add_quad((x0, y - 0.2, z1), (x1, y - 0.2, z1),
                               (x1, y - 0.2, z0), (x0, y - 0.2, z0),
                               normal=(0, -1, 0))
    if pbool(params, ("trim",), False):
        for sgn in (-1.0, 1.0):
            b.add_box((0.0, H + 0.25, sgn * (D / 2.0 + 0.1)),
                      (W + 0.4, 0.5, 0.2), tile_m=tile_m)
            b.add_box((sgn * (W / 2.0 + 0.1), H + 0.25, 0.0),
                      (0.2, 0.5, D + 0.4), tile_m=tile_m)
    if pbool(params, ("stairs",), False) and floors > 1:
        steps = 6
        step_h = (H / floors) / steps
        for s in range(steps):
            y = (s + 0.5) * step_h
            b.add_box((-W / 2.0 + 0.8, y, -D / 2.0 + 0.8 + s * 0.3),
                      (1.2, step_h, 0.3), tile_m=tile_m)


def gen_hangar(params, b: MeshBuilder):
    W_def, D_def, H_def = 36.0, 22.0, 10.0
    W, D, H = _parse_building_dims(params, W_def, D_def, H_def)
    default_openings = None
    if params.get("openings") is None:
        w_door = min(8.0, W * 0.35)
        h_door = min(6.0, H * 0.6)
        default_openings = [{"side": "s", "kind": "garage", "offset_m": 0.0,
                             "width_m": w_door, "height_m": h_door}]
    gen_building(params, b, W_def, D_def, H_def,
                 default_openings=default_openings)


def gen_frame(params, b: MeshBuilder):
    W, D, H = _parse_building_dims(params, 18.0, 14.0, 14.0)
    floors = pint(params, ("floors",), 4, lo=1, hi=8)
    cols = params.get("columns")
    if isinstance(cols, (list, tuple)) and len(cols) == 2:
        cols_x, cols_z = int(cols[0]), int(cols[1])
    elif cols is not None:
        raise ValueError("columns must be [cols_x, cols_z]")
    else:
        cols_x = pint(params, ("columns_x",), 5, lo=2, hi=12)
        cols_z = pint(params, ("columns_z",), 4, lo=2, hi=12)
    cast = pnum(params, ("column_size_m", "column_thickness_m"), 0.4,
                lo=0.1, hi=1.5)
    slab_t = pnum(params, ("slab_thickness_m",), 0.2, lo=0.05, hi=0.8)
    hole_default = 2.0
    if "openings" in params and "slab_opening_m" not in params and "opening_m" not in params:
        ops = params["openings"]
        if isinstance(ops, list) and ops and isinstance(ops[0], dict):
            vals = []
            for key in ("width_m", "height_m", "width", "height"):
                if key in ops[0]:
                    vals.append(ops[0][key])
            if vals and all(is_num(x) for x in vals):
                hole_default = float(max(vals))
            elif vals:
                raise ValueError("openings widths/heights must be numbers")
    hole = pnum(params, ("slab_opening_m", "opening_m"), hole_default, lo=0.5,
                hi=min(W, D) * 0.5)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    # columns
    xs = [-W / 2.0 + W * i / (cols_x - 1) for i in range(cols_x)]
    zs = [-D / 2.0 + D * j / (cols_z - 1) for j in range(cols_z)]
    for x in xs:
        for z in zs:
            b.add_box((x, H / 2.0, z), (cast, H, cast), tile_m=tile_m)
    # slabs with central 2x2 opening
    for k in range(1, floors + 1):
        y = H * k / floors
        hw, hd = W / 2.0, D / 2.0
        hh = hole / 2.0
        # four bands around hole (top and bottom faces), plus edge thickness
        bands = [
            (-hw, hw, -hd, -hh), (-hw, hw, hh, hd),
            (-hw, -hh, -hh, hh), (hh, hw, -hh, hh),
        ]
        for (x0, x1, z0, z1) in bands:
            if x1 - x0 < 1e-6 or z1 - z0 < 1e-6:
                continue
            b.add_quad((x0, y, z1), (x1, y, z1), (x1, y, z0), (x0, y, z0),
                       normal=(0, 1, 0), tile_m=tile_m)
            b.add_quad((x0, y - slab_t, z1), (x1, y - slab_t, z1),
                       (x1, y - slab_t, z0), (x0, y - slab_t, z0),
                       normal=(0, -1, 0), tile_m=tile_m)
        # beams along slab grid lines
        if pbool(params, ("beams",), True):
            bh = 0.35
            for x in xs:
                b.add_box((x, y - slab_t - bh / 2.0, 0.0),
                          (0.25, bh, D), tile_m=tile_m)
            for z in zs:
                b.add_box((0.0, y - slab_t - bh / 2.0, z),
                          (W, bh, 0.25), tile_m=tile_m)


def gen_scaffold(params, b: MeshBuilder):
    W = pnum(params, ("width_m", "width"), 2.5, lo=0.4, hi=10.0)
    L = pnum(params, ("length_m", "length"), 6.0, lo=0.5, hi=30.0)
    H = pnum(params, ("height_m", "height"), 14.0, lo=0.5, hi=50.0)
    bay = pnum(params, ("bay_m",), 2.0, lo=0.5, hi=6.0)
    sides = pint(params, ("sides",), 6, lo=3, hi=10)
    pr = pnum(params, ("pole_radius_m",), 0.045, lo=0.01, hi=0.15)
    decks_raw = getp(params, ("decks", "deck_levels", "levels", "levels_m"), None)
    if decks_raw is None:
        decks = [H * k / 4.0 for k in range(1, 5)]
    elif isinstance(decks_raw, list):
        if not decks_raw or not all(is_num(x) for x in decks_raw):
            raise ValueError("decks must be a non-empty number array")
        decks = [float(x) for x in decks_raw]
        if any(x <= 0 or x > H + 1e-6 for x in decks):
            raise ValueError("deck heights must be in (0, height_m]")
    else:
        raise ValueError("decks must be an array")
    n_bays = max(1, int(round(L / bay)))
    # vertical poles (two rows along z=+-W/2)
    for i in range(n_bays + 1):
        x = -L / 2.0 + L * i / n_bays
        for z in (-W / 2.0, W / 2.0):
            b.add_cylinder_between((x, 0.0, z), (x, H, z), pr, sides=sides,
                                   cap_start=False, cap_end=False)
    # horizontal ledgers at each deck
    for y in decks:
        for z in (-W / 2.0, W / 2.0):
            b.add_cylinder_between((-L / 2.0, y, z), (L / 2.0, y, z), pr,
                                   sides=4, cap_start=False, cap_end=False)
        # cross beams along width at each bay line
        for i in range(n_bays + 1):
            x = -L / 2.0 + L * i / n_bays
            b.add_cylinder_between((x, y, -W / 2.0), (x, y, W / 2.0), pr,
                                   sides=4, cap_start=False, cap_end=False)
        # deck planks
        b.add_box((0.0, y + 0.03, 0.0), (L - 0.2, 0.06, W - 0.15),
                  tile_m=1.5)
    # diagonal braces on the sides
    for i in range(n_bays):
        x0 = -L / 2.0 + L * i / n_bays
        x1 = -L / 2.0 + L * (i + 1) / n_bays
        y0 = 0.2
        y1 = decks[0] if decks else H
        for z in (-W / 2.0, W / 2.0):
            b.add_cylinder_between((x0, y0, z), (x1, y1, z), pr * 0.7,
                                   sides=4, cap_start=False, cap_end=False)
            b.add_cylinder_between((x1, y0, z), (x0, y1, z), pr * 0.7,
                                   sides=4, cap_start=False, cap_end=False)


def gen_silo(params, b: MeshBuilder):
    R = pnum(params, ("radius_m", "radius"), 4.0, lo=0.5, hi=20.0)
    H = pnum(params, ("height_m", "height"), 24.0, lo=1.0, hi=60.0)
    sides = pint(params, ("sides",), 8, lo=6, hi=24)
    py = pnum(params, ("platform_y_m",), 16.0, lo=0.5, hi=H)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    # main shell (cylinder with bottom cap, top open for cone)
    b.add_cylinder_between((0, 0, 0), (0, H, 0), R, sides=sides,
                           cap_start=True, cap_end=False, tile_m=tile_m)
    # conical roof
    b.add_cone_between((0, H, 0), (0, H + R * 0.35, 0), R, 0.0,
                       sides=sides, cap_start=False, cap_end=False,
                       tile_m=tile_m)
    # ring platform at platform_y
    r_out = R + 1.2
    for i in range(sides):
        a0 = TWO_PI * i / sides
        a1 = TWO_PI * (i + 1) / sides
        p0 = (R * dcos(a0), py, R * dsin(a0))
        p1 = (R * dcos(a1), py, R * dsin(a1))
        q0 = (r_out * dcos(a0), py, r_out * dsin(a0))
        q1 = (r_out * dcos(a1), py, r_out * dsin(a1))
        b.add_quad(p0, p1, q1, q0, normal=(0, 1, 0), tile_m=tile_m)
        b.add_quad((p0[0], py - 0.15, p0[2]), (p1[0], py - 0.15, p1[2]),
                   (q1[0], py - 0.15, q1[2]), (q0[0], py - 0.15, q0[2]),
                   normal=(0, -1, 0), tile_m=tile_m)
        # simple railing post at outer edge
        b.add_cylinder_between(q0, (q0[0], py + 1.0, q0[2]), 0.04, sides=4,
                               cap_start=False, cap_end=False)
    # ladder on +X side
    if pbool(params, ("ladder",), True):
        lx = R + 0.15
        for z in (-0.25, 0.25):
            b.add_cylinder_between((lx, 0.2, z), (lx, H + 0.2, z), 0.035,
                                   sides=4, cap_start=False, cap_end=False)
        nr = max(2, int(H / 0.5))
        for k in range(nr):
            y = 0.4 + k * (H - 0.4) / max(1, nr - 1)
            b.add_cylinder_between((lx, y, -0.25), (lx, y, 0.25), 0.025,
                                   sides=4, cap_start=False, cap_end=False)


def gen_pipe(params, b: MeshBuilder):
    r = pnum(params, ("radius_m", "radius"), 0.5, lo=0.02, hi=5.0)
    l = pnum(params, ("length_m", "length"), 4.0, lo=0.1, hi=200.0)
    sides = pint(params, ("sides",), 8, lo=4, hi=16)
    axis = pstr(params, ("axis",), "x", allowed=("x", "y", "z"))
    cap = pbool(params, ("cap", "caps"), True)
    if axis == "x":
        p0, p1 = (-l / 2, 0, 0), (l / 2, 0, 0)
    elif axis == "y":
        p0, p1 = (0, -l / 2, 0), (0, l / 2, 0)
    else:
        p0, p1 = (0, 0, -l / 2), (0, 0, l / 2)
    b.add_cylinder_between(p0, p1, r, sides=sides, cap_start=cap,
                           cap_end=cap,
                           tile_m=pnum(params, ("tile_m",), 1.0, lo=1e-4))


def gen_pipe_rack(params, b: MeshBuilder):
    L = pnum(params, ("length_m", "length"), 42.0, lo=1.0, hi=200.0)
    if "pipe_radius_m" in params or "radius_m" in params:
        r = pnum(params, ("pipe_radius_m", "radius_m"), 0.7, lo=0.05, hi=4.0)
    elif "pipe_diameter_m" in params:
        r = pnum(params, ("pipe_diameter_m",), 1.4, lo=0.1, hi=8.0) * 0.5
    else:
        r = 0.7
    y = pnum(params, ("pipe_y_m", "height_m"), 6.5, lo=0.5, hi=50.0)
    count = pint(params, ("pipe_count", "pipes"), 2, lo=1, hi=8)
    spacing = pnum(params, ("pipe_spacing_m",), 1.8, lo=0.2, hi=10.0)
    sp = pnum(params, ("support_spacing_m",), 6.0, lo=1.0, hi=30.0)
    sides = pint(params, ("sides",), 8, lo=4, hi=16)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    zs = [(k - (count - 1) / 2.0) * spacing for k in range(count)]
    for z in zs:
        b.add_cylinder_between((-L / 2, y, z), (L / 2, y, z), r,
                               sides=sides, cap_start=True, cap_end=True,
                               tile_m=tile_m)
    nsup = max(1, int(round(L / sp)))
    beam_y = max(r + 0.35, y - r - 0.25)
    for k in range(nsup + 1):
        x = -L / 2 + L * k / nsup
        half_z = (abs(zs[0]) if zs else 0.0) + r + 0.25
        # legs
        for sgn in (-1.0, 1.0):
            b.add_box((x, beam_y / 2, sgn * half_z),
                      (0.35, beam_y, 0.35), tile_m=tile_m)
        # cross beam under pipes
        b.add_box((x, beam_y, 0.0), (0.35, 0.35, half_z * 2 + 0.35),
                  tile_m=tile_m)
