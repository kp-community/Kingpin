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
PLAIN = "2047 tiles, each with a pair of texture and page of its own"
STYLED = "style 32 at half"


@scene(
    "picture",
    [1, 2, 3, 4, 5],
    counts={
        1: {"batched": 0, "immediate": 2047, "style": 2047},
        2: {"batched": 2047, "draws": 2047, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 2047, "draws": 2047, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 2047, "immediate": 0, "style": 0, "shader": 2047},
        5: {"batched": 0, "draws": 0, "immediate": 2047, "style": 2047, "shader": 0, "uploads": 2047},
    },
    logs=["world vertex buffer: 2047 surfaces"],
    same=[(1, 2), (2, 3)],
)
def world_buckets_2047(s: Scene) -> None:
    """a map of 2,047 tiles, each with a (texture, page) pair of its own, one under the 2,048 buckets of a set:
    plain, they are batched in 2,047 draws, on the page program (r_worldshader 0) and on the world shader (the same
    picture); with a changed switched style they are drawn one at a time by the page program, and through the shader
    path in 2,047 draws"""
    room(s, "gen_t3_bk2047")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
