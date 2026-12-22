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
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 2049, "style": 2049},
        2: {"batched": 0, "draws": 2048, "immediate": 1, "style": 1, "shader": 2048, "uploads": 1},
        3: {"batched": 1, "draws": 2049, "immediate": 0, "style": 0, "shader": 2048},
    },
    logs=["world vertex buffer: 2049 surfaces"],
)
def world_buckets_2049_shader(s: Scene) -> None:
    """2,049 (texture, page) pairs with a changed style on the world shader, whose set holds 2,048 buckets: the
    tiles of the first 2,048 pairs are drawn through it, in 2,048 draws, and the tile of the 2,049th is refused and
    drawn the fixed-function way, at once, its lightmap rebuilt; the next frame (the style unchanged) that tile is
    plain and is batched, with the fixed-function path's set, one more draw"""
    room(s, "gen_t3_bk2049")
    s.frame(VIEW, twod=caption("2049 tiles: first frame, every lightmap rebuilt"))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half, world shader: the last tile drawn at once"))
    s.frame(VIEW, styles=HALF, twod=caption("the same: the last tile batched, the rest through the shader"))
