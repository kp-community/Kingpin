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
PLAIN = "left to right: A, a 699050-triangle block, C, then backdrop"


@scene(
    "picture",
    [1, 2, 3, 4, 5],
    counts={
        1: {"batched": 0, "immediate": 2805, "style": 2805},
        2: {"batched": 2805, "draws": 9, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 2805, "draws": 9, "immediate": 0, "style": 0, "shader": 0},
        4: {"batched": 0, "draws": 9, "immediate": 0, "style": 0, "shader": 2805},
        5: {"batched": 0, "draws": 9, "immediate": 0, "style": 0, "shader": 2805},
    },
    logs=["world vertex buffer: 2805 surfaces, 704676 vertices"],
    same=[(2, 3), (4, 5)],
)
def world_ibo_8mb(s: Scene) -> None:
    """a bucket of 699,050 triangles (8,388,600 bytes of indices, the most that fit in the 8 MB index stream the
    renderer once wrote each frame) between tiles A and C: every bucket is one draw from the index buffers made when the
    map loads, nine in all (the backdrop's six, A, the block, C), and the next frame draws the same; the same on the
    world shader"""
    room(s, "gen_t3_ibo_8mb")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption(PLAIN))
    s.frame(VIEW, styles=HALF, twod=caption(PLAIN))
