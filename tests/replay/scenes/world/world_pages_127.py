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
SAME = "127 pages: 126 of 32 tiles and the last tile on a page of its own"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 4033, "style": 4033},
        2: {"batched": 4033, "draws": 127, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 127, "immediate": 0, "style": 0, "shader": 4033},
    },
    logs=["world vertex buffer: 4033 surfaces", "shader path (127 lightmap pages x 4 style slots)"],
    same=[(1, 2)],
)
def world_pages_127(s: Scene) -> None:
    """a map of 4,033 tiles of 30 x 16 luxels needs a 127th lightmap page of its own, past the original game's 128
    (the dynamic page and 126 of the map's): the pages grow as they are packed, so the map loads; plain tiles are
    batched by (texture, page), 127 draws, and with a changed style the world shader takes every tile, in 127 draws"""
    room(s, "gen_t3_pages127")
    s.frame(VIEW, twod=caption(SAME))
    s.frame(VIEW, twod=caption(SAME))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half: every tile through the shader"))
