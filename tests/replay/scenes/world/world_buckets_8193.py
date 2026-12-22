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


@scene(
    "picture",
    [1, 2, 3, 4],
    counts={
        1: {"batched": 0, "immediate": 8193, "style": 8193},
        2: {"batched": 8193, "draws": 8193, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 2048, "immediate": 6145, "style": 6145, "shader": 2048, "uploads": 6145},
        4: {"batched": 6145, "draws": 8193, "immediate": 0, "style": 0, "shader": 2048},
    },
    logs=["world vertex buffer: 8193 surfaces"],
)
def world_buckets_8193(s: Scene) -> None:
    """8,193 (texture, page) pairs, four sets' worth and one: the fixed-function path empties its set four times (at
    the pairs 2,049, 4,097, 6,145 and 8,193), 8,193 draws; with a changed style the world shader takes the tiles of
    the first 2,048 pairs and the other 6,145 are drawn at once; the next frame those are plain and are batched"""
    room(s, "gen_t3_bk8193")
    s.frame(VIEW, twod=caption("8193 tiles, each with a pair of texture and page of its own"))
    s.frame(VIEW, twod=caption("8193 tiles, each with a pair of texture and page of its own"))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half: the first 2048 through the shader"))
    s.frame(VIEW, styles=HALF, twod=caption("the same: the other 6145 batched"))
