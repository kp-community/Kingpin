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
STYLED = "style 32 at half, world shader: every tile through it"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 2049, "style": 2049},
        2: {"batched": 0, "draws": 2049, "immediate": 0, "style": 0, "shader": 2049, "uploads": 0},
        3: {"batched": 0, "draws": 2049, "immediate": 0, "style": 0, "shader": 2049},
    },
    logs=["world vertex buffer: 2049 surfaces"],
    same=[(2, 3)],
)
def world_buckets_2049_shader(s: Scene) -> None:
    """2,049 (texture, page) pairs with a changed style on the world shader, whose set has a bucket for every surface
    in the vertex buffer: the tiles of all 2,049 pairs are drawn through it, in 2,049 draws, frame after frame (the
    shader path takes a tile whose style differs from the one its lightmap was built with, and never rebuilds it)"""
    room(s, "gen_t3_bk2049")
    s.frame(VIEW, twod=caption("2049 tiles: first frame, every lightmap rebuilt"))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
