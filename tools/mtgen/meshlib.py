# SPDX-License-Identifier: MIT
"""Deterministic mesh builder + .mtmesh v1 writer (stdlib only, no math)."""
from __future__ import annotations

import struct

from mtlvl_hash import xxh64

PI = 3.141592653589793
TWO_PI = 6.283185307179586


def dsqrt(x: float) -> float:
    if x <= 0.0:
        return 0.0
    return x ** 0.5


def dsin(x: float) -> float:
    while x > PI:
        x -= TWO_PI
    while x < -PI:
        x += TWO_PI
    x2 = x * x
    term = x
    s = x
    for n in (3, 5, 7, 9, 11, 13, 15):
        term *= -x2 / (n * (n - 1))
        s += term
    return s


def dcos(x: float) -> float:
    return dsin(x + PI / 2.0)


def vadd(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def vsub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def vmul(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def vdot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def vcross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def vlen(a):
    return dsqrt(vdot(a, a))


def vnorm(a, fallback=(0.0, 1.0, 0.0)):
    ln = vlen(a)
    if ln < 1e-12:
        return fallback
    return (a[0] / ln, a[1] / ln, a[2] / ln)


def f32(v: float) -> float:
    return struct.unpack("<f", struct.pack("<f", float(v)))[0]


def qnorm8(n):
    n = vnorm(n)
    out = []
    for c in n:
        v = int(c * 127.0 + (0.5 if c >= 0 else -0.5))
        if v < -127:
            v = -127
        elif v > 127:
            v = 127
        out.append(v)
    if out[0] == 0 and out[1] == 0 and out[2] == 0:
        return (0, 127, 0)
    return tuple(out)


class MeshBuilder:
    def __init__(self, vertex_format: int = 0, tile_m: float = 1.0,
                 default_ca: int = 0xF0):
        self.vertex_format = int(vertex_format)
        if self.vertex_format not in (0, 1):
            raise ValueError("vertex_format must be 0 (world) or 1 (prop)")
        self.tile_m = float(tile_m) if tile_m and tile_m > 0 else 1.0
        self.default_ca = int(default_ca) & 0xFF
        self.verts = []
        self.triangles = []
        self.custom_lods = None
        self.warnings = []

    def add_vertex(self, pos, nrm, uv0=(0.0, 0.0), uv1=(0.0, 0.0),
                   rgba=None, ca=None):
        if self.vertex_format == 0:
            col = self.default_ca if ca is None else (int(ca) & 0xFF)
            self.verts.append((tuple(float(c) for c in pos),
                               tuple(float(c) for c in nrm),
                               (float(uv0[0]), float(uv0[1])),
                               (float(uv1[0]), float(uv1[1])), col))
        else:
            col = (255, 255, 255, 255) if rgba is None else tuple(int(c) & 255 for c in rgba[:4])
            if len(col) < 4:
                col = col + (255,) * (4 - len(col))
            self.verts.append((tuple(float(c) for c in pos),
                               tuple(float(c) for c in nrm),
                               (float(uv0[0]), float(uv0[1])),
                               (0.0, 0.0), col))
        return len(self.verts) - 1

    def add_tri_idx(self, a, b, c):
        if a == b or b == c or a == c:
            return
        self.triangles.append((a, b, c))

    def _box_uv(self, p, normal, tile_m):
        n = normal
        ax, ay, az = abs(n[0]), abs(n[1]), abs(n[2])
        if az >= ax and az >= ay:
            return (p[0] / tile_m, p[1] / tile_m)
        if ax >= ay:
            return (p[2] / tile_m, p[1] / tile_m)
        return (p[0] / tile_m, p[2] / tile_m)

    def add_quad(self, p0, p1, p2, p3, normal=None, uvs=None, uv1s=None,
                 rgba=None, ca=None, tile_m=None, box_uv=True):
        pts = [tuple(float(c) for c in p) for p in (p0, p1, p2, p3)]
        uv_list = list(uvs) if uvs is not None else None
        uv1_list = list(uv1s) if uv1s is not None else \
            [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
        fn = vcross(vsub(pts[1], pts[0]), vsub(pts[2], pts[0]))
        if vlen(fn) < 1e-12:
            fn = vcross(vsub(pts[2], pts[0]), vsub(pts[3], pts[0]))
            if vlen(fn) < 1e-12:
                return None
        if normal is not None:
            want = vnorm(normal)
            if vdot(fn, want) < 0.0:
                pts = [pts[0], pts[3], pts[2], pts[1]]
                if uv_list is not None:
                    uv_list = [uv_list[0], uv_list[3], uv_list[2], uv_list[1]]
                uv1_list = [uv1_list[0], uv1_list[3], uv1_list[2], uv1_list[1]]
                fn = vcross(vsub(pts[1], pts[0]), vsub(pts[2], pts[0]))
            nrm = want
        else:
            nrm = vnorm(fn)
        tm = self.tile_m if tile_m is None else (tile_m if tile_m > 0 else self.tile_m)
        if uv_list is None:
            if box_uv:
                uv_list = [self._box_uv(p, nrm, tm) for p in pts]
            else:
                uv_list = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
        idx = []
        for i in range(4):
            idx.append(self.add_vertex(pts[i], nrm, uv_list[i], uv1_list[i],
                                       rgba=rgba, ca=ca))
        self.add_tri_idx(idx[0], idx[1], idx[2])
        self.add_tri_idx(idx[0], idx[2], idx[3])
        return idx

    def add_tri(self, p0, p1, p2, normal=None, uvs=None, uv1s=None,
                rgba=None, ca=None, tile_m=None, box_uv=True):
        pts = [tuple(float(c) for c in p) for p in (p0, p1, p2)]
        uv_list = list(uvs) if uvs is not None else None
        uv1_list = list(uv1s) if uv1s is not None else \
            [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0)]
        fn = vcross(vsub(pts[1], pts[0]), vsub(pts[2], pts[0]))
        if vlen(fn) < 1e-12:
            return None
        if normal is not None:
            want = vnorm(normal)
            if vdot(fn, want) < 0.0:
                pts = [pts[0], pts[2], pts[1]]
                if uv_list is not None:
                    uv_list = [uv_list[0], uv_list[2], uv_list[1]]
                uv1_list = [uv1_list[0], uv1_list[2], uv1_list[1]]
            nrm = want
        else:
            nrm = vnorm(fn)
        tm = self.tile_m if tile_m is None else (tile_m if tile_m > 0 else self.tile_m)
        if uv_list is None:
            if box_uv:
                uv_list = [self._box_uv(p, nrm, tm) for p in pts]
            else:
                uv_list = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0)]
        idx = []
        for i in range(3):
            idx.append(self.add_vertex(pts[i], nrm, uv_list[i], uv1_list[i],
                                       rgba=rgba, ca=ca))
        self.add_tri_idx(idx[0], idx[1], idx[2])
        return idx

    def add_box(self, center, size, tile_m=None, rgba=None, ca=None,
                faces="all"):
        cx, cy, cz = center
        hx, hy, hz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        x0, x1 = cx - hx, cx + hx
        y0, y1 = cy - hy, cy + hy
        z0, z1 = cz - hz, cz + hz
        if "all" in faces or "+z" in faces:
            self.add_quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1),
                          normal=(0, 0, 1), rgba=rgba, ca=ca, tile_m=tile_m)
        if "all" in faces or "-z" in faces:
            self.add_quad((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0),
                          normal=(0, 0, -1), rgba=rgba, ca=ca, tile_m=tile_m)
        if "all" in faces or "+x" in faces:
            self.add_quad((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1),
                          normal=(1, 0, 0), rgba=rgba, ca=ca, tile_m=tile_m)
        if "all" in faces or "-x" in faces:
            self.add_quad((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0),
                          normal=(-1, 0, 0), rgba=rgba, ca=ca, tile_m=tile_m)
        if "all" in faces or "+y" in faces:
            self.add_quad((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0),
                          normal=(0, 1, 0), rgba=rgba, ca=ca, tile_m=tile_m)
        if "all" in faces or "-y" in faces:
            self.add_quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1),
                          normal=(0, -1, 0), rgba=rgba, ca=ca, tile_m=tile_m)

    def add_box_bottom(self, center_xz, size, height, **kw):
        """Box with origin at bottom centre (y=0..height)."""
        self.add_box((center_xz[0], height * 0.5, center_xz[1]),
                     (size[0], height, size[1]), **kw)

    def add_cylinder_between(self, p0, p1, radius, sides=6, cap_start=True,
                             cap_end=True, color=None, ca=None, tile_m=None,
                             uv_scale=1.0):
        p0 = tuple(float(c) for c in p0)
        p1 = tuple(float(c) for c in p1)
        axis_v = vsub(p1, p0)
        ln = vlen(axis_v)
        if ln < 1e-9 or radius <= 0:
            return
        a = vmul(axis_v, 1.0 / ln)
        if abs(a[1]) < 0.9:
            h = (0.0, 1.0, 0.0)
        else:
            h = (1.0, 0.0, 0.0)
        u = vnorm(vcross(a, h))
        v = vnorm(vcross(a, u))
        sides = max(3, int(sides))
        ring0 = []
        ring1 = []
        for i in range(sides):
            ang = TWO_PI * i / sides
            off = vadd(vmul(u, dcos(ang) * radius), vmul(v, dsin(ang) * radius))
            ring0.append(vadd(p0, off))
            ring1.append(vadd(p1, off))
        tm = self.tile_m if tile_m is None else tile_m
        for i in range(sides):
            j = (i + 1) % sides
            angm = TWO_PI * (i + 0.5) / sides
            radial = vadd(vmul(u, dcos(angm)), vmul(v, dsin(angm)))
            self.add_quad(ring0[i], ring0[j], ring1[j], ring1[i],
                          normal=radial, rgba=color, ca=ca, tile_m=tm,
                          uv1s=[(i / sides, 0.0), ((i + 1) / sides, 0.0),
                                ((i + 1) / sides, ln / tm), (i / sides, ln / tm)])
        if cap_start:
            for i in range(1, sides - 1):
                self.add_tri(p0, ring0[i + 1], ring0[i], normal=vmul(a, -1.0),
                             rgba=color, ca=ca, tile_m=tm)
        if cap_end:
            for i in range(1, sides - 1):
                self.add_tri(p1, ring1[i], ring1[i + 1], normal=a,
                             rgba=color, ca=ca, tile_m=tm)

    def add_cone_between(self, p0, p1, r0, r1, sides=8, cap_start=True,
                         cap_end=True, color=None, ca=None, tile_m=None):
        p0 = tuple(float(c) for c in p0)
        p1 = tuple(float(c) for c in p1)
        axis_v = vsub(p1, p0)
        ln = vlen(axis_v)
        if ln < 1e-9:
            return
        a = vmul(axis_v, 1.0 / ln)
        if abs(a[1]) < 0.9:
            h = (0.0, 1.0, 0.0)
        else:
            h = (1.0, 0.0, 0.0)
        u = vnorm(vcross(a, h))
        v = vnorm(vcross(a, u))
        sides = max(3, int(sides))
        ring0 = []
        ring1 = []
        for i in range(sides):
            ang = TWO_PI * i / sides
            off0 = vadd(vmul(u, dcos(ang) * r0), vmul(v, dsin(ang) * r0))
            off1 = vadd(vmul(u, dcos(ang) * r1), vmul(v, dsin(ang) * r1))
            ring0.append(vadd(p0, off0))
            ring1.append(vadd(p1, off1))
        tm = self.tile_m if tile_m is None else tile_m
        for i in range(sides):
            j = (i + 1) % sides
            if r1 <= 1e-9:
                self.add_tri(ring0[i], ring0[j], p1, rgba=color, ca=ca,
                             tile_m=tm)
            elif r0 <= 1e-9:
                self.add_tri(p0, ring1[j], ring1[i], rgba=color, ca=ca,
                             tile_m=tm)
            else:
                self.add_quad(ring0[i], ring0[j], ring1[j], ring1[i],
                              rgba=color, ca=ca, tile_m=tm)
        if cap_start and r0 > 1e-9:
            for i in range(1, sides - 1):
                self.add_tri(p0, ring0[i + 1], ring0[i], normal=vmul(a, -1.0),
                             rgba=color, ca=ca, tile_m=tm)
        if cap_end and r1 > 1e-9:
            for i in range(1, sides - 1):
                self.add_tri(p1, ring1[i], ring1[i + 1], normal=a,
                             rgba=color, ca=ca, tile_m=tm)

    def add_beam(self, p0, p1, thickness, color=None, ca=None, sides=4):
        self.add_cylinder_between(p0, p1, thickness * 0.5, sides=sides,
                                  cap_start=False, cap_end=False,
                                  color=color, ca=ca)

    def add_octahedron(self, center, radius, color=None, ca=None,
                       scale=(1.0, 1.0, 1.0)):
        cx, cy, cz = center
        rx, ry, rz = radius * scale[0], radius * scale[1], radius * scale[2]
        top = (cx, cy + ry, cz)
        bot = (cx, cy - ry, cz)
        ring = [(cx + rx, cy, cz), (cx, cy, cz + rz),
                (cx - rx, cy, cz), (cx, cy, cz - rz)]
        for i in range(4):
            a = ring[i]
            b = ring[(i + 1) % 4]
            self.add_tri(top, a, b, rgba=color, ca=ca)
            self.add_tri(bot, b, a, rgba=color, ca=ca)


def _subset_indices(indices_all, ratio):
    nt = len(indices_all) // 3
    if nt <= 0:
        return []
    keep = int(nt * ratio + 0.999999)
    if keep < 1:
        keep = 1
    if keep > nt:
        keep = nt
    return list(indices_all[:keep * 3])


def write_mtmesh(builder: MeshBuilder, lod_count: int = 1,
                 ratios=None, budget_tris_lod0=None):
    """Serialize MeshBuilder to .mtmesh v1; returns (bytes, info)."""
    if not builder.verts or not builder.triangles:
        raise ValueError("mesh has no geometry")
    vc = len(builder.verts)
    if vc < 1 or vc > 60000:
        raise ValueError("vertex_count %d out of range 1..60000" % vc)
    lod_count = int(lod_count)
    if lod_count < 1 or lod_count > 3:
        raise ValueError("lod_count must be 1..3")
    ratios = list(ratios) if ratios else [1.0, 0.45, 0.16]
    while len(ratios) < 3:
        ratios.append([0.45, 0.16, 0.16][len(ratios) - 1])
    ratios[0] = 1.0
    nt = len(builder.triangles)
    if budget_tris_lod0 is not None and nt > int(budget_tris_lod0):
        raise ValueError("BUDGET: triangles_lod0 %d > budget %d"
                         % (nt, int(budget_tris_lod0)))
    idx_all = []
    for (a, b, c) in builder.triangles:
        idx_all.extend((a, b, c))
    lods = [idx_all]
    if lod_count >= 2:
        if builder.custom_lods and len(builder.custom_lods) > 1 and builder.custom_lods[1]:
            lods.append(list(builder.custom_lods[1]))
        else:
            lods.append(_subset_indices(idx_all, ratios[1]))
    if lod_count >= 3:
        if builder.custom_lods and len(builder.custom_lods) > 2 and builder.custom_lods[2]:
            lods.append(list(builder.custom_lods[2]))
        else:
            lods.append(_subset_indices(idx_all, ratios[2]))
    # ensure valid non-empty multiple-of-3 lods; drop broken extras
    while len(lods) > 1 and (len(lods[-1]) < 3 or len(lods[-1]) % 3 != 0):
        lods.pop()
    lod_count = len(lods)
    for k, li in enumerate(lods):
        if len(li) < 3 or len(li) % 3 != 0:
            raise ValueError("LOD %d index_count invalid" % k)
        for v in li:
            if v < 0 or v >= vc:
                raise ValueError("index out of range in LOD %d" % k)
    if nt > 0xFFFF * 3:
        pass
    # ---- pack vertices ----
    verts_buf = bytearray()
    amin = [1e30, 1e30, 1e30]
    amax = [-1e30, -1e30, -1e30]
    for (pos, nrm, uv0, uv1, col) in builder.verts:
        x, y, z = f32(pos[0]), f32(pos[1]), f32(pos[2])
        for i, v in enumerate((x, y, z)):
            if v < amin[i]:
                amin[i] = v
            if v > amax[i]:
                amax[i] = v
        nx, ny, nz = qnorm8(nrm)
        u0, v0 = f32(uv0[0]), f32(uv0[1])
        if builder.vertex_format == 0:
            u1, v1 = f32(uv1[0]), f32(uv1[1])
            verts_buf += struct.pack("<3f3bB4f", x, y, z, nx, ny, nz,
                                     int(col) & 0xFF, u0, v0, u1, v1)
        else:
            r, g, b, a = col if isinstance(col, tuple) else (255, 255, 255, 255)
            verts_buf += struct.pack("<3f3bB4B2f4x", x, y, z, nx, ny, nz, 0,
                                     int(r) & 255, int(g) & 255, int(b) & 255,
                                     int(a) & 255, u0, v0)
    if len(verts_buf) != vc * 32:
        raise ValueError("internal vertex size mismatch")
    # ---- indices ----
    firsts = []
    off = 0
    lod_table = bytearray()
    idx_buf = bytearray()
    for k, li in enumerate(lods):
        firsts.append(off)
        lod_table += struct.pack("<4I", off, len(li),
                                 int(ratios[k] * 65536.0 + 0.5) if k > 0 else 65536,
                                 0)
        for v in li:
            idx_buf += struct.pack("<H", v)
        off += len(li)
    header = bytearray(64)
    header[0:8] = b"MTMSH\x00\x00\x00"
    flags = 0
    if builder.vertex_format == 0:
        flags |= 1
    if lod_count > 1:
        flags |= 2
    struct.pack_into("<6I", header, 8, 1, 64, flags, builder.vertex_format,
                     vc, lod_count)
    struct.pack_into("<3f3f", header, 32, amin[0], amin[1], amin[2],
                     amax[0], amax[1], amax[2])
    struct.pack_into("<II", header, 56, 64, 0)
    blob = bytearray(header) + lod_table
    if len(blob) % 16:
        blob += b"\x00" * (16 - len(blob) % 16)
    vert_off = len(blob)
    blob += verts_buf
    if len(blob) % 16:
        blob += b"\x00" * (16 - len(blob) % 16)
    idx_off = len(blob)
    blob += idx_buf
    file_hash = xxh64(bytes(blob), 0)
    out = bytes(blob) + struct.pack("<Q", file_hash)
    info = {
        "vertex_format": builder.vertex_format,
        "vertex_format_name": "world" if builder.vertex_format == 0 else "prop",
        "vertex_count": vc,
        "triangles_lod0": nt,
        "index_count_lod0": len(lods[0]),
        "lod_count": lod_count,
        "lods": [{
            "level": k,
            "first_index": firsts[k],
            "index_count": len(li),
            "triangles": len(li) // 3,
            "target_ratio_q16": struct.unpack_from("<I", lod_table, 16 * k + 8)[0],
        } for k, li in enumerate(lods)],
        "aabb_min": [amin[0], amin[1], amin[2]],
        "aabb_max": [amax[0], amax[1], amax[2]],
        "flags": flags,
        "has_uv1": builder.vertex_format == 0,
        "vert_offset": vert_off,
        "idx_offset": idx_off,
        "file_size": len(out),
        "file_hash": "0x%016x" % file_hash,
        "content_hash": "0x%016x" % xxh64(bytes(blob), 0),
    }
    return out, info
