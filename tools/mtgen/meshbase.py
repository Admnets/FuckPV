# SPDX-License-Identifier: MIT
"""Base procedural mesh generators (quad/box/pole/terrain/gate/...)"""
from __future__ import annotations

from .meshlib import (PI, TWO_PI, MeshBuilder, dcos, dsin, dsqrt, vadd,
                      vmul, vnorm, vsub)
from .meshcommon import (fbm2, gate_contour, getp, is_num, pbool, pint,
                         pnum, polygon_inradius, pstr, psub, pvec,
                         smoothstep01, unique_sorted)
from .texcore import parse_color


def _vertex_params(params, default_tile=1.0):
    tile_m = pnum(params, ("tile_m",), default_tile, lo=1e-4,
                  name="tile_m")
    return tile_m


def gen_quad(params, b: MeshBuilder):
    size = getp(params, ("size_m", "size"), None)
    if size is not None:
        if not isinstance(size, (list, tuple)) or len(size) == 1:
            raise ValueError("quad size_m must be [w, h] or [w, h] number")
        w = float(size[0])
        h = float(size[1]) if len(size) > 1 else float(size[0])
    else:
        w = pnum(params, ("width_m", "width", "w"), 1.0, lo=1e-5, name="width_m")
        h = pnum(params, ("height_m", "height", "h"), 1.0, lo=1e-5, name="height_m")
    axis = pstr(params, ("axis", "plane", "orientation"), "xy",
                allowed=("xy", "xz", "yz"))
    two_sided = pbool(params, ("two_sided",), False)
    hw, hh = w * 0.5, h * 0.5
    if axis == "xy":
        pts = [(-hw, -hh, 0.0), (hw, -hh, 0.0), (hw, hh, 0.0), (-hw, hh, 0.0)]
        nrm = (0.0, 0.0, 1.0)
    elif axis == "xz":
        pts = [(-hw, 0.0, hh), (hw, 0.0, hh), (hw, 0.0, -hh), (-hw, 0.0, -hh)]
        nrm = (0.0, 1.0, 0.0)
    else:
        pts = [(0.0, -hh, hw), (0.0, -hh, -hw), (0.0, hh, -hw), (0.0, hh, hw)]
        nrm = (1.0, 0.0, 0.0)
    # T-095 / HR-002-2f: label textures are authored top-down (row 0 = top =
    # texture v=0); vertical quads must put v=0 on the top edge so BANDO/RING
    # text is not mirrored vertically.
    if axis == "xz":
        uvs = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
    else:
        uvs = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
    uv1 = list(uvs)
    b.add_quad(pts[0], pts[1], pts[2], pts[3], normal=nrm, uvs=uvs,
               uv1s=uv1)
    if two_sided:
        b.add_quad(pts[0], pts[3], pts[2], pts[1], normal=vmul(nrm, -1.0),
                   uvs=[uvs[0], uvs[3], uvs[2], uvs[1]],
                   uv1s=[uv1[0], uv1[3], uv1[2], uv1[1]])


def gen_box(params, b: MeshBuilder):
    size = pvec(params, ("size_m", "size"), [1.0, 1.0, 1.0], 3,
                name="size_m", positive=True)
    if getp(params, ("size_m", "size"), None) is None and (
            "width_m" in params or "height_m" in params or "depth_m" in params):
        size = [pnum(params, ("width_m", "width"), 1.0, lo=1e-4),
                pnum(params, ("height_m", "height"), 1.0, lo=1e-4),
                pnum(params, ("depth_m", "depth"), 1.0, lo=1e-4)]
    anchor = pstr(params, ("anchor",), "center", allowed=("center", "bottom"))
    cy = 0.0 if anchor == "center" else size[1] * 0.5
    tile_m = pnum(params, ("tile_m",), b.tile_m, lo=1e-4)
    b.add_box((0.0, cy, 0.0), size, tile_m=tile_m)


def gen_pole(params, b: MeshBuilder):
    r = pnum(params, ("radius_m", "radius"), 0.05, lo=0.005, hi=1.0,
             name="radius_m")
    h = pnum(params, ("height_m", "height", "length_m"), 2.0, lo=0.05,
             hi=30.0, name="height_m")
    sides = pint(params, ("sides",), 6, lo=3, hi=16, name="sides")
    cap = pbool(params, ("cap",), True)
    b.add_cylinder_between((0.0, 0.0, 0.0), (0.0, h, 0.0), r, sides=sides,
                           cap_start=cap, cap_end=cap,
                           tile_m=pnum(params, ("tile_m",), b.tile_m, lo=1e-4))


def _terrain_height_func(params, seed):
    x0, z0 = pvec(params, ("origin_m", "origin"), [-50.0, -50.0], 2)
    sx, sz = pvec(params, ("size_m", "size"), [100.0, 100.0], 2,
                  positive=True)
    base_y = pnum(params, ("base_y_m", "base_y"), 0.0)
    amp = pnum(params, ("amp_m", "amp"), 0.0)
    feature = pnum(params, ("feature_m", "feature"), 120.0, lo=1.0)
    freq = pnum(params, ("freq", "frequency"), 4.0, lo=0.1)
    octaves = pint(params, ("octaves",), 4, lo=1, hi=8)
    gain = pnum(params, ("gain",), 0.5, lo=0.05, hi=0.95)
    ridged_mix = pnum(params, ("ridged_mix",), 0.35, lo=0.0, hi=1.0)
    flatten_raw = getp(params, ("flatten", "flatten_zones"), [])
    if flatten_raw is None:
        flatten_raw = []
    if not isinstance(flatten_raw, list):
        raise ValueError("flatten must be an array")
    flats = []
    for f in flatten_raw:
        if not isinstance(f, dict):
            raise ValueError("flatten entries must be objects")
        flats.append((
            pnum(f, ("cx_m", "cx"), 0.0),
            pnum(f, ("cz_m", "cz"), 0.0),
            pnum(f, ("radius_m", "radius"), 1.0, lo=0.0),
            pnum(f, ("blend_m", "blend"), 1.0, lo=1e-4),
            pnum(f, ("target_y_m", "target_y"), 0.0),
        ))

    def height(x, z):
        u = x / feature
        v = z / feature
        n1 = fbm2(u * freq + 13.7, v * freq - 7.3, seed, octaves, gain)
        n2raw = fbm2(u * freq * 0.5 + 17.3, v * freq * 0.5 - 9.1,
                     (seed ^ 0x9E37) & 0xFFFFFFFF, max(1, octaves - 1), gain)
        n2 = 1.0 - abs(2.0 * n2raw - 1.0)
        h = base_y + amp * ((1.0 - ridged_mix) * n1 + ridged_mix * n2 * n1)
        for (cx, cz, rad, blend, ty) in flats:
            dx, dz = x - cx, z - cz
            d = dsqrt(dx * dx + dz * dz)
            w = smoothstep01((d - rad) / blend)
            h = (1.0 - w) * ty + w * h
        return h

    return (x0, z0, sx, sz, height)


def gen_terrain(params, b: MeshBuilder, lod_count=3):
    seed = getp(params, ("seed",), b._seed if hasattr(b, "_seed") else 0)
    x0, z0, sx, sz, height = _terrain_height_func(params, int(seed) & 0xFFFFFFFF)
    cells = getp(params, ("cells", "resolution"), [32, 32])
    if isinstance(cells, (int, float)) and not isinstance(cells, bool):
        nx = nz = int(cells)
    elif isinstance(cells, (list, tuple)) and len(cells) == 2:
        nx, nz = int(cells[0]), int(cells[1])
    else:
        raise ValueError("terrain cells must be [nx, nz] or an integer")
    if nx < 1 or nz < 1 or nx > 128 or nz > 128:
        raise ValueError("terrain cells must be 1..128 per axis")
    tile_m = pnum(params, ("tile_m",), 6.0, lo=1e-4)
    dx, dz = sx / nx, sz / nz
    grid = [[0] * (nx + 1) for _ in range(nz + 1)]
    for j in range(nz + 1):
        z = z0 + j * dz
        for i in range(nx + 1):
            x = x0 + i * dx
            y = height(x, z)
            c = max(1e-4, min(dx, dz) * 0.5)
            hx = (height(x - c, z) - height(x + c, z)) / (2.0 * c)
            hz = (height(x, z - c) - height(x, z + c)) / (2.0 * c)
            nrm = vnorm((hx, 1.0, hz))
            slope = 1.0 - nrm[1]
            if slope < 0.06:
                tint = 0 if (fbm2(x * 0.05, z * 0.05, seed ^ 0x55, 2, 0.5) < 0.5) else 1
            elif slope < 0.18:
                tint = 2
            else:
                tint = 3
            ca = (15 << 4) | (tint & 0x0F)
            uv0 = (x / tile_m, z / tile_m)
            uv1 = ((x - x0) / sx, (z - z0) / sz)
            idx = b.add_vertex((x, y, z), nrm, uv0, uv1, ca=ca)
            grid[j][i] = idx

    def build_indices(step):
        out = []
        for j in range(0, nz, step):
            for i in range(0, nx, step):
                if i + step > nx or j + step > nz:
                    continue
                a = grid[j][i]
                b0 = grid[j + step][i]
                c = grid[j + step][i + step]
                d = grid[j][i + step]
                out.extend((a, b0, c, a, c, d))
        return out

    lod0 = build_indices(1)
    for k in range(0, len(lod0), 3):
        b.add_tri_idx(lod0[k], lod0[k + 1], lod0[k + 2])
    if lod_count >= 2:
        lods = [lod0]
        l1 = build_indices(2) if (nx % 2 == 0 and nz % 2 == 0) else None
        l2 = build_indices(4) if (nx % 4 == 0 and nz % 4 == 0) else None
        lods.append(l1)
        if lod_count >= 3:
            lods.append(l2)
        b.custom_lods = lods


def _feature(params, keys, default=False):
    val = getp(params, keys, None)
    if val is None:
        return default, {}
    if isinstance(val, bool):
        return val, {}
    if isinstance(val, dict):
        return pbool(val, ("enabled",), True), val
    raise ValueError("parameter %s must be a boolean or object" % keys[0])


def gen_gate(params, b: MeshBuilder):
    shape = pstr(params, ("shape",), "square",
                 allowed=("square", "hex", "hoop", "arch"))
    inner = params.get("inner_size")
    if isinstance(inner, (list, tuple)) and len(inner) == 2:
        inner = {"width_m": inner[0], "height_m": inner[1]}
    elif inner is not None and not isinstance(inner, dict):
        raise ValueError("inner_size must be an object or [w, h]")
    inner = inner or {}
    w = pnum(inner if inner else params,
             ("width_m", "width"), 2.0, lo=0.6, hi=8.0, name="inner width_m")
    h = pnum(inner if inner else params,
             ("height_m", "height"), 2.0, lo=0.6, hi=8.0, name="inner height_m")
    frame = params.get("frame")
    if isinstance(frame, (list, tuple)) and len(frame) == 2:
        frame = {"thickness_m": frame[0], "depth_m": frame[1]}
    elif frame is not None and not isinstance(frame, dict):
        raise ValueError("frame must be an object or [thickness, depth]")
    frame = frame or {}
    t = pnum(frame if frame else params,
             ("thickness_m", "thickness"), 0.09, lo=0.02, hi=0.60,
             name="frame thickness_m")
    d = pnum(frame if frame else params,
             ("depth_m", "depth"), 0.12, lo=0.02, hi=0.60,
             name="frame depth_m")
    arc_segments = pint(params, ("arc_segments",), 8, lo=3, hi=16)
    hoop_segments = pint(params, ("hoop_segments", "segments"), 12, lo=6, hi=32)
    contour = gate_contour(shape, w, h, arc_segments=arc_segments,
                           hoop_segments=hoop_segments)
    r_in = polygon_inradius(contour, 32)
    if r_in < 0.26 - 1e-9:
        raise ValueError("gate clearance %.4f < 0.10 m (inscribed radius %.4f, envelope 0.16)"
                         % (r_in - 0.16, r_in))
    if shape == "hoop":
        r0 = min(w, h) / 2.0
        sx = sy = (r0 + t) / r0
    else:
        sx = (w / 2.0 + t) / (w / 2.0)
        sy = (h / 2.0 + t) / (h / 2.0)
    outer = [(px * sx, py * sy) for (px, py) in contour]
    zf, zb = -d / 2.0, d / 2.0
    n = len(contour)
    for i in range(n):
        pi = contour[i]
        pn = contour[(i + 1) % n]
        qi = outer[i]
        qn = outer[(i + 1) % n]
        # outer wall
        mid_o = ((qi[0] + qn[0]) * 0.5, (qi[1] + qn[1]) * 0.5)
        b.add_quad((qi[0], qi[1], zf), (qn[0], qn[1], zf),
                   (qn[0], qn[1], zb), (qi[0], qi[1], zb),
                   normal=(mid_o[0], mid_o[1], 0.0))
        # inner wall
        mid_i = ((pi[0] + pn[0]) * 0.5, (pi[1] + pn[1]) * 0.5)
        b.add_quad((pi[0], pi[1], zf), (pn[0], pn[1], zf),
                   (pn[0], pn[1], zb), (pi[0], pi[1], zb),
                   normal=(-mid_i[0], -mid_i[1], 0.0))
        # front (+Z) and back (-Z) annulus quads
        b.add_quad((pi[0], pi[1], zb), (pn[0], pn[1], zb),
                   (qn[0], qn[1], zb), (qi[0], qi[1], zb),
                   normal=(0.0, 0.0, 1.0))
        b.add_quad((pi[0], pi[1], zf), (pn[0], pn[1], zf),
                   (qn[0], qn[1], zf), (qi[0], qi[1], zf),
                   normal=(0.0, 0.0, -1.0))
    # feet
    feet = pstr(params, ("feet",), "poles", allowed=("none", "poles", "hanging"))
    pole = psub(params, "pole")
    pr = pnum(pole if pole else params, ("radius_m", "radius"), 0.04,
              lo=0.02, hi=0.15)
    psides = pint(pole if pole else params, ("sides",), 6, lo=4, hi=8)
    plen = pnum(pole if pole else params, ("length_m", "length"), 1.5,
                lo=0.2, hi=12.0)
    if feet == "poles":
        px_off = w / 2.0 + t + pr
        y_top = -(h / 2.0 + t)
        y_bot = y_top - plen
        for sgn in (-1.0, 1.0):
            b.add_cylinder_between((sgn * px_off, y_bot, 0.0),
                                   (sgn * px_off, y_top, 0.0), pr,
                                   sides=psides, cap_start=True, cap_end=True)
    # banner
    banner_on, banner = _feature(params, ("banner",), False)
    if banner_on:
        wr = pnum(banner, ("width_ratio",), 0.9, lo=0.3, hi=1.0)
        bh = pnum(banner, ("height_m",), 0.35, lo=0.15, hi=0.8)
        bw = w * wr
        y0 = h / 2.0 + t
        y1 = y0 + bh
        b.add_quad((-bw / 2, y0, zb + 0.01), (bw / 2, y0, zb + 0.01),
                   (bw / 2, y1, zb + 0.01), (-bw / 2, y1, zb + 0.01),
                   normal=(0, 0, 1), uvs=[(0, 1), (1, 1), (1, 0), (0, 0)])
    # number plate
    plate_on, plate = _feature(params, ("number_plate", "number", "plate"), False)
    if plate_on:
        pw = pnum(plate, ("width_m",), 0.45, lo=0.15, hi=1.0)
        ph = pnum(plate, ("height_m",), 0.30, lo=0.15, hi=0.5)
        cy = h / 2.0 + t * 0.5
        z = zb + 0.012
        b.add_quad((-pw / 2, cy - ph / 2, z), (pw / 2, cy - ph / 2, z),
                   (pw / 2, cy + ph / 2, z), (-pw / 2, cy + ph / 2, z),
                   normal=(0, 0, 1), uvs=[(0, 1), (1, 1), (1, 0), (0, 0)])
    # arrow
    arrow_on, arrow = _feature(params, ("arrow",), True)
    if arrow_on:
        sz = pnum(arrow, ("size_m", "size"), 0.30, lo=0.1, hi=0.8)
        placement = pstr(arrow, ("placement",), "top",
                         allowed=("center", "top"))
        if placement == "top":
            cy = h / 2.0 + t + 0.01 + sz / 2.0
        else:
            cy = 0.0
        z = zb + 0.014
        b.add_quad((-sz / 2, cy - sz / 2, z), (sz / 2, cy - sz / 2, z),
                   (sz / 2, cy + sz / 2, z), (-sz / 2, cy + sz / 2, z),
                   normal=(0, 0, 1), uvs=[(0, 1), (1, 1), (1, 0), (0, 0)])
    # lights
    lights_on, lights = _feature(params, ("lights",), True)
    if lights_on:
        sw = pnum(lights, ("strip_width_m", "width_m"), 0.04, lo=0.02,
                  hi=0.08)
        z = zb + 0.016
        hw, hh = w / 2.0, h / 2.0
        strips = [
            ((-hw, hh - sw, z), (hw, hh - sw, z), (hw, hh, z), (-hw, hh, z)),
            ((-hw, -hh, z), (hw, -hh, z), (hw, -hh + sw, z), (-hw, -hh + sw, z)),
            ((-hw, -hh, z), (-hw + sw, -hh, z), (-hw + sw, hh, z), (-hw, hh, z)),
            ((hw - sw, -hh, z), (hw, -hh, z), (hw, hh, z), (hw - sw, hh, z)),
        ]
        for q in strips:
            b.add_quad(q[0], q[1], q[2], q[3], normal=(0, 0, 1),
                       uvs=[(0, 0), (1, 0), (1, 1), (0, 1)])


def gen_container(params, b: MeshBuilder):
    size = getp(params, ("size_m", "size"), None)
    if size is not None:
        l, h, w = pvec(params, ("size_m", "size"), [6.06, 2.59, 2.44], 3,
                       name="size_m", positive=True)
    else:
        l = pnum(params, ("length_m", "length"), 6.06, lo=0.5)
        h = pnum(params, ("height_m", "height"), 2.59, lo=0.5)
        w = pnum(params, ("width_m", "width"), 2.44, lo=0.5)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    b.add_box((0.0, 0.0, 0.0), (l, h, w), tile_m=tile_m)
    # simple door panel details on -X end
    z = w / 2.0 - 0.12
    x = -l / 2.0 - 0.002
    if pbool(params, ("doors",), True):
        for sgn in (-1.0, 1.0):
            b.add_quad((x, -h / 2 + 0.08, 0.02 * sgn),
                       (x, -h / 2 + 0.08, z * sgn),
                       (x, h / 2 - 0.08, z * sgn),
                       (x, h / 2 - 0.08, 0.02 * sgn),
                       normal=(-1, 0, 0))
    # shallow corrugation ribs on the two long sides
    panels = max(2, pint(params, ("panels",), 5, lo=2, hi=12))
    depth = pnum(params, ("corrugation_depth_m",), 0.03, lo=0.0, hi=0.08)
    if depth > 0.0:
        for sgn in (-1.0, 1.0):
            zf = sgn * (w / 2.0 + depth)
            for k in range(panels + 1):
                xr = -l / 2.0 + 0.12 + k * (l - 0.24) / max(1, panels)
                b.add_quad((xr - 0.03, -h / 2 + 0.11, zf),
                           (xr + 0.03, -h / 2 + 0.11, zf),
                           (xr + 0.03, h / 2 - 0.11, zf),
                           (xr - 0.03, h / 2 - 0.11, zf),
                           normal=(0.0, 0.0, sgn))


def gen_ramp(params, b: MeshBuilder):
    w = pnum(params, ("width_m", "width"), 2.0, lo=0.2, hi=12.0)
    l = pnum(params, ("length_m", "length"), 4.0, lo=0.5, hi=20.0)
    h = pnum(params, ("height_m", "height"), 1.0, lo=0.1, hi=8.0)
    if l <= 0.0 or h / l > 0.7002076:
        raise ValueError("ramp slope exceeds 35 degrees")
    if h / l > 0.5773503:
        b.warnings.append("MESH-W-RAMP-SLOPE: slope > 30 degrees")
    tile_m = pnum(params, ("tile_m",), 1.0, lo=1e-4)
    hw = w / 2.0
    # wedge: low edge z=-l/2 at y=0, high edge z=+l/2 at y=h
    p_lo_l = (-hw, 0.0, -l / 2)
    p_lo_r = (hw, 0.0, -l / 2)
    p_hi_l = (-hw, h, l / 2)
    p_hi_r = (hw, h, l / 2)
    # top slope (normal upward/back)
    b.add_quad(p_lo_l, p_lo_r, p_hi_r, p_hi_l,
               normal=(0.0, l, -h), tile_m=tile_m)
    # bottom
    b.add_quad(p_lo_l, p_hi_l, p_hi_r, p_lo_r,
               normal=(0.0, -1.0, 0.0), tile_m=tile_m)
    # back vertical face
    b.add_quad(p_hi_l, p_hi_r, (hw, 0.0, l / 2), (-hw, 0.0, l / 2),
               normal=(0.0, 0.0, 1.0), tile_m=tile_m)
    # side faces (triangles)
    b.add_tri(p_lo_l, p_hi_l, (-hw, 0.0, l / 2), normal=(-1, 0, 0),
              tile_m=tile_m)
    b.add_tri(p_lo_r, (hw, 0.0, l / 2), p_hi_r, normal=(1, 0, 0),
              tile_m=tile_m)
    # rails
    if pbool(params, ("rails",), True):
        r = 0.03
        for sgn in (-1.0, 1.0):
            x = sgn * (hw - 0.04)
            b.add_cylinder_between((x, 0.03, -l / 2), (x, h + 0.03, l / 2),
                                   r, sides=4, cap_start=False, cap_end=False)


def gen_flag(params, b: MeshBuilder):
    w = pnum(params, ("width_m", "width"), 1.2, lo=0.1, hi=10.0)
    h = pnum(params, ("height_m", "height"), 0.8, lo=0.1, hi=10.0)
    cols = pint(params, ("cols",), 6, lo=1, hi=32)
    rows = pint(params, ("rows",), 4, lo=1, hi=32)
    top_c = parse_color(getp(params, ("top_color",), None), (240, 238, 228))
    bot_c = parse_color(getp(params, ("bottom_color",), None), (170, 160, 140))
    z = 0.0
    grid = [[None] * (cols + 1) for _ in range(rows + 1)]
    for j in range(rows + 1):
        v = j / rows
        y = v * h
        c = (int(top_c[0] + (bot_c[0] - top_c[0]) * v + 0.5),
             int(top_c[1] + (bot_c[1] - top_c[1]) * v + 0.5),
             int(top_c[2] + (bot_c[2] - top_c[2]) * v + 0.5))
        for i in range(cols + 1):
            u = i / cols
            x = u * w
            swing = int(255.0 * (u ** 1.5) + 0.5)
            grid[j][i] = (x, y, z, (u, 1.0 - v), (c[0], c[1], c[2], min(255, swing)))
    # add quads per cell with per-vertex colours (prop format)
    for j in range(rows):
        for i in range(cols):
            a = grid[j][i]
            b0 = grid[j][i + 1]
            c = grid[j + 1][i + 1]
            d = grid[j + 1][i]
            idx = []
            for p in (a, b0, c, d):
                idx.append(b.add_vertex((p[0], p[1], p[2]), (0.0, 0.0, 1.0),
                                        p[3], (0.0, 0.0), rgba=p[4]))
            b.add_tri_idx(idx[0], idx[1], idx[2])
            b.add_tri_idx(idx[0], idx[2], idx[3])


def gen_banner(params, b: MeshBuilder):
    w = pnum(params, ("width_m", "width"), 2.0, lo=0.1, hi=20.0)
    h = pnum(params, ("height_m", "height"), 0.5, lo=0.1, hi=10.0)
    rods = pbool(params, ("rods",), True)
    hw, hh = w / 2.0, h / 2.0
    # T-095 / HR-002-2f: top edge carries v=0 (texture row 0) so banner text
    # (BANDO) is upright.
    b.add_quad((-hw, -hh, 0.0), (hw, -hh, 0.0), (hw, hh, 0.0),
               (-hw, hh, 0.0), normal=(0, 0, 1),
               uvs=[(0, 1), (1, 1), (1, 0), (0, 0)])
    if rods:
        r = 0.025
        for y in (-hh, hh):
            b.add_cylinder_between((-hw - 0.05, y, 0.0),
                                   (hw + 0.05, y, 0.0), r, sides=4,
                                   cap_start=False, cap_end=False)


def gen_tree(params, b: MeshBuilder):
    tr = pnum(params, ("trunk_radius_m", "trunk_radius"), 0.18, lo=0.03,
             hi=0.6)
    th = pnum(params, ("trunk_height_m", "trunk_height"), 3.0, lo=0.5,
             hi=12.0)
    cr = pnum(params, ("canopy_radius_m", "canopy_radius"), 1.6, lo=0.2,
             hi=6.0)
    blobs = pint(params, ("blobs",), 3, lo=1, hi=6)
    sides = pint(params, ("sides",), 6, lo=4, hi=10)
    b.add_cylinder_between((0, 0, 0), (0, th, 0), tr, sides=sides,
                           cap_start=True, cap_end=False)
    seed = int(getp(params, ("seed",), 0)) & 0xFFFFFFFF
    for k in range(blobs):
        ang = TWO_PI * k / max(1, blobs)
        off = cr * 0.35 if blobs > 1 else 0.0
        cx = dcos(ang) * off
        cz = dsin(ang) * off
        cy = th + cr * 0.35 + (0.2 * cr if k % 2 else 0.0)
        rad = cr * (0.55 + 0.1 * ((seed + k) % 3))
        b.add_octahedron((cx, cy, cz), rad, scale=(1.0, 0.85, 1.0))


def gen_bush(params, b: MeshBuilder):
    r = pnum(params, ("radius_m", "radius"), 0.6, lo=0.1, hi=3.0)
    blobs = pint(params, ("blobs",), 3, lo=1, hi=6)
    for k in range(blobs):
        ang = TWO_PI * k / max(1, blobs)
        off = r * 0.3 if blobs > 1 else 0.0
        cx = dcos(ang) * off
        cz = dsin(ang) * off
        cy = r * (0.55 + 0.15 * (k % 2))
        b.add_octahedron((cx, cy, cz), r * 0.55, scale=(1.0, 0.75, 1.0))
