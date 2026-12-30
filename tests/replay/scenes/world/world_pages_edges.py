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

HALF = {32: (0.5, 0.5, 0.5)}
PLAIN = "left: 127 x 6 lightmap, right: 1 x 128, 14 tiles of 30 x 16 on page 2"
STYLED = "the same with style 32 at half"


@scene(
    "picture",
    [1, 2, 3, 4, 5],
    counts={
        1: {"batched": 0, "immediate": 16, "style": 16},
        2: {"batched": 16, "draws": 2, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 16, "draws": 2, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 2, "immediate": 0, "style": 0, "shader": 16},
        5: {"batched": 0, "draws": 0, "immediate": 16, "style": 16, "shader": 0, "uploads": 16},
    },
    logs=["world vertex buffer: 16 surfaces", "shader path (2 lightmap pages x 4 style slots)"],
    same=[(1, 2), (2, 3)],
)
def world_pages_edges(s: Scene) -> None:
    """a lightmap as wide as a page takes (127 luxels, from its first column) and one as tall as a page (128, which has
    no place beside the wide one: the first column of page 2), beside 14 tiles: plain and with a changed style, on the
    page program (r_worldshader 0) and on the world shader, each lightmap's texture coordinates reaching its own edge"""
    room(s, "gen_t3_edges")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
