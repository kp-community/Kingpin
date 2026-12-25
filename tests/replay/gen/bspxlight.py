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
"""bspxlight.py: the BSPX lighting lumps a map compiler writes after a map's lumps (ref_gl/gl_bspx.h), encoded from
their layout: LIGHTGRID_OCTREE, the map's light at the points of a 3D grid. The one encoder of the lumps, for the
scenes' maps and the loader cases; maps() are the maps the light-grid scenes play on."""

import struct
from collections.abc import Callable, Sequence

from gen import bsp
from gen.formats import RGB

LGRID_NAME = b"LIGHTGRID_OCTREE"
LGRID_HEADER_SIZE = 41  # dist, size, mins, num_styles, root
OCCLUDED = 0x40000000  # a child (or the root) that is an occluded block
LEAF = 0x80000000  # a child (or the root) that is a leaf: the leaf's index with this bit
POINT_OCCLUDED = 0xFF
CHILDREN = 8

Int3 = tuple[int, int, int]
Vec3 = tuple[float, float, float]
Pair = tuple[int, int, int, int]  # a light style and its colour: style, r, g, b (0 to 255)
GridPoint = Sequence[Pair] | None  # None: occluded
GridNode = tuple[Int3, Sequence[int]]  # the division point (in grid points), the eight children
GridLeaf = tuple[Int3, Int3, Sequence[GridPoint]]  # mins, size (in grid points), the points: x fastest, then y, then z
PointAt = Callable[[int, int, int], GridPoint]  # a point's light by its place in the grid


def point_bytes(p: GridPoint) -> bytes:
    """a grid point: POINT_OCCLUDED, or its count of pairs and the pairs (any count: a case may write a bad one)"""
    if p is None:
        return bytes([POINT_OCCLUDED])
    return bytes([len(p)]) + b"".join(bytes(pair) for pair in p)


def lightgrid_octree(  # noqa: PLR0917 (the lump's fields, in its order)
    dist: Vec3,
    size: Int3,
    mins: Vec3,
    root: int,
    nodes: Sequence[GridNode],
    leafs: Sequence[GridLeaf],
    *,
    num_styles: int = 0,
    tail: bytes = b"",
) -> bytes:
    """a LIGHTGRID_OCTREE lump: the header (grid point (x, y, z) is at mins + (x, y, z) * dist; size in grid points;
    num_styles, which the renderer does not read; the root), the nodes and the leaves with their counts, then tail.
    root and children: a node's index, LEAF | a leaf's index, or OCCLUDED. Nothing is checked, so a case can write
    any damage"""
    out = struct.pack("<3f3i3fBI", *dist, *size, *mins, num_styles, root)
    out += struct.pack("<I", len(nodes))
    for division, children in nodes:
        out += struct.pack(f"<3i{len(children)}I", *division, *children)
    out += struct.pack("<I", len(leafs))
    for leaf_mins, leaf_size, points in leafs:
        out += struct.pack("<3i3i", *leaf_mins, *leaf_size) + b"".join(point_bytes(p) for p in points)
    return out + tail


def block(mins: Int3, size: Int3, point: PointAt) -> GridLeaf:
    """a leaf of the grid points from mins, size of them on each axis, each lit as point says"""
    x0, y0, z0 = mins
    points = [point(x0 + x, y0 + y, z0 + z) for z in range(size[2]) for y in range(size[1]) for x in range(size[0])]
    return mins, size, points


def one_leaf(dist: Vec3, size: Int3, mins: Vec3, point: PointAt) -> bytes:
    """a grid that is one leaf, its root, holding every point"""
    return lightgrid_octree(dist, size, mins, LEAF, [], [block((0, 0, 0), size, point)])


def octants(size: Int3, division: Int3) -> list[tuple[Int3, Int3]]:
    """the eight blocks (mins, size) a node at division cuts a grid of this size into, in the order of its children:
    child k holds the points at or past the division on x when k & 4, on y when k & 2, on z when k & 1"""
    out = []
    for k in range(CHILDREN):
        past = (k & 4, k & 2, k & 1)
        lo = tuple(d if p else 0 for d, p in zip(division, past, strict=True))
        n = tuple(s - d if p else d for s, d, p in zip(size, division, past, strict=True))
        out.append(((lo[0], lo[1], lo[2]), (n[0], n[1], n[2])))
    return out


def eight_leaves(
    dist: Vec3, size: Int3, mins: Vec3, division: Int3, point: PointAt, *, occluded: Sequence[int] = ()
) -> bytes:
    """a grid whose root is one node at division over a leaf for each of its eight blocks (octants()); the children
    named in occluded are occluded blocks instead of leaves"""
    children: list[int] = []
    leafs: list[GridLeaf] = []
    for k, (lo, n) in enumerate(octants(size, division)):
        if k in occluded:
            children.append(OCCLUDED)
        else:
            children.append(LEAF | len(leafs))
            leafs.append(block(lo, n, point))
    return lightgrid_octree(dist, size, mins, 0, [(division, children)], leafs)


# ---- the maps of the light-grid scenes (scenes/world/world_lightgrid.py) ----

DARK: RGB = (40, 40, 40)  # the light of every face of the scenes' maps
MODEL = (160, 128, 0)  # where the scenes stand the model in room A: grid point AT_MODEL of ROOM_GRID
# room A's grid: a point every 32 units over the room, from 64 units under its floor
ROOM_GRID: tuple[Vec3, Int3, Vec3] = ((32.0, 32.0, 32.0), (9, 9, 7), (0.0, 0.0, -64.0))
AT_MODEL = (5, 4, 2)  # the node's division: the model and the seven grid points past it are in its child 7
BRIGHT: RGB = (192, 192, 192)
# the mix: two rows of grid points 128 units apart on y, blue at y 64 and red at y 192, on x 160 and z 0 (and 64 units
# past them); the scenes stand models at y 64, 128 and 192
MIX_GRID: tuple[Vec3, Int3, Vec3] = ((64.0, 128.0, 64.0), (2, 2, 2), (160.0, 64.0, 0.0))
MIX_Y = (64, 128, 192)
BLUE: RGB = (40, 60, 220)
RED: RGB = (220, 50, 40)


def _bright(_x: int, _y: int, _z: int) -> GridPoint:
    return [(0, *BRIGHT)]


def _two_rows(_x: int, y: int, _z: int) -> GridPoint:
    return [(0, *(RED if y else BLUE))]


def grids() -> dict[str, bytes]:
    """the light grids of the scenes' maps, by map name: gen_lgrid bright at the model (a node over eight leaves, all
    bright), gen_lgrid_occl the same with the model's block occluded, gen_lgrid_mix one leaf of a blue and a red row"""
    dist, size, mins = ROOM_GRID
    return {
        "gen_lgrid": eight_leaves(dist, size, mins, AT_MODEL, _bright),
        "gen_lgrid_occl": eight_leaves(dist, size, mins, AT_MODEL, _bright, occluded=(CHILDREN - 1,)),
        "gen_lgrid_mix": one_leaf(*MIX_GRID, _two_rows),
    }


def maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the scenes' maps by name, each the two-room map lit DARK with one light style on room A's floor, and no water or
    sky (nothing in view that changes with the time, so two frames of two of these maps can be equal), with its BSPX
    lumps: those of grids(), and gen_lgrid_none without any. qbsp: in the QBSP map layout (the loader tests compare
    these with the maps' QBSP twins)"""
    lumps: dict[str, list[tuple[bytes, bytes]]] = {name: [(LGRID_NAME, lump)] for name, lump in grids().items()}
    lumps["gen_lgrid_none"] = []
    one_style = (0, bsp.STYLE_NONE, bsp.STYLE_NONE, bsp.STYLE_NONE)
    return {
        name: bsp.two_rooms("gen", DARK, one_style, sky=False, water=False, qbsp=qbsp, bspx=bspx)
        for name, bspx in lumps.items()
    }
