# Copyright (C) 2026 The Community Kingpin contributors
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#
# See the GNU General Public License for more details.
"""bsp.py: an IBSP 38 writer for the generated maps: two box rooms that share a wall with a doorway and a window,
built straight into a BSP tree (no map compiler), with brushes for the floor and the door (the collision model)."""

import math
import struct
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass

from gen.formats import RGB, Point, Vec

SURF_LIGHT, SURF_SKY, SURF_WARP, SURF_TRANS33, SURF_TRANS66 = 1, 4, 8, 0x10, 0x20
SURF_ALPHA = 0x1000
SURF_BAKED_LIGHT = 0x10000  # the map author's flag: a translucent face keeps the light the map was compiled with
CONTENTS_SOLID, CONTENTS_WATER = 1, 32
STYLE_NONE = 255
ROOM_SIZE, ROOM_HEIGHT = 256, 128
BSPX_NAMELEN = 24  # the name of a BSPX directory entry, zero-padded

Styles = tuple[int, int, int, int]


@dataclass
class Node:
    plane: int
    children: list[int]
    mins: Vec
    maxs: Vec
    faces: Sequence[int]


class Bsp:
    def __init__(self) -> None:
        self.planes: list[tuple[Point, float, int]] = []
        self.plane_index: dict[tuple[int, float], int] = {}
        self.verts: list[Point] = []
        self.edges: list[tuple[int, int]] = [(0, 0)]
        self.surfedges: list[int] = []
        self.texinfo: list[tuple[Vec, Vec, int, int, str]] = []
        self.tex_index: dict[tuple[str, int, int, int, tuple[float, float]], int] = {}
        self.faces: list[tuple[int, int, int, int, int, Sequence[int], int]] = []
        self.lighting = bytearray()
        self.nodes: list[Node] = []
        self.leafs: list[tuple[int, int, int, Vec, Vec, int, int]] = []
        self.leaffaces: list[int] = []
        self.leaf_brushes: dict[int, list[int]] = {}
        self.brushes: list[int] = []
        self.brushsides: list[int] = []
        self.models: list[tuple[Vec, Vec, Vec, int, int, int]] = []

    # ---- pieces ----
    def plane(self, axis: int, dist: float) -> int:
        key = (axis, dist)
        if key not in self.plane_index:
            n = [0.0, 0.0, 0.0]
            n[axis] = 1.0
            self.plane_index[key] = len(self.planes)
            self.planes.append((tuple(n), float(dist), axis))
            # the opposite plane, as map compilers store them in pairs
            m = [0.0, 0.0, 0.0]
            m[axis] = -1.0
            self.planes.append((tuple(m), -float(dist), axis))
        return self.plane_index[key]

    def tex(self, name: str, axis: int, flags: int = 0, value: int = 0, scale: tuple[float, float] = (1, 1)) -> int:
        """texture axes for an axial face (Quake II's base axes), one texel per unit; scale: texels per unit along s
        and t (a face's lightmap is one luxel per 16 texels)"""
        s, t = {2: ((1, 0, 0), (0, -1, 0)), 0: ((0, 1, 0), (0, 0, -1)), 1: ((1, 0, 0), (0, 0, -1))}[axis]
        key = (name, axis, flags, value, scale)
        if key not in self.tex_index:
            self.tex_index[key] = len(self.texinfo)
            self.texinfo.append((tuple(c * scale[0] for c in s), tuple(c * scale[1] for c in t), flags, value, name))
        return self.tex_index[key]

    def polygon(
        self, axis: int, dist: float, side: int, corners: Sequence[Point], *, ti: int, styles: Styles, lightofs: int
    ) -> int:
        """a face on the plane coordinate[axis] = dist with its own vertices and edges, wound clockwise seen from the
        side it faces (side 0: facing +axis, 1: facing -axis). Returns the face number."""
        corners = list(corners)
        normal = [0, 0, 0]
        normal[axis] = 1 if side == 0 else -1
        e1 = [corners[1][i] - corners[0][i] for i in range(3)]
        e2 = [corners[2][i] - corners[0][i] for i in range(3)]
        cross = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        if sum(cross[i] * normal[i] for i in range(3)) > 0:
            corners.reverse()
        first = len(self.surfedges)
        base = len(self.verts)
        n = len(corners)
        self.verts.extend(corners)
        for k in range(n):
            self.edges.append((base + k, base + (k + 1) % n))
            self.surfedges.append(len(self.edges) - 1)
        self.faces.append((self.plane(axis, dist), side, first, n, ti, styles, lightofs))
        return len(self.faces) - 1

    def again(self, face: int) -> int:
        """another face with the record of `face` (the same vertices, edges, texture, light): returns its number"""
        self.faces.append(self.faces[face])
        return len(self.faces) - 1

    def face(
        self,
        axis: int,
        dist: float,
        side: int,
        rect: tuple[float, float, float, float],
        texname: str,
        *,
        flags: int = 0,
        styles: Styles = (0, STYLE_NONE, STYLE_NONE, STYLE_NONE),
        light: RGB = (160, 160, 160),
    ) -> int:
        """a rectangle on the plane coordinate[axis] = dist; rect = (u0, u1, v0, v1) over the two other axes in order;
        side 0: facing +axis, 1: facing -axis. Returns the face number."""
        a, b = [i for i in range(3) if i != axis]
        u0, u1, v0, v1 = rect
        corners: list[Point] = []
        for u, v in ((u0, v0), (u1, v0), (u1, v1), (u0, v1)):
            p = [0.0, 0.0, 0.0]
            p[axis], p[a], p[b] = dist, u, v
            corners.append(tuple(p))
        ti = self.tex(texname, axis, flags)
        lightofs = -1
        st = list(styles)
        if not flags & (SURF_SKY | SURF_WARP):
            s_ax, t_ax = self.texinfo[ti][0], self.texinfo[ti][1]
            ss = [sum(c[i] * s_ax[i] for i in range(3)) for c in corners]
            ts = [sum(c[i] * t_ax[i] for i in range(3)) for c in corners]
            smax = math.ceil(max(ss) / 16) - math.floor(min(ss) / 16) + 1
            tmax = math.ceil(max(ts) / 16) - math.floor(min(ts) / 16) + 1
            lightofs = len(self.lighting)
            for k, style in enumerate(st):
                if style == STYLE_NONE:
                    break
                for y in range(tmax):
                    for x in range(smax):
                        g = 0.55 + 0.45 * (x + y) / max(1, smax + tmax - 2)
                        col = light if k == 0 else (200, 60, 40) if k == 1 else (40, 80, 220)
                        self.lighting += bytes(min(255, int(c * g)) for c in col)
        else:
            st = [STYLE_NONE] * 4
        return self.polygon(axis, dist, side, corners, ti=ti, styles=(st[0], st[1], st[2], st[3]), lightofs=lightofs)

    def leaf(self, contents: int, cluster: int, area: int, mins: Vec, maxs: Vec, *, faces: Sequence[int]) -> int:
        first = len(self.leaffaces)
        self.leaffaces += faces
        self.leafs.append((contents, cluster, area, mins, maxs, first, len(faces)))
        return len(self.leafs) - 1

    def brush(self, mins: Vec, maxs: Vec) -> int:
        """a solid box: six sides on the axial planes (each side's plane faces out of the box)"""
        self.brushes.append(len(self.brushsides))
        for axis in range(3):
            self.brushsides += [self.plane(axis, maxs[axis]), self.plane(axis, mins[axis]) + 1]
        return len(self.brushes) - 1

    def node(self, axis: int, dist: float, mins: Vec, maxs: Vec, faces: Sequence[int]) -> int:
        """a node; children are set later (node indices, or -(leaf + 1))"""
        self.nodes.append(Node(self.plane(axis, dist), [0, 0], mins, maxs, faces))
        return len(self.nodes) - 1

    # ---- the file ----
    def pack(
        self,
        entities: str,
        visibility: bytes,
        areas: Sequence[tuple[int, int]],
        areaportals: Sequence[tuple[int, int]],
        *,
        qbsp: bool = False,
        fill: Mapping[int, int] | None = None,
        bspx: Sequence[tuple[bytes, bytes]] = (),
    ) -> bytes:
        """the file; qbsp: the QBSP map layout (32-bit fields, which other Quake II engines and compilers use) for the
        seven lumps that widen (nodes, leafs, faces, edges, brush sides, leaf faces, leaf brushes), the same values.
        fill: lump number to a record count: the lump is filled up to it with copies of its last record (more than
        65,535 records, which the QBSP layout's indexes reach; a copy of a node or a leaf is the caller's to make
        harmless). bspx: the lumps of a BSPX directory after the last lump, as (name, data)"""
        node_fmt, leaf_fmt, face_fmt = (
            ("<3i6f2I", "<3i6f4I", "<Iiiii4Bi") if qbsp else ("<3i6h2H", "<ihh6hHHHH", "<Hhihh4Bi")
        )
        edge_fmt, side_fmt, index_fmt = ("<II", "<Ii", "<I") if qbsp else ("<HH", "<Hh", "<H")
        bound: Callable[[float], float] = float if qbsp else int
        lumps = [b""] * 19
        lumps[0] = entities.encode() + b"\0"
        lumps[1] = b"".join(struct.pack("<3ffi", *n, d, t) for n, d, t in self.planes)
        lumps[2] = b"".join(struct.pack("<3f", *v) for v in self.verts)
        lumps[3] = visibility
        records: list[bytes] = []
        for node in self.nodes:
            fl = sorted(node.faces)
            first = fl[0] if fl else 0
            if fl != list(range(first, first + len(fl))):
                msg = "a node's faces must be consecutive"
                raise ValueError(msg)
            records.append(
                struct.pack(
                    node_fmt,
                    node.plane,
                    node.children[0],
                    node.children[1],
                    *[bound(v) for v in node.mins],
                    *[bound(v) for v in node.maxs],
                    first,
                    len(fl),
                )
            )
        lumps[4] = b"".join(records)
        lumps[5] = b"".join(
            struct.pack("<8fii32si", *s, 0, *t, 0, f, v, n.encode(), -1) for s, t, f, v, n in self.texinfo
        )
        lumps[6] = b"".join(
            struct.pack(face_fmt, p, side, first, n, ti, *st, lo) for p, side, first, n, ti, st, lo in self.faces
        )
        lumps[7] = bytes(self.lighting)
        leafbrushes: list[int] = []
        records = []
        for k, (c, cl, ar, mn, mx, ff, nf) in enumerate(self.leafs):
            lb = self.leaf_brushes.get(k, [])
            dims = [bound(v) for v in (*mn, *mx)]
            records.append(struct.pack(leaf_fmt, c, cl, ar, *dims, ff, nf, len(leafbrushes), len(lb)))
            leafbrushes += lb
        lumps[8] = b"".join(records)
        lumps[9] = b"".join(struct.pack(index_fmt, f) for f in self.leaffaces)
        lumps[10] = b"".join(struct.pack(index_fmt, n) for n in leafbrushes)
        lumps[11] = b"".join(struct.pack(edge_fmt, *e) for e in self.edges)
        lumps[12] = b"".join(struct.pack("<i", s) for s in self.surfedges)
        lumps[13] = b"".join(
            struct.pack("<9fiii", *mn, *mx, *org, head, ff, nf) for mn, mx, org, head, ff, nf in self.models
        )
        lumps[14] = b"".join(struct.pack("<iii", first, 6, CONTENTS_SOLID) for first in self.brushes)
        lumps[15] = b"".join(struct.pack(side_fmt, p, 0) for p in self.brushsides)
        lumps[17] = b"".join(struct.pack("<ii", n, f) for n, f in areas)
        lumps[18] = b"".join(struct.pack("<ii", p, a) for p, a in areaportals)
        counts = [0, len(self.planes), len(self.verts), 0, len(self.nodes), len(self.texinfo), len(self.faces), 0]
        counts += [len(self.leafs), len(self.leaffaces), len(leafbrushes), len(self.edges), len(self.surfedges)]
        counts += [len(self.models), len(self.brushes), len(self.brushsides), 0, len(areas), len(areaportals)]
        for k, count in (fill or {}).items():
            if not counts[k] or count < counts[k]:
                msg = f"lump {k} cannot be filled to {count} records"
                raise ValueError(msg)
            size = len(lumps[k]) // counts[k]
            lumps[k] += lumps[k][-size:] * (count - counts[k])
        ofs = 8 + 19 * 8
        head = (b"QBSP" if qbsp else b"IBSP") + struct.pack("<i", 38)
        body = b""
        for lump in lumps:
            head += struct.pack("<ii", ofs + len(body), len(lump))
            body += lump + b"\0" * (-len(lump) % 4)
        return head + body + (bspx_directory(len(head) + len(body), bspx) if bspx else b"")


def bspx_directory(start: int, lumps: Sequence[tuple[bytes, bytes]]) -> bytes:
    """a BSPX directory at file offset `start` (the end of the last lump, a multiple of 4): the four bytes BSPX, the
    count, an entry for each lump (its name zero-padded to BSPX_NAMELEN bytes, its offset, its length), then the lumps'
    data, each from a multiple of 4"""
    at = start + 8 + (BSPX_NAMELEN + 8) * len(lumps)
    entries, data = b"", b""
    for name, blob in lumps:
        if len(name) > BSPX_NAMELEN:
            msg = f"BSPX lump name {name!r} is longer than {BSPX_NAMELEN} bytes"
            raise ValueError(msg)
        entries += name.ljust(BSPX_NAMELEN, b"\0") + struct.pack("<ii", at + len(data), len(blob))
        data += blob + b"\0" * (-len(blob) % 4)
    return b"BSPX" + struct.pack("<i", len(lumps)) + entries + data


Wall = tuple[int, float, bool, Sequence[int]]


def _chain(b: Bsp, walls: Sequence[Wall], leaf_of: int, box: tuple[Vec, Vec]) -> int:
    """walls: [(axis, dist, room_on_front, face numbers)]; returns the first node"""
    nodes = [b.node(ax, d, box[0], box[1], fs) for ax, d, _, fs in walls]
    for k, (_, _, front, _) in enumerate(walls):
        nxt = nodes[k + 1] if k + 1 < len(nodes) else leaf_of
        b.nodes[nodes[k]].children = [nxt, -1] if front else [-1, nxt]
    return nodes[0]


def _room_a(b: Bsp, tex: Callable[[str], str], light: RGB, styles: Styles, shared: Sequence[int]) -> int:
    """room A's faces, its leaf and its chain of nodes; shared: the faces on the root node room A sees"""
    w, h = ROOM_SIZE, ROOM_HEIGHT
    fa = {
        "floor": [b.face(2, 0, 0, (0, 256, 0, 256), tex("floor"), styles=styles, light=light)],
        "ceil": [b.face(2, h, 1, (0, 256, 0, 256), tex("ceil"), styles=(0, 2, STYLE_NONE, STYLE_NONE), light=light)],
        "x0": [b.face(0, 0, 0, (0, w, 0, h), tex("wall"), light=light)],
        "y0": [b.face(1, 0, 0, (0, 256, 0, h), tex("wall"), light=light)],
        "y1": [b.face(1, w, 1, (0, 256, 0, h), tex("wall"), light=light)],
    }
    a_faces = [f for fs in fa.values() for f in fs] + list(shared)
    leaf_a = b.leaf(0, 0, 1, (0, 0, 0), (256, 256, 128), faces=sorted(set(a_faces)))
    walls: list[Wall] = [
        (2, 0, True, fa["floor"]),
        (2, h, False, fa["ceil"]),
        (0, 0, True, fa["x0"]),
        (1, 0, True, fa["y0"]),
        (1, w, False, fa["y1"]),
    ]
    return _chain(b, walls, -(leaf_a + 1), ((0, 0, 0), (256, 256, 128)))


def _room_b(b: Bsp, tex: Callable[[str], str], light: RGB, shared: Sequence[int], *, sky: bool, water: bool) -> int:
    """room B's faces, its leaf (two, split at the water) and its chain of nodes"""
    w, h = ROOM_SIZE, ROOM_HEIGHT
    fb = {
        "floor": [b.face(2, 0, 0, (256, 512, 0, 256), tex("floor"), light=light)],
        "ceil": [
            b.face(
                2,
                h,
                1,
                (256, 512, 0, 256),
                tex("sky") if sky else tex("ceil"),
                flags=SURF_SKY if sky else 0,
                light=light,
            )
        ],
        "x1": [b.face(0, 512, 1, (0, w, 0, h), tex("wall"), light=light)],
        "y0": [b.face(1, 0, 0, (256, 512, 0, h), tex("wall"), light=light)],
        "y1": [b.face(1, w, 1, (256, 512, 0, h), tex("wall"), light=light)],
    }
    b_walls = [f for fs in fb.values() for f in fs] + list(shared)
    if water:
        wf = [
            b.face(2, 24, 0, (256, 512, 0, 256), tex("water"), flags=SURF_WARP | SURF_TRANS33),
            b.face(2, 24, 1, (256, 512, 0, 256), tex("water"), flags=SURF_WARP | SURF_TRANS33),
        ]
        air = b.leaf(0, 1, 2, (256, 0, 24), (512, 256, 128), faces=sorted(set(b_walls + wf) - set(fb["floor"])))
        wet = b.leaf(
            CONTENTS_WATER, 1, 2, (256, 0, 0), (512, 256, 24), faces=sorted(set(b_walls + wf) - set(fb["ceil"]))
        )
        wnode = b.node(2, 24, (256, 0, 0), (512, 256, 128), wf)
        b.nodes[wnode].children = [-(air + 1), -(wet + 1)]
        target = wnode
    else:
        target = -(b.leaf(0, 1, 2, (256, 0, 0), (512, 256, 128), faces=sorted(set(b_walls))) + 1)
    walls: list[Wall] = [
        (2, 0, True, fb["floor"]),
        (2, h, False, fb["ceil"]),
        (0, 512, False, fb["x1"]),
        (1, 0, True, fb["y0"]),
        (1, w, False, fb["y1"]),
    ]
    return _chain(b, walls, target, ((256, 0, 0), (512, 256, 128)))


def _door(b: Bsp, tex: Callable[[str], str], light: RGB, *, glass: bool) -> tuple[Vec, Vec, int, int]:
    """inline model *1: the door (glass: translucent faces), its own small tree (a solid leaf with the door's brush
    inside, an empty leaf outside, each node holding its plane's face, which is what a dynamic light marks); returns
    its bounds, its first node and its face count"""
    d0, d1 = (248, 96, 0), (264, 160, 96)
    door = []
    for axis in range(3):
        a_, b_ = [i for i in range(3) if i != axis]
        r = (d0[a_], d1[a_], d0[b_], d1[b_])
        if glass:
            door.append(b.face(axis, d0[axis], 1, r, tex("glass"), flags=SURF_TRANS33))
            door.append(b.face(axis, d1[axis], 0, r, tex("glass"), flags=SURF_TRANS33))
        else:
            door.append(b.face(axis, d0[axis], 1, r, tex("door"), light=light))
            door.append(b.face(axis, d1[axis], 0, r, tex("door"), light=light))
    outside = b.leaf(0, -1, 0, d0, d1, faces=[])
    solid = b.leaf(CONTENTS_SOLID, -1, 0, d0, d1, faces=[])
    b.leaf_brushes[solid] = [b.brush(d0, d1)]
    dn = [
        b.node(axis, d, d0, d1, [door[2 * axis + k]]) for axis in range(3) for k, d in enumerate((d0[axis], d1[axis]))
    ]
    for k, n in enumerate(dn):
        inner_front = k % 2 == 0
        nxt = dn[k + 1] if k + 1 < len(dn) else -(solid + 1)
        b.nodes[n].children = [nxt, -(outside + 1)] if inner_front else [-(outside + 1), nxt]
    return d0, d1, dn[0], len(door)


def two_rooms(
    texset: str = "gen",
    light: RGB = (170, 160, 150),
    styles_a: Styles = (0, 1, STYLE_NONE, STYLE_NONE),
    *,
    sky: bool = True,
    water: bool = True,
    window: bool = True,
    glass_door: bool = False,
    left: str = "wall",
    lit: bool = True,
    qbsp: bool = False,
    padding: int = 0,
    bspx: Sequence[tuple[bytes, bytes]] = (),
) -> bytes:
    """room A (x 0..256) and room B (x 256..512) in game units (x forward, y left, z up); texset names the textures
    (textures/<texset>/wall, floor, ceil, door, water, glass). left: what the shared wall is left of the doorway:
    "wall", "panes" (two translucent panes: a plain one, and one with the map author's baked-light flag) or "fences"
    (three alpha-tested fences: the first and the last one tile high, the middle one two tiles; the last one's
    texture has a transparent border). lit False: no lighting lump, the faces keep their styles and offset 0 (a map
    compiled without lighting). padding: that many models with no faces before the door, which is then inline model
    *(1 + padding). qbsp: the file in the QBSP map layout (Bsp.pack); bspx: a BSPX directory of these lumps
    (Bsp.pack)"""
    b = Bsp()

    def tex(n: str) -> str:
        return f"{texset}/{n}"

    # faces are grouped by the node they lie on (a node's faces are consecutive)
    # root: the shared wall x = 256 (room A side 1, room B side 0), with the doorway and the window cut out
    pieces = [(0, 256, 96, 128), (0, 16, 0, 96), (64, 96, 0, 96)]
    pieces += {"wall": [(160, 256, 0, 96)], "panes": [], "fences": [(160, 192, 64, 96), (224, 256, 64, 96)]}[left]
    pieces += [(16, 64, 0, 48)] if window else [(16, 64, 0, 96)]
    root_faces = []
    for r in pieces:
        root_faces.append(b.face(0, 256, 1, r, tex("wall"), light=light))
        root_faces.append(b.face(0, 256, 0, r, tex("wall"), light=light))
    pane = []
    if window:
        pane = [
            b.face(0, 256, 1, (16, 64, 48, 96), tex("glass"), flags=SURF_TRANS33),
            b.face(0, 256, 0, (16, 64, 48, 96), tex("glass"), flags=SURF_TRANS33),
        ]
        root_faces += pane
    # translucent panes: a plain one (y 160..208) and a baked-light one (y 208..256), both sides of each; fences: three
    # (y 160..192, 192..224, 224..256), the middle one tall enough to show the texture twice
    parts: list[tuple[int, int, int, str, int]] = []
    if left == "panes":
        parts = [(160, 208, 96, "glass", SURF_TRANS33), (208, 256, 96, "glass", SURF_TRANS33 | SURF_BAKED_LIGHT)]
    elif left == "fences":
        parts = [
            (160, 192, 64, "fence", SURF_ALPHA),
            (192, 224, 96, "fence", SURF_ALPHA),
            (224, 256, 64, "fenceb", SURF_ALPHA),
        ]
    for lo, hi, top, name, flags in parts:
        for side in (1, 0):
            root_faces.append(b.face(0, 256, side, (lo, hi, 0, top), tex(name), flags=flags))
    root = b.node(0, 256, (0, 0, 0), (512, 256, 128), root_faces)

    solid = b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (0, 0, 0), faces=[])
    if solid != 0:
        msg = "the solid leaf must be leaf 0"
        raise ValueError(msg)
    node_a = _room_a(b, tex, light, styles_a, [f for f in root_faces if b.faces[f][1] == 1] + pane)
    node_b = _room_b(b, tex, light, [f for f in root_faces if b.faces[f][1] == 0] + pane, sky=sky, water=water)
    b.nodes[root].children = [node_b, node_a]
    world_faces = len(b.faces)
    d0, d1, door_node, door_faces = _door(b, tex, light, glass=glass_door)
    # the floor under both rooms, in the world's solid leaf: what the engine's collision model stands things on
    b.leaf_brushes[solid] = [b.brush((0, 0, -16), (512, 256, 0))]
    b.models = [
        ((0, 0, 0), (512, 256, 128), (0, 0, 0), root, 0, world_faces),
        *[(d0, d1, (0, 0, 0), door_node, world_faces, 0)] * padding,
        (d0, d1, (0, 0, 0), door_node, world_faces, door_faces),
    ]
    # visibility: two clusters that see each other (rows of one byte, no zero runs)
    vis = struct.pack("<i", 2) + struct.pack("<4i", 20, 21, 22, 23) + bytes([3, 3, 3, 3])
    areas = [(0, 0), (1, 0), (1, 1)]
    portals = [(1, 2), (1, 1)]  # the doorway, for the collision code: the renderer reads leaf areas only
    ents = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n{\n"classname" "func_door"\n"model" "*1"\n}\n'
    if not lit:
        b.lighting.clear()
        b.faces = [(p, side, first, n, ti, st, min(0, lo)) for p, side, first, n, ti, st, lo in b.faces]
    return b.pack(ents, vis, areas, portals, qbsp=qbsp, bspx=bspx)
