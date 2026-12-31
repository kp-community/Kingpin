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
PLAIN = "left to right: A, a 349509-triangle block, a 349526-triangle block, C, then backdrop"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 2807, "style": 2807},
        2: {"batched": 2807, "draws": 11, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 11, "immediate": 0, "style": 0, "shader": 2807},
    },
    logs=["world vertex buffer: 2807 surfaces, 704667 vertices"],
)
def world_ibo_groups(s: Scene) -> None:
    """two large buckets either side of 4 MB of indices (349,525 triangles), the size of the groups the renderer once
    wrote its index stream in: the
    backdrop's seven buckets, A and a bucket of 349,509 triangles make 349,525 triangles (16 + 349,509), and the next
    bucket (349,526 triangles) is over 4 MB by itself; every bucket is one draw, eleven in all (C the last), on the page
    program (r_worldshader 0) and on the world shader"""
    room(s, "gen_t3_ibo_groups")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption(PLAIN))
