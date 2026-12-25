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
"""bspx.py: the BSPX lighting lumps a map compiler writes after a map's lumps, as the renderer must take them, worked
out from the format's rules (not from the renderer's code), little-endian and packed: LIGHTGRID_OCTREE, the map's light
at the points of a 3D grid, and DECOUPLED_LM, a second, finer lightmap for each face. lightgrid() says whether a lump
is a grid the renderer keeps, and what it counts; fine_records() and fine_face() which faces take their fine
lightmap, and the frame it gives them."""

import math
import struct
from collections.abc import Sequence
from typing import NamedTuple

LGRID_NAME = b"LIGHTGRID_OCTREE"
HEADER = struct.Struct("<3f3i3fBI")  # dist, size, mins, num_styles (not read), root: 41 bytes
COUNT = struct.Struct("<I")  # num_nodes, num_leafs
NODE = struct.Struct("<3i8I")  # division, children: 44 bytes
LEAF = struct.Struct("<3i3i")  # mins, size: 24 bytes, then size[0] * size[1] * size[2] points
LEAF_LEAST = LEAF.size + 1  # a leaf takes at least its record and one point
PAIR_SIZE = 4  # style, r, g, b
MAX_PAIRS = 4
CHILD_OCCLUDED = 0x40000000  # tested first
CHILD_LEAF = 0x80000000
LEAF_INDEX = 0x7FFFFFFF
POINT_OCCLUDED = 0xFF


class GridFacts(NamedTuple):
    """what the renderer keeps of a grid: its node, leaf and point counts and what its root is (o: an occluded block,
    l: a leaf, n: a node)"""

    numnodes: int
    numleafs: int
    numpoints: int
    root: str

    def text(self) -> str:
        """as kploader reports it (lightgrid=)"""
        return f"{self.numnodes}:{self.numleafs}:{self.numpoints}:{self.root}"


class LumpError(ValueError):
    """a lump the renderer ignores, with the reason"""


def child_kind(child: int) -> str:
    """o, l or n: an occluded block (bit 30, tested first), a leaf (bit 31), a node"""
    if child & CHILD_OCCLUDED:
        return "o"
    return "l" if child & CHILD_LEAF else "n"


def _header(lump: bytes) -> tuple[tuple[int, ...], int]:
    """the header's checks; returns the grid's size and the root"""
    if len(lump) < HEADER.size + COUNT.size:
        msg = f"{len(lump)} bytes is shorter than the header and the node count"
        raise LumpError(msg)
    values = HEADER.unpack_from(lump)
    dist, size, mins, root = values[0:3], values[3:6], values[6:9], values[10]
    if not all(math.isfinite(d) and d > 0 for d in dist):
        msg = f"dist {dist} is not finite and above 0"
        raise LumpError(msg)
    if not all(math.isfinite(m) for m in mins):
        msg = f"mins {mins} is not finite"
        raise LumpError(msg)
    if min(size) < 1:
        msg = f"size {size} is below 1 on an axis"
        raise LumpError(msg)
    return size, int(root)


def _points(lump: bytes, at: int, count: int) -> int:
    """count points from at, each a count byte (POINT_OCCLUDED, or 0 to MAX_PAIRS pairs after it) inside the lump;
    returns the offset after them"""
    for _ in range(count):
        if at >= len(lump):
            msg = "a point is past the end of the lump"
            raise LumpError(msg)
        pairs = lump[at]
        at += 1
        if pairs == POINT_OCCLUDED:
            continue
        if pairs > MAX_PAIRS:
            msg = f"a point of {pairs} pairs"
            raise LumpError(msg)
        if pairs * PAIR_SIZE > len(lump) - at:
            msg = "a point's pairs are past the end of the lump"
            raise LumpError(msg)
        at += pairs * PAIR_SIZE
    return at


def _leaf(lump: bytes, at: int, grid_size: tuple[int, ...]) -> tuple[int, int]:
    """a leaf from at: its record inside the lump, its size at least 1 and its mins at least 0 on each axis, inside the
    grid, no more points than bytes left, its points inside the lump; returns its point count and the offset after it"""
    if len(lump) - at < LEAF.size:
        msg = "a leaf is past the end of the lump"
        raise LumpError(msg)
    values = LEAF.unpack_from(lump, at)
    mins, size = values[0:3], values[3:6]
    at += LEAF.size
    if min(size) < 1 or min(mins) < 0 or any(m + s > g for m, s, g in zip(mins, size, grid_size, strict=True)):
        msg = f"a leaf of mins {mins} and size {size} is not inside the grid of size {grid_size}"
        raise LumpError(msg)
    count = size[0] * size[1] * size[2]
    if count > len(lump) - at:
        msg = f"a leaf of {count} points with {len(lump) - at} bytes left"
        raise LumpError(msg)
    return count, _points(lump, at, count)


def _read(lump: bytes) -> tuple[list[tuple[int, ...]], int, int, int]:
    """the checks of a grid's bytes (every count against the bytes left before it is used): the nodes' children, the
    leaf count, the point count and the root"""
    grid_size, root = _header(lump)
    at = HEADER.size
    numnodes = COUNT.unpack_from(lump, at)[0]
    at += COUNT.size
    if numnodes * NODE.size > len(lump) - at:
        msg = f"{numnodes} nodes with {len(lump) - at} bytes left"
        raise LumpError(msg)
    nodes = [NODE.unpack_from(lump, at + k * NODE.size)[3:] for k in range(numnodes)]
    at += numnodes * NODE.size
    if len(lump) - at < COUNT.size:
        msg = "the leaf count is past the end of the lump"
        raise LumpError(msg)
    numleafs = COUNT.unpack_from(lump, at)[0]
    at += COUNT.size
    if numleafs > (len(lump) - at) // LEAF_LEAST:
        msg = f"{numleafs} leaves with {len(lump) - at} bytes left"
        raise LumpError(msg)
    numpoints = 0
    for _ in range(numleafs):
        count, at = _leaf(lump, at, grid_size)
        numpoints += count
    for child in (root, *(c for children in nodes for c in children)):
        kind = child_kind(child)
        if (kind == "l" and (child & LEAF_INDEX) >= numleafs) or (kind == "n" and child >= numnodes):
            msg = f"a child {child:#x} past the {numnodes} nodes and {numleafs} leaves"
            raise LumpError(msg)
    return nodes, numleafs, numpoints, root


def not_a_tree(nodes: list[tuple[int, ...]], root: int) -> bool:
    """whether the octree is not a tree: counted over the children of every node of the lump, whether the root reaches
    it or not, a node that is the child of two nodes (or twice of one), or a root node that is a child"""
    parents = [0] * len(nodes)
    for children in nodes:
        for child in children:
            if child_kind(child) == "n":
                parents[child] += 1
    return any(n > 1 for n in parents) or (child_kind(root) == "n" and parents[root] > 0)


def lightgrid(lump: bytes) -> tuple[GridFacts | None, str]:
    """a LIGHTGRID_OCTREE lump as the renderer takes it: its facts and "", or None and why the renderer ignores it.
    Bytes after the last leaf are allowed; an occluded root is a grid (that has no sample anywhere)"""
    try:
        nodes, numleafs, numpoints, root = _read(lump)
    except LumpError as e:
        return None, str(e)
    if not_a_tree(nodes, root):
        return None, "the octree is not a tree"
    return GridFacts(len(nodes), numleafs, numpoints, child_kind(root)), ""


# ---- DECOUPLED_LM ----

DLM_NAME = b"DECOUPLED_LM"
DLM_RECORD = struct.Struct("<2Hi8f")  # width, height (luxels), offset into the lighting lump, two rows: 40 bytes
DLM_NONE = -1  # an offset: no fine lightmap
BLOCK_WIDTH = 128  # the smallest lightmap page, whatever the video driver reports
LIGHT_BLOCK_BYTES = 16  # a lightmap is built in the light block (12 bytes a luxel) and its scratch (4)
RGB_BYTES = 3
INT_MAX = 0x7FFFFFFF

Row = tuple[float, float, float, float]


class FineRecord(NamedTuple):
    """a face's record: its fine lightmap's size, the offset of its samples in the lighting lump, its rows (a world
    point p is at lightmap position (rows[0] . (p, 1), rows[1] . (p, 1)), and luxel (i, j) is lit at (i, j))"""

    width: int
    height: int
    offset: int
    rows: tuple[Row, Row]


class FineFrame(NamedTuple):
    """a face's lightmap frame with its fine lightmap, as kploader reports it: the samples' offset in the lighting,
    texturemins and extents (the 16-unit lightmap's fields, now the fine one's)"""

    samples: int
    texturemins: tuple[int, int]
    extents: tuple[int, int]


def fine_records(lump: bytes, numfaces: int) -> list[FineRecord] | None:
    """the records of a DECOUPLED_LM lump, one for each face in face order; None when its length is not exactly that
    (the renderer ignores the whole lump)"""
    if len(lump) != numfaces * DLM_RECORD.size:
        return None
    out = []
    for k in range(numfaces):
        w, h, offset, *rows = DLM_RECORD.unpack_from(lump, k * DLM_RECORD.size)
        out.append(
            FineRecord(w, h, offset, ((rows[0], rows[1], rows[2], rows[3]), (rows[4], rows[5], rows[6], rows[7])))
        )
    return out


def max_lightmap_side(max_texture: int) -> int:
    """the most luxels a lightmap page is wide or tall: the largest power of two the video driver's largest texture
    holds, BLOCK_WIDTH at least"""
    side = BLOCK_WIDTH
    while side <= max_texture // 2:
        side *= 2
    return side


def lightmap_fits(w: int, h: int, side: int) -> bool:
    """whether a page of `side` luxels holds a lightmap of w by h: a page is wider than its widest lightmap"""
    return 0 < w < side and 0 < h <= side


def count_fits(count: int, size: int) -> bool:
    """whether count things of size bytes fit an int"""
    return count <= INT_MAX // size


def _record_reason(rec: FineRecord, nummaps: int, lightsize: int, side: int) -> str:
    """why a record whose offset is not DLM_NONE does not fit, from its numbers alone ("": it fits)"""
    numbers = (*rec.rows[0], *rec.rows[1])
    reasons = (
        (rec.width < 1 or rec.height < 1, f"a fine lightmap of {rec.width} x {rec.height} luxels"),
        (not all(math.isfinite(x) for x in numbers), "a row is not finite"),
        (any(row[:3] == (0.0, 0.0, 0.0) for row in rec.rows), "a row's direction is zero"),
        (
            rec.offset < 0 or nummaps * rec.width * rec.height * RGB_BYTES > lightsize - rec.offset,
            f"{nummaps} lightmaps of {rec.width} x {rec.height} at {rec.offset} are not inside {lightsize} bytes",
        ),
        (not lightmap_fits(rec.width, rec.height, side), f"no lightmap page of {side} luxels holds it"),
        (
            not count_fits(rec.width, rec.height) or not count_fits(rec.width * rec.height, LIGHT_BLOCK_BYTES),
            "its light block does not fit an int",
        ),
    )
    return next((why for bad, why in reasons if bad), "")


def point_fits(rec: FineRecord, p: Sequence[float]) -> bool:
    """whether a point lies on the record's lightmap: its position within [-1, width] x [-1, height], computed in double
    from the file's floats (NaN does not)"""
    s, t = (row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3] for row in rec.rows)
    return -1 <= s <= rec.width and -1 <= t <= rec.height


def fine_face(
    rec: FineRecord, *, lit: bool, nummaps: int, lightsize: int, points: Sequence[Sequence[float]], side: int
) -> tuple[FineFrame | None, str]:
    """a face's fine lightmap as the renderer takes it: lit, whether the face has a 16-unit lightmap with samples (not
    sky or warped, a lighting offset); nummaps its light styles; lightsize the lighting lump's length; points its
    vertices; side the lightmap page's (max_lightmap_side). The frame it gives the face and "", or None and why the face
    keeps its 16-unit lightmap (the record's offset DLM_NONE included)"""
    if not lit:
        return None, "the face has no 16-unit lightmap"
    if rec.offset == DLM_NONE:
        return None, "no fine lightmap"
    why = _record_reason(rec, nummaps, lightsize, side)
    if not why and not all(point_fits(rec, p) for p in points):
        why = "a vertex is outside the fine lightmap"
    if why:
        return None, why
    return FineFrame(rec.offset, (0, 0), (16 * (rec.width - 1), 16 * (rec.height - 1))), ""
