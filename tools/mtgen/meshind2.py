# SPDX-License-Identifier: MIT
"""More industrial/content mesh generators: crane, arch, fence, slab, props."""
from __future__ import annotations

from .meshlib import TWO_PI, MeshBuilder, dcos, dsin, vadd, vmul
from .meshcommon import getp, is_num, pbool, pint, pnum, pstr, pvec


def gen_tower_crane(params, b: MeshBuilder):
    mast = pnum(params, ("mast_size_m",), 2.0, lo=0.5, hi=8.0)
    H = pnum(params, ("mast_height_m", "mast_height", "height_m"), 34.0,
             lo=2.0, hi=120.0)
    jib = pnum(params, ("jib_length_m", "jib_length"), 20.0, lo=2.0, hi=100.0)
    cjib = pnum(params, ("counter_jib_m", "counter_jib"), 6.0, lo=1.0, hi=40.0)
    jy = pnum(params, ("jib_y_m",), H - 1.5, lo=1.0, hi=H + 5.0)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    hs = mast / 2.0
    # four mast corner posts
    for sx in (-1.0, 1.0):
        for sz in (-1.0, 1.0):
            b.add_box((sx * hs, H / 2.0, sz * hs), (0.22, H, 0.22),
                      tile_m=tile_m)
    # horizontal and diagonal mast braces every ~4 m
    levels = max(1, int(H / 4.0))
    for k in range(1, levels + 1):
        y = H * k / levels
        for sz in (-1.0, 1.0):
            b.add_beam((-hs, y, sz * hs), (hs, y, sz * hs), 0.12)
        for sx in (-1.0, 1.0):
            b.add_beam((sx * hs, y, -hs), (sx * hs, y, hs), 0.12)
        if k < levels:
            yn = H * (k + 1) / levels
            for sz in (-1.0, 1.0):
                if k % 2:
                    b.add_beam((-hs, y, sz * hs), (hs, yn, sz * hs), 0.10)
                else:
                    b.add_beam((hs, y, sz * hs), (-hs, yn, sz * hs), 0.10)
    # cab
    cab_x = hs + 0.8
    b.add_box((cab_x, H - 1.4, 0.0), (1.4, 1.6, 1.6), tile_m=tile_m)
    # slewing platform
    b.add_box((0.0, jy - 0.2, 0.0), (mast + 1.0, 0.35, mast + 1.0),
              tile_m=tile_m)
    # jib truss: top/bottom chords + cross members
    zoff = 0.45
    for zo in (-zoff, zoff):
        b.add_box((jib / 2.0, jy + 0.15, zo), (jib, 0.16, 0.16),
                  tile_m=tile_m)
        b.add_box((jib / 2.0, jy + 1.25, zo), (jib, 0.14, 0.14),
                  tile_m=tile_m)
    nseg = max(2, int(jib / 2.0))
    for k in range(nseg + 1):
        x = jib * k / nseg
        for zo in (-zoff, zoff):
            b.add_beam((x, jy + 0.15, zo), (x, jy + 1.25, zo), 0.10)
            if k < nseg:
                xn = jib * (k + 1) / nseg
                if k % 2:
                    b.add_beam((x, jy + 0.15, zo), (xn, jy + 1.25, zo), 0.08)
                else:
                    b.add_beam((x, jy + 1.25, zo), (xn, jy + 0.15, zo), 0.08)
    # counter-jib and counterweight
    b.add_box((-cjib / 2.0, jy + 0.25, 0.0), (cjib, 0.35, 1.1),
              tile_m=tile_m)
    b.add_box((-cjib + 0.5, jy + 0.75, 0.0), (1.4, 1.4, 1.3),
              tile_m=tile_m)
    # tower head (A-frame) and tie bars
    head_y = jy + 3.5
    for sz in (-zoff, zoff):
        b.add_beam((0.0, jy + 1.25, sz), (0.0, head_y, 0.0), 0.14)
        b.add_beam((0.0, head_y, 0.0), (jib * 0.65, jy + 1.25, sz), 0.07)
        b.add_beam((0.0, head_y, 0.0), (-cjib * 0.7, jy + 0.35, sz), 0.07)
    # hoist cable + hook block
    hook_x = jib * 0.7
    b.add_cylinder_between((hook_x, jy + 0.15, 0.0), (hook_x, jy - 5.0, 0.0),
                           0.03, sides=4, cap_start=False, cap_end=False)
    b.add_box((hook_x, jy - 5.25, 0.0), (0.45, 0.55, 0.35), tile_m=tile_m)


def gen_arch_portal(params, b: MeshBuilder):
    if getp(params, ("size_m",), None) is not None:
        W, H, D = pvec(params, ("size_m",), [12.0, 10.0, 5.5], 3,
                       name="size_m", positive=True)
    else:
        W = pnum(params, ("width_m", "width"), 12.0, lo=1.0)
        H = pnum(params, ("height_m", "height"), 10.0, lo=1.0)
        D = pnum(params, ("depth_m", "depth"), 5.5, lo=0.2)
    opening = params.get("opening")
    if opening is not None and not isinstance(opening, dict):
        raise ValueError("opening must be an object")
    if opening:
        ow = pnum(opening, ("width_m", "width", "opening_width_m",
                            "opening_width"), 5.0, lo=0.6)
        oh = pnum(opening, ("height_m", "height", "opening_height_m",
                            "opening_height"), 4.5, lo=0.6)
    else:
        ow = pnum(params, ("opening_width_m", "opening_width"), 5.0, lo=0.6)
        oh = pnum(params, ("opening_height_m", "opening_height"), 4.5, lo=0.6)
    if ow >= W - 0.4 or oh >= H - 0.4:
        raise ValueError("arch_portal opening must be smaller than overall size")
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    pier_w = (W - ow) / 2.0
    # piers from ground to full height
    b.add_box((-(ow / 2.0 + pier_w / 2.0), H / 2.0, 0.0),
              (pier_w, H, D), tile_m=tile_m)
    b.add_box(((ow / 2.0 + pier_w / 2.0), H / 2.0, 0.0),
              (pier_w, H, D), tile_m=tile_m)
    # lintel above opening
    lintel_h = H - oh
    b.add_box((0.0, oh + lintel_h / 2.0, 0.0), (ow, lintel_h, D),
              tile_m=tile_m)
    # coping / parapet
    trim = pnum(params, ("trim_height_m",), 0.4, lo=0.0, hi=2.0)
    if trim > 0.0:
        b.add_box((0.0, H + trim / 2.0, 0.0), (W + 0.3, trim, D + 0.3),
                  tile_m=tile_m)
    # buttresses / brick accents at outer sides
    bw = pnum(params, ("buttress_m",), 0.6, lo=0.0, hi=2.0)
    if bw > 0.0:
        for sgn in (-1.0, 1.0):
            b.add_box((sgn * (W / 2.0 + bw / 2.0), H * 0.35, 0.0),
                      (bw, H * 0.7, D * 0.6), tile_m=tile_m)
    # side wall bands on the inner faces of the opening (decorative)
    for sgn in (-1.0, 1.0):
        b.add_box((sgn * ow / 2.0, oh / 2.0, 0.0),
                  (0.12, oh, D * 0.95), tile_m=tile_m)


def _add_fence_run(b, p0, p1, height, section, post_size, tile_m):
    dx, dz = p1[0] - p0[0], p1[2] - p0[2]
    length = (dx * dx + dz * dz) ** 0.5
    if length < 1e-6:
        return
    n = max(1, int(round(length / section)))
    ux, uz = dx / length, dz / length
    for k in range(n):
        t0 = k / n
        t1 = (k + 1) / n
        x0, z0 = p0[0] + dx * t0, p0[2] + dz * t0
        x1, z1 = p0[0] + dx * t1, p0[2] + dz * t1
        # post at start of each section (and one at the end of the run)
        b.add_box((x0, height / 2.0, z0),
                  (post_size, height, post_size), tile_m=tile_m)
        if k == n - 1:
            b.add_box((x1, height / 2.0, z1),
                      (post_size, height, post_size), tile_m=tile_m)
        # double-sided panel
        y0, y1 = 0.12, height - 0.12
        # normal = perpendicular in XZ
        nx, nz = -uz, ux
        b.add_quad((x0, y0, z0), (x1, y0, z1), (x1, y1, z1), (x0, y1, z0),
                   normal=(nx, 0.0, nz), tile_m=tile_m)
        b.add_quad((x0, y0, z0), (x1, y0, z1), (x1, y1, z1), (x0, y1, z0),
                   normal=(-nx, 0.0, -nz), tile_m=tile_m)


def gen_fence(params, b: MeshBuilder):
    H = pnum(params, ("height_m", "height"), 4.0, lo=0.5, hi=20.0)
    section = pnum(params, ("section_m",), 4.0, lo=0.5, hi=20.0)
    post = pnum(params, ("post_size_m", "post_radius_m"), 0.14, lo=0.03,
                hi=0.6)
    tile_m = pnum(params, ("tile_m",), 2.0, lo=1e-4)
    rect = (getp(params, ("width_m", "depth_m", "size_m"), None) is not None
            or pbool(params, ("perimeter", "closed"), False))
    if rect:
        if getp(params, ("size_m",), None) is not None:
            W, D = pvec(params, ("size_m",), [20.0, 20.0], 2,
                        name="size_m", positive=True)
        else:
            W = pnum(params, ("width_m", "width"), 20.0, lo=1.0)
            D = pnum(params, ("depth_m", "depth"), 20.0, lo=1.0)
        b.warnings.append("MESH-W-FENCE-RECT: rectangular perimeter mode")
        corners = [(-W / 2, 0, -D / 2), (W / 2, 0, -D / 2),
                   (W / 2, 0, D / 2), (-W / 2, 0, D / 2)]
        for i in range(4):
            _add_fence_run(b, corners[i], corners[(i + 1) % 4], H, section,
                           post, tile_m)
    else:
        L = pnum(params, ("length_m", "length"), 248.0, lo=1.0, hi=2000.0)
        _add_fence_run(b, (-L / 2, 0, 0), (L / 2, 0, 0), H, section, post,
                       tile_m)


def gen_ground_slab(params, b: MeshBuilder):
    sm = getp(params, ("size_m", "size"), None)
    if sm is not None:
        W, D = pvec(params, ("size_m", "size"), [160.0, 120.0], 2,
                    name="size_m", positive=True)
    else:
        W = pnum(params, ("width_m", "width"), 160.0, lo=1.0, hi=500.0)
        D = pnum(params, ("depth_m", "depth"), 120.0, lo=1.0, hi=500.0)
    t = pnum(params, ("thickness_m", "thickness"), 0.2, lo=0.02, hi=5.0)
    cx = pint(params, ("cells_x",), 24, lo=1, hi=128)
    cz = pint(params, ("cells_z",), 18, lo=1, hi=128)
    tile_m = pnum(params, ("tile_m",), 4.0, lo=1e-4)
    # top surface at y=0, bottom at y=-t
    for j in range(cz):
        z0 = -D / 2.0 + D * j / cz
        z1 = -D / 2.0 + D * (j + 1) / cz
        for i in range(cx):
            x0 = -W / 2.0 + W * i / cx
            x1 = -W / 2.0 + W * (i + 1) / cx
            uvs = [(x0 / tile_m, z0 / tile_m), (x1 / tile_m, z0 / tile_m),
                   (x1 / tile_m, z1 / tile_m), (x0 / tile_m, z1 / tile_m)]
            uv1s = [((x0 + W / 2) / W, (z0 + D / 2) / D),
                    ((x1 + W / 2) / W, (z0 + D / 2) / D),
                    ((x1 + W / 2) / W, (z1 + D / 2) / D),
                    ((x0 + W / 2) / W, (z1 + D / 2) / D)]
            b.add_quad((x0, 0.0, z1), (x1, 0.0, z1), (x1, 0.0, z0),
                       (x0, 0.0, z0), normal=(0, 1, 0), uvs=uvs, uv1s=uv1s)
    # side skirts (perimeter)
    b.add_quad((-W / 2, -t, -D / 2), (-W / 2, -t, D / 2),
               (-W / 2, 0, D / 2), (-W / 2, 0, -D / 2), normal=(-1, 0, 0))
    b.add_quad((W / 2, -t, -D / 2), (W / 2, -t, D / 2),
               (W / 2, 0, D / 2), (W / 2, 0, -D / 2), normal=(1, 0, 0))
    b.add_quad((-W / 2, -t, -D / 2), (W / 2, -t, -D / 2),
               (W / 2, 0, -D / 2), (-W / 2, 0, -D / 2), normal=(0, 0, -1))
    b.add_quad((-W / 2, -t, D / 2), (W / 2, -t, D / 2),
               (W / 2, 0, D / 2), (-W / 2, 0, D / 2), normal=(0, 0, 1))


def gen_prop_kit(params, b: MeshBuilder, fixed_item=None):
    item = fixed_item or pstr(
        params, ("item", "kind"), "crate",
        allowed=("crate", "barrel", "pallet", "cone", "light_pole",
                 "light_tower", "trailer", "generator", "barrier"))
    tile_m = pnum(params, ("tile_m",), 1.0, lo=1e-4)
    if item == "crate":
        size = pvec(params, ("size_m", "size"), [1.0, 1.0, 1.0], 3,
                    positive=True)
        b.add_box((0.0, size[1] / 2.0, 0.0), size, tile_m=tile_m)
    elif item == "barrel":
        r = pnum(params, ("radius_m", "radius"), 0.3, lo=0.05, hi=1.0)
        h = pnum(params, ("height_m", "height"), 0.9, lo=0.1, hi=3.0)
        sides = pint(params, ("sides",), 8, lo=6, hi=16)
        b.add_cylinder_between((0, 0, 0), (0, h, 0), r, sides=sides,
                               cap_start=True, cap_end=True, tile_m=tile_m)
    elif item == "pallet":
        w = pnum(params, ("width_m",), 1.2, lo=0.2, hi=4.0)
        d = pnum(params, ("depth_m",), 0.8, lo=0.2, hi=4.0)
        h = pnum(params, ("height_m",), 0.15, lo=0.05, hi=1.0)
        # 3 bottom beams + 4 top planks (7 boxes = 84 tris)
        for z in (-d / 2 + 0.06, 0.0, d / 2 - 0.06):
            b.add_box((0.0, 0.05, z), (w, 0.1, 0.1), tile_m=tile_m)
        for k in range(4):
            z = -d / 2 + 0.1 + k * (d - 0.2) / 3.0
            b.add_box((0.0, h - 0.025, z), (w, 0.05, 0.12), tile_m=tile_m)
    elif item == "cone":
        r = pnum(params, ("radius_m", "radius"), 0.18, lo=0.03, hi=1.0)
        h = pnum(params, ("height_m", "height"), 0.6, lo=0.1, hi=2.0)
        b.add_cone_between((0, 0, 0), (0, h, 0), r, r * 0.18, sides=8,
                           cap_start=True, cap_end=False, tile_m=tile_m)
    elif item in ("light_pole", "light_tower"):
        h = pnum(params, ("height_m", "height"), 9.0, lo=1.0, hi=30.0)
        r = pnum(params, ("radius_m",), 0.08, lo=0.02, hi=0.5)
        b.add_cylinder_between((0, 0, 0), (0, h, 0), r, sides=6,
                               cap_start=True, cap_end=True, tile_m=tile_m)
        arm = pnum(params, ("arm_m",), 1.2, lo=0.2, hi=4.0)
        b.add_box((arm / 2.0, h - 0.15, 0.0), (arm, 0.12, 0.12),
                  tile_m=tile_m)
        b.add_box((arm, h - 0.35, 0.0), (0.55, 0.22, 0.3), tile_m=tile_m)
    elif item == "trailer":
        l = pnum(params, ("length_m", "length"), 3.2, lo=0.5, hi=10.0)
        w = pnum(params, ("width_m", "width"), 1.6, lo=0.4, hi=3.0)
        h = pnum(params, ("height_m", "height"), 1.3, lo=0.3, hi=4.0)
        b.add_box((0.0, 0.8, 0.0), (l, h, w), tile_m=tile_m)
        for x in (-l * 0.25, l * 0.25):
            b.add_cylinder_between((x, 0.30, -w / 2 - 0.2),
                                   (x, 0.30, w / 2 + 0.2), 0.28, sides=6,
                                   cap_start=True, cap_end=True, tile_m=tile_m)
        b.add_beam((l / 2.0, 0.45, 0.0), (l / 2.0 + 0.7, 0.45, 0.0), 0.12)
    elif item == "generator":
        l = pnum(params, ("length_m", "length"), 1.6, lo=0.3, hi=6.0)
        w = pnum(params, ("width_m", "width"), 0.9, lo=0.3, hi=3.0)
        h = pnum(params, ("height_m", "height"), 0.8, lo=0.2, hi=3.0)
        b.add_box((0.0, h / 2.0 + 0.1, 0.0), (l, h, w), tile_m=tile_m)
        b.add_box((0.0, 0.06, 0.0), (l + 0.15, 0.12, w + 0.15),
                  tile_m=tile_m)
        b.add_cylinder_between((l * 0.3, h + 0.1, 0.0),
                               (l * 0.3, h + 0.45, 0.0), 0.08, sides=6,
                               cap_start=False, cap_end=True, tile_m=tile_m)
    else:  # barrier
        w = pnum(params, ("width_m",), 1.5, lo=0.2, hi=5.0)
        h = pnum(params, ("height_m",), 0.8, lo=0.2, hi=3.0)
        d = pnum(params, ("depth_m",), 0.3, lo=0.05, hi=2.0)
        b.add_box((0.0, h / 2.0, 0.0), (w, h, d * 0.35), tile_m=tile_m)
        for sgn in (-1.0, 1.0):
            b.add_box((sgn * (w / 2.0 - 0.1), h * 0.25, 0.0),
                      (0.1, h * 0.5, d), tile_m=tile_m)


def gen_weeds(params, b: MeshBuilder):
    w = pnum(params, ("width_m", "width"), 0.9, lo=0.1, hi=5.0)
    h = pnum(params, ("height_m", "height"), 0.6, lo=0.1, hi=5.0)
    cards = pint(params, ("cards",), 2, lo=1, hi=4)
    hw = w / 2.0
    for k in range(cards):
        ang = TWO_PI * k / (2.0 * cards)
        dx = dcos(ang) * hw
        dz = dsin(ang) * hw
        # vertical card from y=0..h
        b.add_quad((-dx, 0.0, -dz), (dx, 0.0, dz), (dx, h, dz),
                   (-dx, h, -dz),
                   normal=(dcos(ang + 1.5707963267948966), 0.0,
                           dsin(ang + 1.5707963267948966)),
                   uvs=[(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)])


def gen_rubble(params, b: MeshBuilder):
    seed = int(getp(params, ("seed",), getattr(b, "_seed", 0))) & 0xFFFFFFFF
    count = pint(params, ("count", "pieces"), 5, lo=1, hi=32)
    spread = pnum(params, ("radius_m", "spread_m"), 1.0, lo=0.1, hi=10.0)
    size = pnum(params, ("size_m", "piece_size_m"), 0.35, lo=0.02, hi=2.0)
    for k in range(count):
        from .texcore import cell_hash
        h1 = cell_hash(seed, 0x77, k, 0)
        h2 = cell_hash(seed, 0x78, k, 0)
        h3 = cell_hash(seed, 0x79, k, 0)
        ang = TWO_PI * ((h1 & 0xFFFF) / 65536.0)
        rad = spread * ((h2 & 0xFFFF) / 65536.0) * 0.8
        cx = dcos(ang) * rad
        cz = dsin(ang) * rad
        r = size * (0.5 + 0.6 * ((h3 & 0xFF) / 255.0))
        b.add_octahedron((cx, r * 0.5, cz), r,
                         scale=(1.0 + 0.4 * ((h1 >> 16 & 7) / 7.0),
                                0.55 + 0.3 * ((h2 >> 16 & 7) / 7.0),
                                1.0 + 0.3 * ((h3 >> 16 & 7) / 7.0)))
