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

from gen.scene import Scene
from gen.tiles import VIEW
from scenes.common import caption, room, scene

HALF = {32: (0.5, 0.5, 0.5)}  # style 32 at half: the second block of every tile's lightmap shows at half
SAME = "130 pages: the last 97 tiles lie over the first cells"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 4129, "style": 4129},
        2: {"batched": 4129, "draws": 130, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 130, "immediate": 0, "style": 0, "shader": 4129},
    },
    logs=["world vertex buffer: 4129 surfaces", "shader path (130 lightmap pages x 4 style slots)"],
    same=[(1, 2)],
)
def world_pages_130(s: Scene) -> None:
    """a map of 4,129 tiles of 30 x 16 luxels fills 130 lightmap pages, past the original game's 128 (the dynamic page
    and 126 of the map's) and past the 128 texture names the pages had before the next range of names: the pages grow
    as they are packed and their names are the last range, so the map loads; plain tiles are batched by (texture,
    page), 130 draws, and with a changed style the world shader takes every tile, in 130 draws. The tiles past the
    4,032 cells of the wall lie on the first cells, in the same plane; the tiles drawn at once and the batched ones meet
    those cells in the same order, so frames 1 and 2 are equal"""
    room(s, "gen_t3_pages130")
    s.frame(VIEW, twod=caption(SAME))
    s.frame(VIEW, twod=caption(SAME))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half: every tile through the shader"))
