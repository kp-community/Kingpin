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

from gen.scene import Scene
from gen.tiles import VIEW
from scenes.common import caption, room, scene

HALF = {32: (0.5, 0.5, 0.5)}
LIGHT = ((20.0, 24.0, 24.0), (1.0, 0.5, 0.5), 45.0)  # in front of the wide tile, which is the top left cell
PLAIN = "left: 200 x 40 lightmap, right: 40 x 200, 14 tiles of 30 x 16 on the page of 256 x 256"
STYLED = "the same with style 32 at half"


@scene(
    "picture",
    [1, 2, 3, 4, 5, 6, 7],
    counts={
        1: {"batched": 0, "immediate": 16, "style": 16},
        2: {"batched": 16, "draws": 1, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 16, "draws": 1, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 1, "immediate": 0, "style": 0, "shader": 16},
        5: {"batched": 0, "draws": 0, "immediate": 16, "style": 16, "shader": 0, "uploads": 16},
        6: {"batched": 7, "immediate": 9, "style": 0, "uploads": 9},
        7: {"batched": 7, "immediate": 0, "shader": 9},
    },
    logs=["world vertex buffer: 16 surfaces", "shader path (1 lightmap pages x 4 style slots)"],
    same=[(1, 2), (2, 3)],
)
def world_lightmap_large(s: Scene) -> None:
    """two lightmaps larger than 1.21's page and light block (200 x 40 and 40 x 200 luxels, each of four colours) on a
    page of 256 x 256, beside 14 tiles: plain and with a changed style, on the page program (r_worldshader 0) and on the
    world shader, then with a dynamic light on the wide tile on each path"""
    room(s, "gen_t3_large")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.frame(VIEW, styles=HALF, dlights=[LIGHT], twod=caption("a dynamic light on the wide tile"))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, dlights=[LIGHT], twod=caption("the same on the world shader"))
