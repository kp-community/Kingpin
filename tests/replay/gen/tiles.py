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
"""tiles.py: maps of lightmapped wall tiles, for the scenes that put the renderer's world tables at their limits.

A map is up to three walls, planes x = d1, d2, d3 (d2 = 2 * d1, d3 = 4 * d1), each a node of the tree; the camera is at
the origin looking along +x, in the one empty leaf in front of the first wall, so the renderer queues the first wall's
faces, then the second's, then the third's, each in face order. A wall is a grid of cells, cols x rows on the first wall
and the same cells (twice and four times as big) on the others, so that the same cell of the picture can be filled by a
tile of any wall. The picture shows the middle 3 / 4 of the rows of a grid that is wider than it is tall. A tile is a
face of one cell: its texture, its light and its light styles.

What a tile's lightmap looks like is set by its kind (its size in luxels), not by its size in the world: the face's
texture axes give 16 texels per luxel step over the cell, and every cell edge lies on a multiple of the cell size, so
the face's extents come out as exactly the kind's size (every number is a power of two times a small integer, exact in
a float). Lightmaps are packed by the renderer in face order, left to right, then up, so the kind fixes how many
tiles a page holds: 32 of 30 x 16, 128 of 15 x 8, 4,032 of 2 x 2.

Every tile's lightmap is a flat colour, one of LIGHTS blocks shared by every tile of that colour, so a tile that is
given the wrong page or the wrong place on it shows another tile's colour. The textures are flat colours too."""

import struct
from collections.abc import Sequence
from dataclasses import dataclass

from gen import formats
from gen.bsp import STYLE_NONE, Bsp, Styles
from gen.formats import RGB, Point, Vec
from gen.scene import View

CELL = 16  # a tile's width and height on the first wall, in units
LIGHTS = 17  # the lightmap colours (prime to every page's tile count, so the tile at one place on two pages differs)
TEXTURES = 378  # the most textures a map has: texture 377 is 377 images after texture 0 (see limits.collide)
TEX_DIR = "gen_t3"  # textures/gen_t3/tNNN.tga
WALLS = 3  # the most walls a map has
FAR = 16000  # the node and leaf boxes reach this far (the largest a 16-bit field holds is 32,767)
NO_STYLES: Styles = (0, STYLE_NONE, STYLE_NONE, STYLE_NONE)
SWITCHED: Styles = (0, 32, 1, STYLE_NONE)  # style 0, a switched style (32 and up) and an animated one (1 to 31)
SLOTS = 3  # the style slots a colour has a lightmap block for


@dataclass(frozen=True)
class Kind:
    """a lightmap size in luxels"""

    w: int
    h: int
    quadrants: bool = False  # a lightmap of four colours, one in each quarter (a flat colour otherwise)


T30, T15H, T2 = Kind(30, 16), Kind(15, 8), Kind(2, 2)


@dataclass(frozen=True)
class Tile:
    """a face of one cell (row * cols + column, counted from the top left of the picture); light: the colour block of
    its lightmap (0 .. LIGHTS - 1); styles: its light styles (the colour's block for each style slot, each slot in
    a hue of its own)"""

    cell: int
    tex: int = 0
    light: int = 0
    styles: Styles = NO_STYLES
    kind: Kind | None = None  # its lightmap size when it is not the map's
    span: tuple[int, int] = (1, 1)  # the cells it covers, across and down, from its cell at the top left
    outline: int = 0  # a polygon of this many points round the edge of those cells (0: their 4 corners)


def texture_colour(n: int) -> RGB:
    """the flat colour of texture n: far from the colours of the textures near it"""
    return (40 + 37 * n % 200, 40 + 91 * n % 200, 40 + 151 * n % 200)


def textures(texdir: str = TEX_DIR, props: bytes = b"", count: int = TEXTURES) -> dict[str, bytes]:
    """the first `count` texture files of a directory, by path under main/, each with the .props file given (when
    there is one)"""
    out = {f"textures/{texdir}/t{n:03d}.tga": formats.tga(8, 8, [(*texture_colour(n), 255)] * 64) for n in range(count)}
    if props:
        out.update({f"{path}.props": props for path in list(out)})
    return out


def light_colour(light: int, slot: int) -> RGB:
    """the colour of lightmap colour block `light`, for style slot 0, 1 or 2 of a face: the colour, then the same
    colours turned (so that a changed style moves a tile's colour), at 0.6 and 0.3 of its strength (so that the three
    do not add up to grey)"""
    r, g, b = 40 + 53 * light % 80, 40 + 97 * light % 80, 40 + 31 * light % 80
    return [(r, g, b), (b * 6 // 10, r * 6 // 10, g * 6 // 10), (g * 3 // 10, b * 3 // 10, r * 3 // 10)][slot]


def depth(cols: int) -> int:
    """the distance of the first wall: the view of 90 degrees across, so that cols cells of CELL units fill its width"""
    return cols * CELL // 2


def perimeter(at: float, y0: float, z0: float, y1: float, z1: float) -> tuple[float, float]:
    """the point a fraction `at` (0 to 1) of the way round the edge of the rectangle, from its corner (y0, z0): the
    rectangle's corners are the points at 0, 1/4, 1/2 and 3/4 (exact, as the fractions are)"""
    edge, along = divmod(at * 4, 1)
    corners = [(y0, z0), (y1, z0), (y1, z1), (y0, z1)]
    (ya, za), (yb, zb) = corners[int(edge)], corners[(int(edge) + 1) % 4]
    return ya + (yb - ya) * along, za + (zb - za) * along


VIEW: View = {"org": (0, 0, 0), "ang": (0, 0, 0)}  # the camera: looking at the walls, the default 90 degrees across


def in_front(grid: tuple[int, int], row: float, col: float, gap: float) -> Point:
    """gap units in front of the middle of the cell at row, col of the first wall of a cols x rows grid (a half row or
    column: between two cells)"""
    cols, rows = grid
    return (depth(cols) - gap, (cols / 2 - col - 0.5) * CELL, (rows / 2 - row - 0.5) * CELL)


class TileMap:
    """the builder: wall(...) adds a wall's tiles, pack() returns the map"""

    def __init__(self, kind: Kind, cols: int, rows: int, *, texdir: str = TEX_DIR) -> None:
        if cols % 2 or rows % 2:
            msg = "a grid has an even number of columns and rows (its edges lie on multiples of the cell size)"
            raise ValueError(msg)
        if 4 * rows < 3 * cols:
            msg = "a grid has 3 rows for every 4 columns at least, to fill the 4:3 view (rows past it are off screen)"
            raise ValueError(msg)
        self.kind, self.cols, self.rows, self.texdir = kind, cols, rows, texdir
        self.bsp = Bsp()
        self.walls: dict[int, list[int]] = {}  # depth index -> its faces
        self.inline: list[int] = []  # the faces of inline model *1
        self.made: dict[tuple[int, Tile], int] = {}  # a tile already made on a wall -> its face
        self.blocks: dict[tuple[Kind, int], int] = {}  # (kind, light) -> offset of its blocks in the lighting lump

    def lightofs(self, kind: Kind, light: int) -> int:
        """the offset of colour `light`'s blocks of this size in the lighting lump: one block per style slot, appended
        once"""
        if (kind, light) not in self.blocks:
            self.blocks[kind, light] = len(self.bsp.lighting)
            for slot in range(SLOTS):
                if kind.quadrants:
                    for y in range(kind.h):
                        for x in range(kind.w):
                            quarter = 3 * (2 * y // kind.h) + 5 * (2 * x // kind.w)
                            self.bsp.lighting += bytes(light_colour((light + quarter) % LIGHTS, slot))
                else:
                    self.bsp.lighting += bytes(light_colour(light, slot)) * (kind.w * kind.h)
        return self.blocks[kind, light]

    def register(self, count: int) -> None:
        """textures 0 to count - 1 as the map's first texinfo, in order, and so (the renderer loads a texinfo's image
        when it loads the map, in order) as its first images: texture n is n images after texture 0, used by a face
        or not"""
        scale = (16 * (self.kind.w - 1) / CELL, 16 * (self.kind.h - 1) / CELL)
        for n in range(count):
            self.bsp.tex(f"{self.texdir}/t{n:03d}", 0, scale=scale)

    def tile(self, k: int, t: Tile) -> int:
        """the face of tile t on wall k (the plane x = d1 << k, its cells CELL << k units across)"""
        if (k, t) in self.made:
            return self.bsp.again(self.made[k, t])
        d, c = depth(self.cols) << k, CELL << k
        row, col = divmod(t.cell, self.cols)
        wide, high = t.span
        if not 0 <= t.cell < self.cols * self.rows:
            msg = f"tile cell {t.cell} is outside the {self.cols} x {self.rows} grid"
            raise ValueError(msg)
        kind = t.kind or self.kind
        if (kind.w > 1 and (self.cols // 2 - col) % wide) or (kind.h > 1 and (self.rows // 2 - row) % high):
            msg = f"tile {t}: a lightmap of this size needs a column and a row that its span divides, from the middle"
            raise ValueError(msg)
        y1, z1 = (self.cols // 2 - col) * c, (self.rows // 2 - row) * c
        y0, z0 = y1 - wide * c, z1 - high * c
        corners: list[Point] = [(d, y0, z0), (d, y1, z0), (d, y1, z1), (d, y0, z1)]
        if t.outline:
            corners = [(d, *perimeter(i / t.outline, y0, z0, y1, z1)) for i in range(t.outline)]
        scale = (16 * (kind.w - 1) / (wide * c), 16 * (kind.h - 1) / (high * c))
        ti = self.bsp.tex(f"{self.texdir}/t{t.tex:03d}", 0, scale=scale)
        face = self.bsp.polygon(0, d, 1, corners, ti=ti, styles=t.styles, lightofs=self.lightofs(kind, t.light))
        self.made[k, t] = face
        return face

    def wall(self, k: int, tiles: Sequence[Tile], *, inline: bool = False) -> None:
        """the tiles of wall k (0 to WALLS - 1: its distance is d1 << k), as the next faces of the face lump, in the
        order given; inline: the faces of inline model *1 (the last ones in the lump) instead of the world's"""
        if not 0 <= k < WALLS or k in self.walls:
            msg = f"wall {k}: a map has walls 0 to {WALLS - 1}, each once"
            raise ValueError(msg)
        faces = [self.tile(k, t) for t in tiles]
        if inline:
            self.inline = faces
        else:
            self.walls[k] = faces

    def pack(self, *, visibility: bool = True) -> bytes:
        """the map: the walls as nodes in the order of their distance, the nearest the root, the camera's leaf listing
        every world face; the inline faces are model *1, which has no tree of its own"""
        b = self.bsp
        box: tuple[Vec, Vec] = ((-FAR, -FAR, -FAR), (FAR, FAR, FAR))
        solid = b.leaf(1, -1, 0, *box, faces=[])  # leaf 0, solid: beyond the last wall
        nworld = len(b.faces) - len(self.inline)
        if self.inline and self.inline != list(range(nworld, len(b.faces))):
            msg = "the inline model's wall is the last one added"
            raise ValueError(msg)
        ks = sorted(self.walls)
        nodes = [b.node(0, depth(self.cols) << k, *box, self.walls[k]) for k in ks]
        for i, n in enumerate(nodes):
            near = b.leaf(0, 0, 1, *box, faces=list(range(nworld)) if i == 0 else [])
            far = nodes[i + 1] if i + 1 < len(nodes) else -(solid + 1)
            b.nodes[n].children = [far, -(near + 1)]
        b.models = [((-FAR, -FAR, -FAR), (FAR, FAR, FAR), (0, 0, 0), nodes[0], 0, nworld)]
        if self.inline:
            b.models.append(((-FAR, -FAR, -FAR), (FAR, FAR, FAR), (0, 0, 0), nodes[0], nworld, len(self.inline)))
        # one cluster, which sees itself; or no visibility at all
        vis = struct.pack("<3i", 1, 12, 13) + bytes([1, 1]) if visibility else b""
        ents = '{\n"classname" "worldspawn"\n}\n'
        return b.pack(ents, vis, [(0, 0), (0, 0)], [])
