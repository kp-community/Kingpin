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

from gen.formats import Point
from gen.limits import STYLES_GRID, STYLES_PAINTED
from gen.scene import Colour, Light, Lightpaint, Scene
from gen.tiles import CELL, VIEW, depth
from scenes.common import caption, room, scene

LIGHT = (2.5, 2.5, 0.5)  # a yellow light, 4 units in front of a tile, reaching its middle and a little of its sides
PAINT = (0.8, 1.0, 0.3, 0.9)  # light paint: purple


def at(row: int, col: int, gap: float) -> Point:
    """gap units in front of the middle of the cell at row, col of gen_t3_styles' wall"""
    cols, rows = STYLES_GRID
    return (depth(cols) - gap, (cols / 2 - col - 0.5) * CELL, (rows / 2 - row - 0.5) * CELL)


def styles(switched: float, animated: float) -> dict[int, Colour]:
    return {32: (switched, switched, switched), 1: (animated, animated, animated)}


A, B = (2, 5), STYLES_PAINTED  # two tiles of switched style 32 on page 1; B has a lightmap of its own
LIGHT_A: Light = (at(*A, 4), LIGHT, 16.0)
LIGHT_B: Light = (at(*B, 4), LIGHT, 16.0)
PAINT_B: Lightpaint = (at(*B, 1), 7.0, PAINT)  # inside B: the other tiles share their lightmaps


@scene("picture", [1, 2, 3, 4])
def world_styles_switched_many(s: Scene) -> None:
    """gen_t3_styles (gen/limits.py styles_many): columns of plain, switched (style 32) and animated (style 1) tiles,
    and both styles change every frame, so every switched tile of page 1 (64) and page 2 (32) has its part of its own
    page rebuilt, and every animated one is rebuilt into the dynamic page, before it is drawn; the plain ones are drawn
    from their pages as they are. Frame 1: the styles alone. Frame 2: a yellow light on switched tile A (row 2, column
    5), rebuilt with it into the dynamic page instead of its own. Frame 3: the light on switched tile B (row 5, column
    9) and purple light paint on it: its own page is rebuilt without the light (the paint stays in it), then the
    dynamic page with it. Frame 4: no light: A and B back on their own pages, B keeping the paint"""
    room(s, "gen_t3_styles")
    s.frame(VIEW, styles=styles(0.2, 1.0), twod=caption("switched 0.2, animated 1"))
    s.frame(VIEW, styles=styles(0.6, 0.3), dlights=[LIGHT_A], twod=caption("switched 0.6, animated 0.3; light on A"))
    s.frame(
        VIEW,
        styles=styles(1.0, 0.6),
        dlights=[LIGHT_B],
        lightpaints=[PAINT_B],
        twod=caption("switched 1, animated 0.6; light and paint on B"),
    )
    s.frame(VIEW, styles=styles(0.4, 0.0), twod=caption("switched 0.4, animated 0; no light"))
