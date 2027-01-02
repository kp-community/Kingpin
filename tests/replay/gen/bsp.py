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

import itertools
import math
import struct
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, replace

from gen.formats import RGB, Point, Vec

SURF_LIGHT, SURF_SKY, SURF_WARP, SURF_TRANS33, SURF_TRANS66 = 1, 4, 8, 0x10, 0x20
SURF_FLOWING, SURF_SPECULAR = 0x40, 0x400
SURF_ALPHA = 0x1000
SURF_REFLECT_WEAK, SURF_REFLECT_STRONG, SURF_REFLECT_FAKE = 0x4000, 0x8000, 0x10000000
SURF_BAKED_LIGHT = 0x10000  # the map author's flag: a translucent face keeps the light the map was compiled with
CONTENTS_SOLID, CONTENTS_WATER = 1, 32
STYLE_NONE = 255
ROOM_SIZE, ROOM_HEIGHT = 256, 128
BSPX_NAMELEN = 24  # the name of a BSPX directory entry, zero-padded

Styles = tuple[int, int, int, int]
FACE_LIGHT: RGB = (160, 160, 160)  # a face's baked light unless it is given another


def four_styles(styles: Sequence[int]) -> Styles:
    """a face's four light styles: those given, then none"""
    st = (*styles, *[STYLE_NONE] * (4 - len(styles)))
    return st[0], st[1], st[2], st[3]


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
        # a texinfo's next picture in its animation; a texinfo not listed here is not animated
        self.tex_next: dict[int, int] = {}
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

    def animate(self, names: Sequence[str]) -> None:
        """make the texture names[0] an animation of all of names in order, the last leading back to the first. Each
        texinfo of names[0] gets a texinfo for every later picture, with the same axes, flags, value and scale. An empty
        names does nothing."""
        if not names:
            return
        for (name, axis, flags, value, scale), first in list(self.tex_index.items()):
            if name == names[0]:
                chain = [first] + [self.tex(n, axis, flags, value, scale) for n in names[1:]]
                for k, ti in enumerate(chain):
                    self.tex_next[ti] = chain[(k + 1) % len(chain)]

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
        light: RGB = FACE_LIGHT,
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

    def shift(self, offset: Vec) -> None:
        """moves the whole map by offset: its vertices, planes and the bounds of its nodes, leaves and models. The
        texture axes stay, so an offset of whole multiples of 64 on each axis leaves every texture and lightmap as
        it was. Done last, before pack (plane() does not find a moved plane); a zero offset changes nothing"""
        if not any(offset):
            return

        def moved(v: Vec) -> Point:
            return (v[0] + offset[0], v[1] + offset[1], v[2] + offset[2])

        self.verts = [moved(v) for v in self.verts]
        self.planes = [(n, d + n[t] * offset[t], t) for n, d, t in self.planes]
        for node in self.nodes:
            node.mins, node.maxs = moved(node.mins), moved(node.maxs)
        self.leafs = [(c, cl, ar, moved(mn), moved(mx), ff, nf) for c, cl, ar, mn, mx, ff, nf in self.leafs]
        self.models = [(moved(mn), moved(mx), org, head, ff, nf) for mn, mx, org, head, ff, nf in self.models]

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
            struct.pack("<8fii32si", *s, 0, *t, 0, f, v, n.encode(), self.tex_next.get(k, -1))
            for k, (s, t, f, v, n) in enumerate(self.texinfo)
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


def wall_chain(b: Bsp, walls: Sequence[Wall], inside: int, box: tuple[Vec, Vec]) -> int:
    """a chain of nodes, one per wall (axis, dist, room_on_front, face numbers), each with the solid leaf 0 on its
    outside and the next node on its inside, the last one leading to inside (a node, or -(leaf + 1)); box: their
    bounds. Returns the first node"""
    nodes = [b.node(ax, d, box[0], box[1], fs) for ax, d, _, fs in walls]
    for k, (_, _, front, _) in enumerate(walls):
        nxt = nodes[k + 1] if k + 1 < len(nodes) else inside
        b.nodes[nodes[k]].children = [nxt, -1] if front else [-1, nxt]
    return nodes[0]


def grid_wall(
    b: Bsp,
    plane: tuple[int, float, int],
    cuts: tuple[Sequence[float], Sequence[float]],
    tex: str,
    middle: tuple[str, int, Styles],
) -> list[int]:
    """a wall made of the 3 x 3 rectangles between cuts (four values over each of the plane's two other axes), so that
    neighbours share whole edges (a T-junction leaves a crack of undrawn pixels); the middle one has its own texture,
    flags and styles. Returns the faces row by row, the middle one at index 4"""
    axis, dist, side = plane
    us, vs = cuts
    out = []
    for j in range(3):
        for i in range(3):
            rect = (us[i], us[i + 1], vs[j], vs[j + 1])
            name, flags, styles = middle if (i, j) == (1, 1) else (tex, 0, (0, 255, 255, 255))
            out.append(b.face(axis, dist, side, rect, name, flags=flags, styles=styles))
    return out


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
    return wall_chain(b, walls, -(leaf_a + 1), ((0, 0, 0), (256, 256, 128)))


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
    return wall_chain(b, walls, target, ((256, 0, 0), (512, 256, 128)))


# the door's kinds (two_rooms): the texture of its faces and their flags
DOOR_KINDS: dict[str, tuple[str, int]] = {
    "door": ("door", 0),
    "glass": ("glass", SURF_TRANS33),
    "fence": ("fenceb", SURF_ALPHA),
}


def _warp_panel(b: Bsp, tex: Callable[[str], str]) -> int:
    """a small warped water panel beside the door, 16 units in front of the shared wall and facing room A; no node of
    the door's tree holds it"""
    return b.face(0, 240, 1, (40, 64, 40, 72), tex("water"), flags=SURF_WARP)


def _door(
    b: Bsp, tex: Callable[[str], str], light: RGB, kind: str, warp: str, *, sky: int = 0
) -> tuple[Vec, Vec, int, int]:
    """inline model *1: the door, with the texture and flags of its kind (DOOR_KINDS); only the kind "door" takes the
    map's light. sky: the flags of its face towards -x, which is then a sky face (0: no sky face). It has its own small
    tree (box_tree). warp "first" or "last" adds a warped panel (_warp_panel) as the model's first or last face.
    Returns the door's bounds (the panel lies outside them), its first node and the model's face count"""
    d0, d1 = (248, 96, 0), (264, 160, 96)
    name, flags = DOOR_KINDS[kind]
    face_light = light if kind == "door" else FACE_LIGHT
    first_face = len(b.faces)
    if warp == "first":
        _warp_panel(b, tex)
    door = []
    for axis in range(3):
        a_, b_ = [i for i in range(3) if i != axis]
        r = (d0[a_], d1[a_], d0[b_], d1[b_])
        if sky and axis == 0:
            door.append(b.face(axis, d0[axis], 1, r, tex("sky"), flags=sky))
        else:
            door.append(b.face(axis, d0[axis], 1, r, tex(name), flags=flags, light=face_light))
        door.append(b.face(axis, d1[axis], 0, r, tex(name), flags=flags, light=face_light))
    first_node = box_tree(b, d0, d1, door)
    if warp == "last":
        _warp_panel(b, tex)
    return d0, d1, first_node, len(b.faces) - first_face


def box_tree(b: Bsp, mins: Vec, maxs: Vec, faces: Sequence[int]) -> int:
    """the tree of an inline model that is a box from mins to maxs: a solid leaf with the box's brush inside, an empty
    leaf outside, and one node for each of the caller's six faces (in the order -x, +x, -y, +y, -z, +z). A dynamic
    light marks the face its node holds. Returns the first node"""
    outside = b.leaf(0, -1, 0, mins, maxs, faces=[])
    solid = b.leaf(CONTENTS_SOLID, -1, 0, mins, maxs, faces=[])
    b.leaf_brushes[solid] = [b.brush(mins, maxs)]
    nodes = [
        b.node(axis, d, mins, maxs, [faces[2 * axis + k]])
        for axis in range(3)
        for k, d in enumerate((mins[axis], maxs[axis]))
    ]
    for k, n in enumerate(nodes):
        inner_front = k % 2 == 0
        nxt = nodes[k + 1] if k + 1 < len(nodes) else -(solid + 1)
        b.nodes[n].children = [nxt, -(outside + 1)] if inner_front else [-(outside + 1), nxt]
    return nodes[0]


DOOR_BOX: tuple[Vec, Vec] = ((248, 96, 0), (264, 160, 96))  # the door's bounds (_door)
ROOMS_BOX: tuple[Vec, Vec] = ((0, 0, 0), (512, 256, 128))  # both rooms
FAR_OFFSET: Vec = (24576, -16384, 4096)  # the two rooms moved far from the origin (gen_far), within 16-bit bounds


def far(p: Vec) -> Point:
    """a point of the two rooms as it is in gen_far and gen_far_refl, which have them moved by FAR_OFFSET"""
    return (p[0] + FAR_OFFSET[0], p[1] + FAR_OFFSET[1], p[2] + FAR_OFFSET[2])


def _check_triggers(triggers: Sequence[tuple[Vec, Vec]]) -> None:
    """refuse a trigger box that is empty, outside the rooms, or overlapping the door in x and y"""
    for lo, hi in triggers:
        if any(not r0 <= a < c <= r1 for a, c, r0, r1 in zip(lo, hi, *ROOMS_BOX, strict=True)):
            msg = f"trigger {lo} {hi} is empty or outside the rooms"
            raise ValueError(msg)
        if all(a < d1 and d0 < c for a, c, d0, d1 in list(zip(lo, hi, *DOOR_BOX, strict=True))[:2]):
            msg = f"trigger {lo} {hi} overlaps the door"
            raise ValueError(msg)


def _trigger_models(
    b: Bsp, triggers: Sequence[tuple[Vec, Vec]], world_faces: int
) -> list[tuple[Vec, Vec, Vec, int, int, int]]:
    """the model records of the triggers, each with a head node of its own whose two sides are one empty leaf, so
    nothing in it is solid"""
    models: list[tuple[Vec, Vec, Vec, int, int, int]] = []
    for lo, hi in triggers:
        empty = b.leaf(0, -1, 0, lo, hi, faces=[])
        n = b.node(0, lo[0], lo, hi, [])
        b.nodes[n].children = [-(empty + 1), -(empty + 1)]
        models.append((lo, hi, (0, 0, 0), n, world_faces, 0))
    return models


def _entities(padding: int, brush_entity: int) -> str:
    """the entity string of the two rooms: the world, the door (inline model *1, or the last of the padding, when there
    is a second brush entity), and with brush_entity a gen_brush, which the test game spawns, on that model, 120 units
    back from the doorway"""
    door = 1 + padding if brush_entity else 1
    ents = f'{{\n"classname" "worldspawn"\n"sky" "gen"\n}}\n{{\n"classname" "func_door"\n"model" "*{door}"\n}}\n'
    if brush_entity:
        ents += f'{{\n"classname" "gen_brush"\n"model" "*{brush_entity}"\n"origin" "-120 0 0"\n}}\n'
    return ents


def two_rooms(
    texset: str = "gen",
    light: RGB = (170, 160, 150),
    styles_a: Styles = (0, 1, STYLE_NONE, STYLE_NONE),
    *,
    sky: bool = True,
    water: bool = True,
    window: bool = True,
    door: str = "door",
    door_warp: str = "",
    animated: Sequence[str] = (),
    left: str = "wall",
    lit: bool = True,
    qbsp: bool = False,
    padding: int = 0,
    brush_entity: int = 0,
    triggers: Sequence[tuple[Vec, Vec]] = (),
    entities: str = "",
    bspx: Sequence[tuple[bytes, bytes]] = (),
    reflect: bool = False,
    offset: Vec = (0, 0, 0),
) -> bytes:
    """room A (x 0..256) and room B (x 256..512) in game units (x forward, y left, z up); texset names the textures
    (textures/<texset>/wall, floor, ceil, door, water, glass). door: the door's kind (DOOR_KINDS: a door, glass, or a
    fence with a transparent border). door_warp "first" or "last": the door has a warped panel beside it as its first or
    its last face (_door). animated: texture names; faces with the first one animate through them all in order
    (Bsp.animate). left: what the shared wall is left of the doorway: "wall", "panes" (two translucent panes: a plain
    one, and one with the map author's baked-light flag) or "fences" (three alpha-tested fences: the first and the last
    one tile high, the middle one two tiles; the last one's texture has a transparent border). lit False: no
    lighting lump, the faces keep their styles and offset 0 (a map compiled without lighting). padding: that many models
    with no faces before the door, which is then inline model *(1 + padding). brush_entity: the number of a padding
    model that has the door's faces too, as a second brush entity beside the door (_entities). triggers: boxes (mins,
    maxs) inside the rooms and clear of the door, each an inline model with no faces after the door, so the door stays
    *(1 + padding) and the triggers are the next models, *2, *3, ... without padding; the head node of each leads to an
    empty leaf only (nothing solid: only the bounds count); entities: text appended to the entity lump, where the
    caller's entities name those models ("model" "*2"). qbsp: the file in the QBSP map layout (Bsp.pack); bspx: a BSPX
    directory of these lumps (Bsp.pack). reflect: the shared wall's faces on room A's side and the window's pane reflect
    the sky (SURF_REFLECT_STRONG). offset: the whole map moved by it (Bsp.shift: whole multiples of 64)"""
    _check_triggers(triggers)
    b = Bsp()

    def tex(n: str) -> str:
        return f"{texset}/{n}"

    # faces are grouped by the node they lie on (a node's faces are consecutive)
    # root: the shared wall x = 256 (room A side 1, room B side 0), with the doorway and the window cut out
    pieces = [(0, 256, 96, 128), (0, 16, 0, 96), (64, 96, 0, 96)]
    pieces += {"wall": [(160, 256, 0, 96)], "panes": [], "fences": [(160, 192, 64, 96), (224, 256, 64, 96)]}[left]
    pieces += [(16, 64, 0, 48)] if window else [(16, 64, 0, 96)]
    root_faces = []
    mirror = SURF_REFLECT_STRONG if reflect else 0
    for r in pieces:
        root_faces.append(b.face(0, 256, 1, r, tex("wall"), flags=mirror, light=light))
        root_faces.append(b.face(0, 256, 0, r, tex("wall"), light=light))
    pane = []
    if window:
        pane = [
            b.face(0, 256, 1, (16, 64, 48, 96), tex("glass"), flags=SURF_TRANS33 | mirror),
            b.face(0, 256, 0, (16, 64, 48, 96), tex("glass"), flags=SURF_TRANS33 | mirror),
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
    d0, d1, door_node, door_faces = _door(b, tex, light, door, door_warp)
    b.animate([tex(n) for n in animated])
    trigger_models = _trigger_models(b, triggers, world_faces)
    # the floor under both rooms, in the world's solid leaf: what the engine's collision model stands things on
    b.leaf_brushes[solid] = [b.brush((0, 0, -16), (512, 256, 0))]
    b.models = [
        ((0, 0, 0), (512, 256, 128), (0, 0, 0), root, 0, world_faces),
        *[
            (d0, d1, (0, 0, 0), door_node, world_faces, door_faces if k == brush_entity else 0)
            for k in range(1, padding + 1)
        ],
        (d0, d1, (0, 0, 0), door_node, world_faces, door_faces),
        *trigger_models,
    ]
    # visibility: two clusters that see each other (rows of one byte, no zero runs)
    vis = struct.pack("<i", 2) + struct.pack("<4i", 20, 21, 22, 23) + bytes([3, 3, 3, 3])
    areas = [(0, 0), (1, 0), (1, 1)]
    portals = [(1, 2), (1, 1)]  # the doorway, for the collision code: the renderer reads leaf areas only
    ents = _entities(padding, brush_entity) + entities
    if not lit:
        b.lighting.clear()
        b.faces = [(p, side, first, n, ti, st, min(0, lo)) for p, side, first, n, ti, st, lo in b.faces]
    b.shift(offset)
    return b.pack(ents, vis, areas, portals, qbsp=qbsp, bspx=bspx)


# ---- maps at the limits the QBSP layout lifts: a deep node tree, many areas, faces of many edges ----

NO_LIGHT: Styles = (STYLE_NONE, STYLE_NONE, STYLE_NONE, STYLE_NONE)  # a face with no lightmap
LIT: Styles = (0, STYLE_NONE, STYLE_NONE, STYLE_NONE)  # a face with one lightmap, of style 0
WORLD_EXTENT = 4096  # a map's coordinates stay within this many units of the origin (the game's movement holds no more)
ONE_CLUSTER = struct.pack("<3i", 1, 12, 13) + bytes([1, 1])  # visibility: one cluster, which sees and hears itself
START = '{\n"classname" "info_player_start"\n"origin" "64 128 24"\n}\n'


def start_at(origin: Vec) -> str:
    """a player start entity at origin (START is the one at 64 128 24)"""
    return '{\n"classname" "info_player_start"\n"origin" "' + " ".join(f"{v:g}" for v in origin) + '"\n}\n'


# each wall of a box room: the axis it lies across, and whether the room is on its front
ROOM_WALLS = {
    "floor": (2, True),
    "ceil": (2, False),
    "x0": (0, True),
    "x1": (0, False),
    "y0": (1, True),
    "y1": (1, False),
}


def _box_faces(
    b: Bsp, x0: float, x1: float, *, ends: tuple[bool, bool], styles: Styles, floor_ceil: bool = True
) -> dict[str, list[int]]:
    """the faces of a room from x0 to x1 (ROOM_SIZE wide in y, ROOM_HEIGHT high), one face a wall: the floor and the
    ceiling (unless floor_ceil is False), the walls at y 0 and ROOM_SIZE, and the end walls at x0 and x1 that `ends`
    asks for; the gen textures"""
    w, h = ROOM_SIZE, ROOM_HEIGHT
    fa: dict[str, list[int]] = {}
    if floor_ceil:
        fa["floor"] = [b.face(2, 0, 0, (x0, x1, 0, w), "gen/floor", styles=styles)]
        fa["ceil"] = [b.face(2, h, 1, (x0, x1, 0, w), "gen/ceil", styles=styles)]
    if ends[0]:
        fa["x0"] = [b.face(0, x0, 0, (0, w, 0, h), "gen/wall", styles=styles)]
    if ends[1]:
        fa["x1"] = [b.face(0, x1, 1, (0, w, 0, h), "gen/wall", styles=styles)]
    fa["y0"] = [b.face(1, 0, 0, (x0, x1, 0, h), "gen/wall", styles=styles)]
    fa["y1"] = [b.face(1, w, 1, (x0, x1, 0, h), "gen/wall", styles=styles)]
    return fa


def _box_chain(b: Bsp, fa: dict[str, list[int]], x0: float, x1: float, target: int) -> int:
    """the chain of nodes of a room's walls (_box_faces), each holding its wall's face, down to target (a node, or
    -(leaf + 1)); returns its first node"""
    dist = {"floor": 0, "ceil": ROOM_HEIGHT, "x0": x0, "x1": x1, "y0": 0, "y1": ROOM_SIZE}
    walls: list[Wall] = [(ROOM_WALLS[n][0], dist[n], ROOM_WALLS[n][1], fs) for n, fs in fa.items()]
    return wall_chain(b, walls, target, ((x0, 0, 0), (x1, ROOM_SIZE, ROOM_HEIGHT)))


def _new_map(x1: float) -> Bsp:
    """a map over x 0..x1 with its solid leaf 0, which the walls' chains end in, holding the floor's brush (made first,
    so that its planes have numbers a 16-bit brush side holds)"""
    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (0, 0, 0), faces=[])
    b.leaf_brushes[0] = [b.brush((0, 0, -16), (x1, ROOM_SIZE, 0))]
    return b


def _world(
    b: Bsp,
    root: int,
    x1: float,
    areas: Sequence[tuple[int, int]],
    portals: Sequence[tuple[int, int]] = (),
    *,
    sky: bool = False,
    qbsp: bool = False,
    bspx: Sequence[tuple[bytes, bytes]] = (),
    start: str = START,
) -> bytes:
    """the file of a map (_new_map) whose world is the tree from root over x 0..x1, with one cluster and the player
    start `start` (START: in the first room); sky: the worldspawn names the gen sky; bspx: the lumps of its BSPX
    directory"""
    b.models = [((0, 0, 0), (x1, ROOM_SIZE, ROOM_HEIGHT), (0, 0, 0), root, 0, len(b.faces))]
    world = '{\n"classname" "worldspawn"\n' + ('"sky" "gen"\n' if sky else "") + "}\n"
    return b.pack(world + start, ONE_CLUSTER, areas, portals, qbsp=qbsp, bspx=bspx)


def room_map() -> Bsp:
    """a map of one gen_rooms-sized room (_new_map), to add its walls' faces to and then make into a file (one_room)"""
    return _new_map(ROOM_SIZE)


def one_room(
    b: Bsp,
    fa: dict[str, list[int]],
    *,
    sky: bool = False,
    qbsp: bool = False,
    bspx: Sequence[tuple[bytes, bytes]] = (),
) -> bytes:
    """the file of a room_map() whose faces fa are its walls' by ROOM_WALLS name: one leaf holding them in cluster 0 and
    area 1, and the walls' chain of nodes down to it; sky, qbsp and bspx as _world()"""
    room = sorted(f for fs in fa.values() for f in fs)
    leaf = b.leaf(0, 0, 1, (0, 0, 0), (ROOM_SIZE, ROOM_SIZE, ROOM_HEIGHT), faces=room)
    root = _box_chain(b, fa, 0, ROOM_SIZE, -(leaf + 1))
    return _world(b, root, ROOM_SIZE, [(0, 0), (0, 0)], sky=sky, qbsp=qbsp, bspx=bspx)


def deep_chain(depth: int, *, qbsp: bool = False) -> bytes:
    """a gen_rooms-sized room whose inside is cut along x by `depth` parallel planes at distinct positions: node i has
    plane i, its back child a leaf (an empty slab) and its front child node i + 1, the last node's front child the last
    slab, so the tree is as deep as it has nodes, plus the room's six walls above them. Every slab is in cluster 0 and
    area 1 and shares one leaf-face range, the room's faces (16-bit leaf-face fields hold); no brushes in the slabs.
    qbsp: the QBSP map layout"""
    b = _new_map(ROOM_SIZE)
    fa = _box_faces(b, 0, ROOM_SIZE, ends=(True, True), styles=LIT)
    room = sorted(f for fs in fa.values() for f in fs)
    first = len(b.leaffaces)
    b.leaffaces += room
    # the walls' chain first, so that its first node is node 0, the root; it ends in the first cut, or in the one slab
    root = _box_chain(b, fa, 0, ROOM_SIZE, len(fa) if depth else -2)
    cuts = [ROOM_SIZE * (i + 1) / (depth + 1) for i in range(depth)]
    box = (ROOM_SIZE, ROOM_SIZE, ROOM_HEIGHT)
    nodes = [b.node(0, x, (math.floor(cuts[i - 1]) if i else 0, 0, 0), box, []) for i, x in enumerate(cuts)]
    edges = [0.0, *cuts, float(ROOM_SIZE)]
    for i in range(depth + 1):
        lo, hi = (math.floor(edges[i]), 0, 0), (math.ceil(edges[i + 1]), ROOM_SIZE, ROOM_HEIGHT)
        b.leafs.append((0, 0, 1, lo, hi, first, len(room)))
    for i, n in enumerate(nodes):  # slab i is leaf 1 + i
        front = nodes[i + 1] if i + 1 < depth else -(1 + depth + 1)
        b.nodes[n].children = [front, -(1 + i + 1)]
    return _world(b, root, ROOM_SIZE, [(0, 0), (0, 0)], qbsp=qbsp)


def many_areas(count: int, *, qbsp: bool = False) -> bytes:
    """`count` rooms in a row along x, room k in area k + 1, each as wide and high as gen_rooms' and as long as fits
    the row within WORLD_EXTENT units (ROOM_SIZE at most); each next pair is joined by a doorway in their shared wall
    (y 96..160, z 0..96) with area portal k + 1 (closed unless a case opens it); the player start at START's x 64, in
    the room that spans it (the first one only when the rooms are longer than 64 units; on gen_areas, whose rooms are
    one unit long, room 64, area 65). No lighting (the faces have no lightmap). The walls split the rooms as a balanced
    tree. qbsp: the QBSP map layout"""
    if not 0 < count <= WORLD_EXTENT:
        msg = f"{count} rooms do not fit a row of {WORLD_EXTENT} units"
        raise ValueError(msg)
    step = min(ROOM_SIZE, WORLD_EXTENT // count)
    b = _new_map(step * count)
    pieces = [(0, 96, 0, ROOM_HEIGHT), (160, ROOM_SIZE, 0, ROOM_HEIGHT), (96, 160, 96, ROOM_HEIGHT)]
    shared = {
        k: {side: [b.face(0, step * k, side, r, "gen/wall", styles=NO_LIGHT) for r in pieces] for side in (1, 0)}
        for k in range(1, count)
    }

    def build(lo: int, hi: int) -> int:
        """the tree of rooms lo..hi - 1: a node or -(leaf + 1)"""
        x0, x1 = step * lo, step * hi
        if hi - lo == 1:
            fa = _box_faces(b, x0, x1, ends=(lo == 0, hi == count), styles=NO_LIGHT)
            seen = [f for fs in fa.values() for f in fs] + shared.get(lo, {}).get(0, []) + shared.get(hi, {}).get(1, [])
            leaf = b.leaf(0, 0, lo + 1, (x0, 0, 0), (x1, ROOM_SIZE, ROOM_HEIGHT), faces=sorted(seen))
            return _box_chain(b, fa, x0, x1, -(leaf + 1))
        mid = (lo + hi) // 2
        node = b.node(0, step * mid, (x0, 0, 0), (x1, ROOM_SIZE, ROOM_HEIGHT), shared[mid][1] + shared[mid][0])
        b.nodes[node].children = [build(mid, hi), build(lo, mid)]
        return node

    root = build(0, count)
    areas: list[tuple[int, int]] = [(0, 0)]
    portals: list[tuple[int, int]] = []
    for k in range(count):
        links = ([(k, k)] if k else []) + ([(k + 1, k + 2)] if k + 1 < count else [])
        areas.append((len(links), len(portals)))
        portals += links
    return _world(b, root, step * count, areas, portals, qbsp=qbsp)


def lightmap_room(columns: int, *, rows: int, qbsp: bool = False) -> bytes:
    """a gen_rooms-sized room of walls with no lighting whose floor is lit, its lightmap `columns` luxels wide and
    `rows` high (the floor's texture axes are scaled to give it): the one face of the map with a lightmap of that
    size, as the original game's renderer sees it. qbsp: the QBSP map layout"""
    b = room_map()
    side = float(ROOM_SIZE)
    scale = (16 * (columns - 1) / side, 16 * (rows - 1) / side)
    corners: list[Point] = [(0.0, 0.0, 0.0), (side, 0.0, 0.0), (side, side, 0.0), (0.0, side, 0.0)]
    lightofs = len(b.lighting)
    b.lighting += bytes((160, 160, 160)) * (columns * rows)
    fa = {
        "floor": [b.polygon(2, 0, 0, corners, ti=b.tex("gen/floor", 2, scale=scale), styles=LIT, lightofs=lightofs)],
        "ceil": [b.face(2, ROOM_HEIGHT, 1, (0, ROOM_SIZE, 0, ROOM_SIZE), "gen/ceil", styles=NO_LIGHT)],
    }
    fa |= _box_faces(b, 0, ROOM_SIZE, ends=(True, True), styles=NO_LIGHT, floor_ceil=False)
    return one_room(b, fa, qbsp=qbsp)


def polygon_room(edges: int, *, qbsp: bool = False) -> bytes:
    """a gen_rooms-sized room whose ceiling is one sky face and whose floor is one warped (SURF_WARP) face, each a
    regular polygon of `edges` edges inside the room's square; the four walls are lit as gen_rooms' are. qbsp: the QBSP
    map layout"""
    b = room_map()
    r = ROOM_SIZE / 2
    turns = [2 * math.pi * i / edges for i in range(edges)]
    ring = [(r + r * math.cos(a), r + r * math.sin(a)) for a in turns]
    floor = [(x, y, 0.0) for x, y in ring]
    ceil = [(x, y, float(ROOM_HEIGHT)) for x, y in ring]
    fa = {
        "floor": [b.polygon(2, 0, 0, floor, ti=b.tex("gen/water", 2, SURF_WARP), styles=NO_LIGHT, lightofs=-1)],
        "ceil": [b.polygon(2, ROOM_HEIGHT, 1, ceil, ti=b.tex("gen/sky", 2, SURF_SKY), styles=NO_LIGHT, lightofs=-1)],
    }
    fa |= _box_faces(b, 0, ROOM_SIZE, ends=(True, True), styles=LIT, floor_ceil=False)
    return one_room(b, fa, sky=True, qbsp=qbsp)


def sky_door_room(*, translucent: bool = False, qbsp: bool = False) -> bytes:
    """a gen_rooms-sized room with the door of two_rooms (inline model *1) against its x = 256 wall, the door's face
    towards the room sky (_door sky); the x = 0 wall is the map's first lit face, so its lightmap is at the corner of
    the first lightmap page and a dynamic light on it is rebuilt into the corner of the dynamic page. translucent: the
    sky face is SURF_TRANS33 too (drawn in the alpha pass). qbsp: the QBSP map layout"""
    b = room_map()
    fa = {"x0": [b.face(0, 0, 0, (0, ROOM_SIZE, 0, ROOM_HEIGHT), "gen/wall", styles=LIT)]}
    fa |= _box_faces(b, 0, ROOM_SIZE, ends=(False, True), styles=LIT)
    room = sorted(f for fs in fa.values() for f in fs)
    leaf = b.leaf(0, 0, 1, (0, 0, 0), (ROOM_SIZE, ROOM_SIZE, ROOM_HEIGHT), faces=room)
    root = _box_chain(b, fa, 0, ROOM_SIZE, -(leaf + 1))
    world_faces = len(b.faces)
    d0, d1, door_node, door_faces = _door(
        b, lambda n: f"gen/{n}", (160, 160, 160), "door", "", sky=SURF_SKY | (SURF_TRANS33 if translucent else 0)
    )
    b.models = [
        ((0, 0, 0), (ROOM_SIZE, ROOM_SIZE, ROOM_HEIGHT), (0, 0, 0), root, 0, world_faces),
        (d0, d1, (0, 0, 0), door_node, world_faces, door_faces),
    ]
    ents = '{\n"classname" "worldspawn"\n}\n{\n"classname" "func_door"\n"model" "*1"\n}\n' + START
    return b.pack(ents, ONE_CLUSTER, [(0, 0), (0, 0)], [], qbsp=qbsp)


def far_water_room(x0: int, *, qbsp: bool = True) -> bytes:
    """a gen_rooms-sized room from x = x0 whose floor is one warped (SURF_WARP) face; the walls and the ceiling are lit
    as gen_rooms' are, and the player start is in the room, 64 units from its x0 end. With x0 past 16,384, the warped
    face lies past the original game's maps. qbsp: the QBSP map layout"""
    x1 = x0 + ROOM_SIZE
    b = _new_map(x1)
    fa = {
        "floor": [b.face(2, 0, 0, (x0, x1, 0, ROOM_SIZE), "gen/water", flags=SURF_WARP)],
        "ceil": [b.face(2, ROOM_HEIGHT, 1, (x0, x1, 0, ROOM_SIZE), "gen/ceil", styles=LIT)],
    }
    fa |= _box_faces(b, x0, x1, ends=(True, True), styles=LIT, floor_ceil=False)
    room = sorted(f for fs in fa.values() for f in fs)
    leaf = b.leaf(0, 0, 1, (x0, 0, 0), (x1, ROOM_SIZE, ROOM_HEIGHT), faces=room)
    root = _box_chain(b, fa, x0, x1, -(leaf + 1))
    return _world(b, root, x1, [(0, 0), (0, 0)], qbsp=qbsp, start=start_at((x0 + 64, 128, 24)))


# ---- a map larger than the classic movement's range ----

WIDE_HEIGHT = 256  # the corridor's height
PILLAR_STEP, PILLAR_SIZE = 2048, 32  # the corridor's pillars: one every PILLAR_STEP units, PILLAR_SIZE square


def wide_corridor(half_length: int, *, qbsp: bool = True) -> bytes:
    """a corridor along x from -half_length to half_length, ROOM_SIZE wide (y 0..ROOM_SIZE) and WIDE_HEIGHT high, under
    a sky ceiling, with an end wall at each end and a pillar against its y = 0 wall every PILLAR_STEP units (at x = k *
    PILLAR_STEP), PILLAR_SIZE square and floor to ceiling. The corridor is cut halfway between the pillars into
    stretches, one for each pillar, so that no face is much longer than PILLAR_STEP; each stretch's empty space is three
    leaves around its pillar, and every solid is one brush in the solid leaf. One cluster; the player start at START.
    qbsp: the QBSP map layout, which a map past the IBSP layout's 16-bit bounds needs"""
    length, w, h, half = half_length, ROOM_SIZE, WIDE_HEIGHT, PILLAR_SIZE // 2
    if length < PILLAR_STEP // 2:
        msg = f"a corridor of half length {length} has no room for its pillar"
        raise ValueError(msg)
    n = (length - PILLAR_STEP // 2) // PILLAR_STEP
    centres = [k * PILLAR_STEP for k in range(-n, n + 1)]
    spans = [
        (-length if k == -n else (2 * k - 1) * PILLAR_STEP // 2, length if k == n else (2 * k + 1) * PILLAR_STEP // 2)
        for k in range(-n, n + 1)
    ]
    last = len(centres) - 1

    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, (-length, 0, 0), (length, w, h), faces=[])
    solids: list[tuple[Vec, Vec]] = [
        ((-length, 0, -16), (length, w, 0)),
        ((-length, 0, h), (length, w, h + 16)),
        ((-length, -16, 0), (length, 0, h)),
        ((-length, w, 0), (length, w + 16, h)),
        ((-length - 16, 0, 0), (-length, w, h)),
        ((length, 0, 0), (length + 16, w, h)),
    ]
    solids += [((c - half, 0, 0), (c + half, PILLAR_SIZE, h)) for c in centres]
    b.leaf_brushes[0] = [b.brush(mn, mx) for mn, mx in solids]

    floor = [b.face(2, 0, 0, (x0, x1, 0, w), "gen/floor", styles=LIT) for x0, x1 in spans]
    ceil = [b.face(2, h, 1, (x0, x1, 0, w), "gen/sky", flags=SURF_SKY) for x0, x1 in spans]
    wall0 = [b.face(1, 0, 0, (x0, x1, 0, h), "gen/wall", styles=LIT) for x0, x1 in spans]
    wall1 = [b.face(1, w, 1, (x0, x1, 0, h), "gen/wall", styles=LIT) for x0, x1 in spans]
    end0 = b.face(0, -length, 0, (0, w, 0, h), "gen/wall", styles=LIT)
    end1 = b.face(0, length, 1, (0, w, 0, h), "gen/wall", styles=LIT)
    pillars = [
        (
            b.face(1, PILLAR_SIZE, 0, (c - half, c + half, 0, h), "gen/door", styles=LIT),
            b.face(0, c + half, 0, (0, PILLAR_SIZE, 0, h), "gen/door", styles=LIT),
            b.face(0, c - half, 1, (0, PILLAR_SIZE, 0, h), "gen/door", styles=LIT),
        )
        for c in centres
    ]

    # the corridor's walls first, so that the root is node 0; the last one leads to the stretches
    box = ((-length, 0, 0), (length, w, h))
    walls: list[Wall] = [(2, 0, True, floor), (2, h, False, ceil), (1, 0, True, wall0), (1, w, False, wall1)]
    walls += [(0, -length, True, [end0]), (0, length, False, [end1])]
    chain = [b.node(ax, d, box[0], box[1], fs) for ax, d, _, fs in walls]
    for k in range(len(chain) - 1):
        b.nodes[chain[k]].children = [chain[k + 1], -1] if walls[k][2] else [-1, chain[k + 1]]

    def stretch(k: int) -> int:
        """stretch k: the nodes of its pillar's three faces, and the leaves on the open side of each"""
        (x0, x1), c, (fy, fxp, fxm) = spans[k], centres[k], pillars[k]
        seen = [floor[k], ceil[k], wall0[k], wall1[k], fy, fxp, fxm]
        seen += ([end0] if k == 0 else []) + ([end1] if k == last else [])
        open_y = b.leaf(0, 0, 1, (x0, PILLAR_SIZE, 0), (x1, w, h), faces=sorted(seen))
        open_x1 = b.leaf(0, 0, 1, (c + half, 0, 0), (x1, PILLAR_SIZE, h), faces=sorted(seen))
        open_x0 = b.leaf(0, 0, 1, (x0, 0, 0), (c - half, PILLAR_SIZE, h), faces=sorted(seen))
        ny = b.node(1, PILLAR_SIZE, (x0, 0, 0), (x1, w, h), [fy])
        nx1 = b.node(0, c + half, (x0, 0, 0), (x1, PILLAR_SIZE, h), [fxp])
        nx0 = b.node(0, c - half, (x0, 0, 0), (c + half, PILLAR_SIZE, h), [fxm])
        b.nodes[ny].children = [-(open_y + 1), nx1]
        b.nodes[nx1].children = [-(open_x1 + 1), nx0]
        b.nodes[nx0].children = [-1, -(open_x0 + 1)]  # in front: the pillar
        return ny

    def build(lo: int, hi: int) -> int:
        """the tree of stretches lo..hi - 1, split along x at the stretches' ends"""
        if hi - lo == 1:
            return stretch(lo)
        mid = (lo + hi) // 2
        node = b.node(0, spans[mid][0], (spans[lo][0], 0, 0), (spans[hi - 1][1], w, h), [])
        b.nodes[node].children = [build(mid, hi), build(lo, mid)]
        return node

    b.nodes[chain[-1]].children = [-1, build(0, len(centres))]
    b.models = [((-length, 0, 0), (length, w, h), (0, 0, 0), chain[0], 0, len(b.faces))]
    world = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n'
    return b.pack(world + START, ONE_CLUSTER, [(0, 0), (0, 0)], (), qbsp=qbsp)


# ---- the maps of the sky and water scene (world_warp_sky): halls of axial plates ----


@dataclass(frozen=True)
class Plate:
    """a rectangle on the plane coordinate[axis] = dist, as Bsp.face takes it, for plate_map"""

    axis: int
    dist: float
    side: int
    rect: tuple[float, float, float, float]
    texture: str
    flags: int = 0
    styles: Styles = LIT


ModelRecord = tuple[Vec, Vec, Vec, int, int, int]  # an inline model's bounds, origin, head node, first face, face count
# a box model's faces in box_tree's order (-x, +x, -y, +y, -z, +z): each one's texture and flags
BoxFaces = Sequence[tuple[str, int]]
Box = tuple[Vec, Vec, BoxFaces]  # an inline box model: its bounds and its faces
PLATE_STEP = 256  # the side of the squares a lit wall is cut into, so that each lightmap stays small


def tiles(plate: Plate, step: int = PLATE_STEP) -> list[Plate]:
    """the plate cut into rectangles of at most `step` units a side, on whole coordinates, so that neighbours share
    whole edges"""
    u0, u1, v0, v1 = (int(v) for v in plate.rect)
    us, vs = [*range(u0, u1, step), u1], [*range(v0, v1, step), v1]
    return [replace(plate, rect=(a, b, c, d)) for a, b in itertools.pairwise(us) for c, d in itertools.pairwise(vs)]


def hall(mins: Vec, maxs: Vec, surfaces: Mapping[str, tuple[str, int]]) -> list[Plate]:
    """the six walls of a box room as plates facing in (ROOM_WALLS' names: floor, ceil, x0, x1, y0, y1), each with its
    (texture, flags); a lit wall is cut into squares, a sky or warped one is one face"""
    plates: list[Plate] = []
    for name, (axis, room_in_front) in ROOM_WALLS.items():
        u, v = [i for i in range(3) if i != axis]
        texture, flags = surfaces[name]
        dist = mins[axis] if room_in_front else maxs[axis]
        whole = Plate(axis, dist, 0 if room_in_front else 1, (mins[u], maxs[u], mins[v], maxs[v]), texture, flags)
        plates += [whole] if flags & (SURF_SKY | SURF_WARP) else tiles(whole)
    return plates


def _box_model(b: Bsp, mins: Vec, maxs: Vec, kinds: BoxFaces, light: RGB = FACE_LIGHT) -> ModelRecord:
    """an inline model that is the box from mins to maxs (box_tree) with the given faces, each with the baked light;
    returns its model record"""
    first = len(b.faces)
    faces = []
    for axis in range(3):
        u, v = [i for i in range(3) if i != axis]
        rect = (mins[u], maxs[u], mins[v], maxs[v])
        for k, dist in enumerate((mins[axis], maxs[axis])):
            texture, flags = kinds[2 * axis + k]
            faces.append(b.face(axis, dist, 1 - k, rect, texture, flags=flags, light=light))
    return mins, maxs, (0, 0, 0), box_tree(b, mins, maxs, faces), first, len(b.faces) - first


def plate_map(
    mins: Vec,
    maxs: Vec,
    plates: Sequence[Plate],
    *,
    boxes: Sequence[Box] = (),
    offset: Vec = (0, 0, 0),
    light: RGB = FACE_LIGHT,
    start: Vec | None = None,
    qbsp: bool = False,
) -> bytes:
    """a map of one room from mins to maxs, in one cluster, whose faces are the plates: a plate on a wall's plane is
    that wall's, any other lies free in the room and has a node of its own, the nodes in rising order of their planes.
    boxes: inline models *1, *2, ... (box_tree), each a func_wall; offset: the map moved by it (Bsp.shift); light:
    every face's baked light; start: the player start's origin (None: START's); qbsp: the QBSP map layout"""
    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, mins, mins, faces=[])
    b.leaf_brushes[0] = [b.brush((mins[0], mins[1], mins[2] - 16), (maxs[0], maxs[1], mins[2]))]
    groups: dict[tuple[int, float], list[int]] = {}
    for p in sorted(plates, key=lambda p: (p.axis, p.dist)):
        number = b.face(p.axis, p.dist, p.side, p.rect, p.texture, flags=p.flags, styles=p.styles, light=light)
        groups.setdefault((p.axis, p.dist), []).append(number)
    walls: list[Wall] = []
    for axis in range(3):
        walls.append((axis, mins[axis], True, groups.pop((axis, mins[axis]), [])))
        walls.append((axis, maxs[axis], False, groups.pop((axis, maxs[axis]), [])))
    every = sorted(f for fs in [*(w[3] for w in walls), *groups.values()] for f in fs)
    leaves = [b.leaf(0, 0, 1, mins, maxs, faces=every) for _ in range(len(groups) + 1)]
    # the walls' nodes come first (the world is walked from node 0); wall_chain makes one node for each wall
    first_free = len(b.nodes) + len(walls)
    root = wall_chain(b, walls, first_free if groups else -(leaves[0] + 1), (mins, maxs))
    free = [b.node(axis, dist, mins, maxs, fs) for (axis, dist), fs in groups.items()]
    for k, node in enumerate(free):
        after = free[k + 1] if k + 1 < len(free) else -(leaves[-1] + 1)
        b.nodes[node].children = [after, -(leaves[k] + 1)]
    world_faces = len(b.faces)
    models: list[ModelRecord] = [(mins, maxs, (0, 0, 0), root, 0, world_faces)]
    models += [_box_model(b, bmins, bmaxs, kinds, light) for bmins, bmaxs, kinds in boxes]
    b.models = models
    ents = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n'
    ents += "".join(f'{{\n"classname" "func_wall"\n"model" "*{k + 1}"\n}}\n' for k in range(len(boxes)))
    b.shift(offset)
    return b.pack(ents + (START if start is None else start_at(start)), ONE_CLUSTER, [(0, 0), (0, 0)], [], qbsp=qbsp)


WARPSKY_SLAB = 16  # the height of the brush entities' slabs in gen_warpsky and gen_warpsky_ovl


def _plain_hall(mins: Vec, maxs: Vec, floor: tuple[str, int] = ("gen/floor", 0)) -> list[Plate]:
    """the walls of a box room in the gen textures, the floor as given"""
    wall = ("gen/wall", 0)
    return hall(mins, maxs, {"floor": floor, "ceil": ("gen/ceil", 0), "x0": wall, "x1": wall, "y0": wall, "y1": wall})


def _square(at: tuple[float, float], size: float, height: float, texture: str, flags: int) -> Plate:
    """a horizontal square of side `size` centred at `at` (x, y), facing up, at z = height"""
    x, y = at
    return Plate(2, height, 0, (x - size / 2, x + size / 2, y - size / 2, y + size / 2), texture, flags)


def _slab(half: float, top: tuple[str, int]) -> Box:
    """a box model, a slab of WARPSKY_SLAB units high and 2 x half square about its origin, with the top as given and
    the door texture on its other faces"""
    return (-half, -half, 0), (half, half, WARPSKY_SLAB), [*[("gen/door", 0)] * 5, top]


def warpsky_hall(*, qbsp: bool = False) -> bytes:
    """gen_warpsky: a hall of four bays over one plain floor, each with its own water. Bay 1 (x, y 0..512): two pools,
    one whose texture's .props sets a flow speed and one whose .props sets a lighting colour. Bay 2 (x 512..1024,
    y 0..512): a floor of 256 x 256 that reflects the sky. Bay 3 (x 0..512, y 512..1024): three translucent faces
    stacked over one another, a trans33 one, one blended and one masked by their textures' .props. Bay 4 holds no
    face: the scene puts the two brush entities there, *1 and *2, slabs built about the origin whose top is a warped
    face (*2's trans33)"""
    mins, maxs = (0, 0, 0), (1024, 1024, 256)
    pool, rise = 96, 8  # a pool's side, and its height over the floor
    plates = _plain_hall(mins, maxs)
    plates += [
        _square((260, 164), pool, rise, "warpsky/flow", SURF_WARP),
        _square((260, 348), pool, rise, "warpsky/tint", SURF_WARP),
        _square((768, 256), 256, 4, "gen/water", SURF_WARP | SURF_REFLECT_STRONG),
        _square((288, 768), 128, 24, "gen/water", SURF_WARP | SURF_TRANS33),
        _square((320, 768), 128, 48, "warpsky/blend", SURF_WARP),
        _square((352, 768), 128, 72, "warpsky/mask", SURF_WARP | SURF_ALPHA),
    ]
    boxes = [_slab(48, ("gen/water", SURF_WARP)), _slab(48, ("gen/water", SURF_WARP | SURF_TRANS33))]
    return plate_map(mins, maxs, plates, boxes=boxes, qbsp=qbsp)


def warpsky_sky(*, qbsp: bool = False) -> bytes:
    """gen_warpsky_sky: a hall whose floor, ceiling and x = 1024 wall are each one large sky face, the other three
    walls plain, so that the eye sees the sky box straight up, straight down and across its edges and corners"""
    mins, maxs = (0, 0, -128), (1024, 1024, 384)
    sky, wall = ("gen/sky", SURF_SKY), ("gen/wall", 0)
    plates = hall(mins, maxs, {"floor": sky, "ceil": sky, "x0": wall, "x1": sky, "y0": wall, "y1": wall})
    return plate_map(mins, maxs, plates, qbsp=qbsp)


def warpsky_far(*, qbsp: bool = False) -> bytes:
    """gen_warpsky_far: a hall far from the origin (FAR_OFFSET) whose floor is one warped face of 8 x 8 pieces"""
    mins, maxs = (0, 0, 0), (512, 512, 160)
    plates = _plain_hall(mins, maxs, ("gen/water", SURF_WARP))
    return plate_map(mins, maxs, plates, offset=FAR_OFFSET, qbsp=qbsp)


def warpsky_all(*, qbsp: bool = False) -> bytes:
    """gen_warpsky_all: a room of 256 units whose six faces are all warped, and no other face"""
    mins, maxs = (0, 0, 0), (256, 256, 256)
    warp = ("gen/water", SURF_WARP)
    plates = hall(mins, maxs, dict.fromkeys(ROOM_WALLS, warp))
    return plate_map(mins, maxs, plates, qbsp=qbsp)


WARPSKY_OVERLAY_WATER = 96  # the height of the overlay's water piece in gen_warpsky_ovl and gen_warpsky_ovl2
WARPSKY_OVERLAY_UPPER = 144  # the height of the still water piece over the water in gen_warpsky_ovl2


def warpsky_overlay_room(*, qbsp: bool = False) -> bytes:
    """gen_warpsky_ovl and gen_warpsky_ovl2: a plain room with two brush entities, *1 a slab whose top is a trans66
    warped face and *2 one whose top is a plain warped face; the scenes put them about the overlay's water piece
    (z = WARPSKY_OVERLAY_WATER)"""
    mins, maxs = (0, 0, 0), (512, 512, 192)
    slabs = [_slab(72, ("warpsky/flow", SURF_WARP | SURF_TRANS66)), _slab(72, ("warpsky/flow", SURF_WARP))]
    return plate_map(mins, maxs, _plain_hall(mins, maxs), boxes=slabs, qbsp=qbsp)


def overlay_slope_room(*, qbsp: bool = False) -> bytes:
    """gen_ovl_slope: a plain room of 1024 x 512 for the two sloped water sheets of its overlay (gen/ovlslope.py), one
    in each half, and a brush entity (*1): a slab with a plain warped top face"""
    mins, maxs = (0, 0, 0), (1024, 512, 192)
    return plate_map(mins, maxs, _plain_hall(mins, maxs), boxes=[_slab(72, ("warpsky/flow", SURF_WARP))], qbsp=qbsp)


# ---- the map of the water reflection scene (world_water_reflect) ----

REFLWATER_OPAQUE, REFLWATER_TRANS = "gen/reflwater_opaque", "gen/reflwater_trans"  # their .props set a reflection
REFLWATER_BOX: Box = ((-24, -24, 0), (24, 24, 48), [("gen/door", 0)] * 6)  # gen_waterrefl's *1: an opaque box


def water_reflect_hall(*, qbsp: bool = False) -> bytes:
    """gen_waterrefl: a hall with two bays of water whose textures' .props make them reflect the sky: an opaque bay
    (y 40..296) 16 units over the floor, and a trans33 bay (y 360..616) 64 units over the floor with a face on its top
    and one on its underside. Each is 400 x 256 with its edges off the 64-unit grid, so the renderer cuts it into 7 x 5
    pieces of unequal size. Beside them, a plain pool that does not reflect. *1 is an opaque box (REFLWATER_BOX)"""
    mins, maxs = (0, 0, 0), (768, 768, 256)
    opaque, trans = (100, 500, 40, 296), (100, 500, 360, 616)
    plates = _plain_hall(mins, maxs)
    plates += [
        Plate(2, 16, 0, opaque, REFLWATER_OPAQUE, SURF_WARP),
        Plate(2, 64, 0, trans, REFLWATER_TRANS, SURF_WARP | SURF_TRANS33),
        Plate(2, 64, 1, trans, REFLWATER_TRANS, SURF_WARP | SURF_TRANS33),
        _square((620, 168), 96, 16, "gen/water", SURF_WARP),
    ]
    return plate_map(mins, maxs, plates, boxes=[REFLWATER_BOX], qbsp=qbsp)
