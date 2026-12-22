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


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "draws": 2048, "immediate": 1, "style": 1, "shader": 2048, "uploads": 1},
        2: {"batched": 1, "draws": 2049, "immediate": 0, "style": 0, "shader": 2048},
    },
    logs=["world vertex buffer: 2049 surfaces"],
)
def world_buckets_props(s: Scene) -> None:
    """2,049 (texture, page) pairs whose textures have a .props that changes the lighting colour, so every tile is
    on the world shader's second set (the PROPS program) whatever its light: that set holds 2,048 buckets, and the
    tile of the 2,049th pair is refused and drawn the fixed-function way, at once the first frame (its lightmap
    rebuilt), batched the next"""
    s.cvar("r_worldshader", "1")
    room(s, "gen_t3_bkprops")
    s.frame(VIEW, twod=caption("2049 tiles with a .props: the last drawn at once"))
    s.frame(VIEW, twod=caption("the same: the last tile batched"))
