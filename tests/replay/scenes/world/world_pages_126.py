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
SAME = "126 pages of 32 tiles, one colour in 17: tiles beside none of their own"
STYLED = "style 32 at half: every tile takes its second light block at half"


@scene(
    "picture",
    [1, 2, 3, 4, 5],
    counts={
        1: {"batched": 0, "immediate": 4032, "style": 4032},
        2: {"batched": 4032, "draws": 126, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 4032, "draws": 126, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 126, "immediate": 0, "style": 0, "shader": 4032},
        5: {"batched": 0, "draws": 0, "immediate": 4032, "style": 4032, "shader": 0, "uploads": 4032},
    },
    logs=["world vertex buffer: 4032 surfaces, 16128 vertices", "shader path (126 lightmap pages x 4 style slots)"],
    same=[(1, 2), (2, 3)],
)
def world_pages_126(s: Scene) -> None:
    """a map of 4,032 tiles of 30 x 16 luxels, the most lightmap pages a map has (126 of 32 tiles): the first frame
    rebuilds every lightmap; plain tiles are batched by (texture, page), 126 draws, on the page program
    (r_worldshader 0) and the world shader alike (the same picture); a changed switched style is drawn one tile at a
    time by the page program (each tile rebuilds its own lightmap) and through the shader path in 126 draws"""
    room(s, "gen_t3_pages126")
    s.frame(VIEW, twod=caption(SAME))
    s.frame(VIEW, twod=caption(SAME))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(SAME))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
