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
"""visgrid.py: maps of 65,536 leaves, the most a map has, for the scenes that put the renderer's visibility rows at
their limits (scenes/world/world_vis_*).

The leaves are the cells of a grid of 256 x 256 unit columns, split by a tree of axial planes (512 of them), so the
file is a few megabytes. A few cells are special: a cell the camera stands in can be split at z = 0 into an upper leaf
(where the camera is) and a lower one (where the renderer's probe, 16 units below the camera, is), the two with
clusters of their own, which makes the renderer merge two rows; four pairs of cells at the edge are one leaf each,
which with the leaf beyond the bars makes 65,536 leaves again.

What is seen is a row of bars on the plane x = 128, the root node's: bar k is a face listed by one leaf only, so that it
is drawn when that leaf's cluster is in the row of the view and not otherwise. The bars are on the top node, beyond
the grid (the renderer draws a node's faces after its near side, which is the whole grid, so that every leaf has marked
its faces by then; the far side is one more leaf); the camera is in the grid at x = 60.5, looking at the bars."""

import struct
from collections.abc import Callable, Mapping, Sequence
from typing import TYPE_CHECKING

from gen.bsp import Bsp
from gen.scene import View
from gen.tiles import NO_STYLES, texture_colour

if TYPE_CHECKING:
    from gen.formats import Vec

GRID = 256  # columns along each axis: 256 * 256 = 65,536 leaves
FAR = 30000  # the boxes of nodes and leaves reach this far (the most a 16-bit field holds is 32,767)
CAMERA_SPLIT = 0  # the z of a camera cell's split
EYE_X, EYE_Z = 60.5, 8.0  # the camera's x, and z: above the split at z = 0, its probe 16 below it
BAR_X = GRID  # the plane of the bars, in front of the camera, beyond the grid: the tree's top node
BAR_Y, BAR_Z = 220.0, (-170.0, 186.0)  # how far a bar reaches either side of the camera's y, and its height
MERGED = ((255, 0), (255, 2), (255, 4), (255, 6))  # a cell and the one below it are one leaf, at these cells
TEXTURE = "gen_t3"


def eye(cell: tuple[int, int]) -> View:
    """the camera in a cell of column x = 60: a View"""
    return {"org": (EYE_X, cell[1] + 0.5, EYE_Z), "ang": (0, 0, 0)}


def compress(bits: Sequence[int], nbytes: int) -> bytes:
    """the compressed row of nbytes bytes with those bits (clusters) set: a byte that is not 0 as it is, zeros as a 0
    and the number of them (up to 255)"""
    row = bytearray(nbytes)
    for bit in bits:
        row[bit >> 3] |= 1 << (bit & 7)
    out, i = bytearray(), 0
    while i < nbytes:
        if row[i]:
            out.append(row[i])
            i += 1
            continue
        run = 0
        while i + run < nbytes and not row[i + run] and run < 255:  # noqa: PLR2004
            run += 1
        out += bytes((0, run))
        i += run
    return bytes(out)


def vis_lump(numclusters: int, rows: Mapping[str, bytes], row_of: Callable[[int], str]) -> bytes:
    """the visibility lump: the header (the cluster count and, for each cluster, the offsets of its two rows, both the
    one row of row_of(cluster)) and the rows one after another"""
    base = 4 + 8 * numclusters
    offsets, at = {}, base
    for name, data in rows.items():
        offsets[name] = at
        at += len(data)
    head = struct.pack("<i", numclusters) + b"".join(
        struct.pack("<2i", *[offsets[row_of(c)]] * 2) for c in range(numclusters)
    )
    return head + b"".join(rows.values())


class Grid:
    """the map's tree: cluster_of(leaf) gives the cluster of the leaf numbered so, unless the cell is one of `cells`
    (cell -> cluster); cameras: cell -> (upper cluster, lower cluster), cells split at z = 0; bars: the number of the
    leaf that lists each bar, left to right"""

    def __init__(
        self,
        cluster_of: Callable[[int], int],
        cells: Mapping[tuple[int, int], int],
        cameras: Mapping[tuple[int, int], tuple[int, int]],
        bars: Sequence[int],
    ) -> None:
        self.cluster_of, self.cells, self.cameras, self.bars = cluster_of, cells, cameras, bars
        self.bsp = Bsp()
        self.bar_leaf = {leaf: k for k, leaf in enumerate(bars)}
        self.box: tuple[Vec, Vec] = ((-FAR, -FAR, -FAR), (FAR, FAR, FAR))

    def make_bars(self) -> list[int]:
        """the bars: faces 0 to len(bars) - 1, on the plane x = BAR_X, one lightmap luxel each, side by side from the
        left (the largest y) to the right"""
        b = self.bsp
        n = len(self.bars)
        top = 100.5 + BAR_Y
        faces = []
        for k in range(n):
            y1 = top - k * 2 * BAR_Y / n
            y0 = y1 - 2 * BAR_Y / n
            corners = [(BAR_X, y0, BAR_Z[0]), (BAR_X, y1, BAR_Z[0]), (BAR_X, y1, BAR_Z[1]), (BAR_X, y0, BAR_Z[1])]
            ti = b.tex(f"{TEXTURE}/t{k:03d}", 0, scale=(0, 0))
            ofs = len(b.lighting)
            b.lighting += bytes(texture_colour(k))
            faces.append(b.polygon(0, BAR_X, 1, corners, ti=ti, styles=NO_STYLES, lightofs=ofs))
        return faces

    def leaf(self, cluster: int | None = None) -> int:
        """the next leaf, as a child reference; its cluster is the one given or the grid's"""
        b = self.bsp
        i = len(b.leafs)
        faces = [self.bar_leaf[i]] if i in self.bar_leaf else []
        c = self.cluster_of(i) if cluster is None else cluster
        return -(b.leaf(0, c, 1, *self.box, faces=faces) + 1)

    def cell(self, x: int, y: int) -> int:
        """a single cell: a leaf, or the z split of a camera's cell"""
        if (x, y) in self.cameras:
            upper_cluster, lower_cluster = self.cameras[x, y]
            n = self.bsp.node(2, CAMERA_SPLIT, *self.box, [])
            self.bsp.nodes[n].children = [self.leaf(upper_cluster), self.leaf(lower_cluster)]
            return n
        return self.leaf(self.cells.get((x, y)))

    def region(self, x0: int, x1: int, y0: int, y1: int) -> int:
        """the tree over the cells x0 to x1 and y0 to y1: split across the longer side, at its middle"""
        w, h = x1 - x0, y1 - y0
        if w == 1 and h == 1:
            return self.cell(x0, y0)
        if w == 1 and h == 2 and (x0, y0) in MERGED:  # noqa: PLR2004
            return self.leaf()
        axis, lo, size = (0, x0, w) if w >= h else (1, y0, h)
        mid = lo + size // 2
        n = self.bsp.node(axis, mid, *self.box, [])
        if axis == 0:
            back, front = self.region(x0, mid, y0, y1), self.region(mid, x1, y0, y1)
        else:
            back, front = self.region(x0, x1, y0, mid), self.region(x0, x1, mid, y1)
        self.bsp.nodes[n].children = [front, back]
        return n

    def pack(self, vis: bytes) -> bytes:
        """the map with the visibility lump given: its model is the whole tree"""
        b = self.bsp
        self.make_bars()
        top = b.node(0, BAR_X, *self.box, list(range(len(self.bars))))
        grid = self.region(0, GRID, 0, GRID)
        b.nodes[top].children = [self.leaf(-1), grid]  # in front of the bars: one more leaf, not seen
        want = GRID * GRID - len(MERGED) + len(self.cameras) + 1
        if len(b.leafs) != want:
            msg = f"{len(b.leafs)} leaves, not {want}"
            raise ValueError(msg)
        b.models = [((-FAR, -FAR, -FAR), (FAR, FAR, FAR), (0, 0, 0), top, 0, len(self.bars))]
        ents = '{\n"classname" "worldspawn"\n}\n'
        return b.pack(ents, vis, [(0, 0), (0, 0)], [])
