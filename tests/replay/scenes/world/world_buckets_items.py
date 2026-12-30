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
PLAIN = "4200 tiles of one texture on two pages: two buckets, 4200 surfaces"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 4200, "style": 4200},
        2: {"batched": 4200, "draws": 2, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 2, "immediate": 0, "style": 0, "shader": 4200},
    },
    logs=["world vertex buffer: 4200 surfaces", "shader path (2 lightmap pages x 4 style slots)"],
)
def world_buckets_items(s: Scene) -> None:
    """4,200 tiles in two buckets: a set holds the surfaces of its buckets in one list, 4,096 to start with, which grows
    for the 4,097th, on the page program (r_worldshader 0) and on the world shader; two draws each"""
    room(s, "gen_t3_bkitems")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half, world shader"))
