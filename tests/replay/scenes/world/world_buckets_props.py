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

PROPS = "2049 tiles with a .props: all through the shader"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "draws": 2049, "immediate": 0, "style": 0, "shader": 2049, "uploads": 0},
        2: {"batched": 0, "draws": 2049, "immediate": 0, "style": 0, "shader": 2049},
    },
    logs=["world vertex buffer: 2049 surfaces"],
    same=[(1, 2)],
)
def world_buckets_props(s: Scene) -> None:
    """2,049 (texture, page) pairs whose textures have a .props that changes the lighting colour, so every tile is
    on the world shader's second set (the PROPS program) whatever its light: that set has a bucket for every surface
    in the vertex buffer, so every tile is drawn through it, 2,049 draws, from the first frame"""
    s.cvar("r_worldshader", "1")
    room(s, "gen_t3_bkprops")
    s.frame(VIEW, twod=caption(PROPS))
    s.frame(VIEW, twod=caption(PROPS))
