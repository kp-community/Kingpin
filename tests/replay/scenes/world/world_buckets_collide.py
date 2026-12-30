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
PLAIN = "2016 tiles, 126 pages of 16, textures 0 and 377 on each"
STYLED = "style 32 at half"


@scene(
    "picture",
    [1, 2, 3, 4, 5],
    counts={
        1: {"batched": 0, "immediate": 2016, "style": 2016},
        2: {"batched": 2016, "draws": 2016, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 2016, "draws": 2016, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 2016, "immediate": 0, "style": 0, "shader": 2016},
        5: {"batched": 0, "draws": 0, "immediate": 2016, "style": 2016, "shader": 0, "uploads": 2016},
    },
    logs=["world vertex buffer: 2016 surfaces", "shader path (126 lightmap pages x 4 style slots)"],
    same=[(1, 2), (2, 3)],
)
def world_buckets_collide(s: Scene) -> None:
    """buckets of two textures whose numbers are 377 apart on each of 126 pages: the hash of (texture, page) puts a
    bucket of one where a bucket of the other is, so the search for a bucket (in the set of the page program
    (r_worldshader 0) and in the world shader's) goes past buckets of another texture; 2,016 buckets, 2,016 draws, as
    without the collisions"""
    room(s, "gen_t3_bkcollide")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(STYLED))
