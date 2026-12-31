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
STYLED = "style 32 at half: every tile through the shader"


@scene(
    "picture",
    [1, 2, 3, 4],
    counts={
        1: {"batched": 0, "immediate": 8193, "style": 8193},
        2: {"batched": 8193, "draws": 8193, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 8193, "immediate": 0, "style": 0, "shader": 8193, "uploads": 0},
        4: {"batched": 0, "draws": 8193, "immediate": 0, "style": 0, "shader": 8193},
    },
    logs=["world vertex buffer: 8193 surfaces"],
    same=[(3, 4)],
)
def world_buckets_8193(s: Scene) -> None:
    """8,193 (texture, page) pairs, four times the 2,048 buckets a set once had and one: a set has a bucket for every
    surface in the vertex buffer, so the page program (r_worldshader 0) draws each pair's bucket once, 8,193 draws; with
    a changed style the world shader takes every tile, 8,193 draws, frame after frame"""
    room(s, "gen_t3_bk8193")
    s.frame(VIEW, twod=caption("8193 tiles, each with a pair of texture and page of its own"))
    s.frame(VIEW, twod=caption("8193 tiles, each with a pair of texture and page of its own"))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
