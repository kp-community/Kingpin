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
ALL = "left to right: A, a 699051-triangle block, C, then backdrop"
CUT = "the block and C are not drawn: the clear colour shows there"


@scene(
    "picture",
    [1, 2, 3, 4],
    counts={
        1: {"batched": 0, "immediate": 2805, "style": 2805},
        2: {"batched": 2805, "draws": 7, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 7, "immediate": 0, "style": 0, "shader": 2805},
        4: {"batched": 0, "draws": 0, "immediate": 2805, "style": 2805, "shader": 0},
    },
    logs=["world vertex buffer: 2805 surfaces, 704677 vertices"],
)
def world_ibo_cut(s: Scene) -> None:
    """a bucket of 699,051 triangles, 8,388,612 bytes of indices, more than the 8 MB stream: the renderer neither draws
    that bucket nor any after it (C), with no message, and the first seven draws are all there are, on the
    fixed-function path and on the world shader; a tile drawn at once (the changed style, the fixed-function path) is
    not batched and is drawn. The frames clear to the clear colour, so that where nothing is drawn it shows"""
    room(s, "gen_t3_ibo_cut")
    s.cvar("gl_clear", "1")
    s.frame(VIEW, twod=caption(ALL))
    s.frame(VIEW, twod=caption(CUT))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption(CUT))
    s.cvar("r_worldshader", "0")
    s.frame(VIEW, styles=HALF, twod=caption(ALL))
