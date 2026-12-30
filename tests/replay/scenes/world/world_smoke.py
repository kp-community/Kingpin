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

CAPTION = "8 x 8 tiles, top and bottom rows cut off: no tile beside its own colour"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 64, "style": 64},
        2: {"batched": 64, "draws": 2, "immediate": 0, "style": 0},
        3: {"batched": 64, "draws": 2, "immediate": 0, "style": 0},
    },
    logs=["world vertex buffer: 64 surfaces", "world lighting: shader path (2 lightmap pages x 4 style slots)"],
    same=[(2, 3)],
)
def world_smoke(s: Scene) -> None:
    """a map of 64 tiles on two lightmap pages: the first frame of a map rebuilds every surface's lightmap (the light
    style it was built with is not the frame's), then plain surfaces are batched by (texture, page), on the
    page program (r_worldshader 0) and on the world shader alike, so those two frames are the same"""
    room(s, "gen_t3_smoke")
    s.frame(VIEW, twod=caption(CAPTION))
    for shader in ("0", "1"):
        s.cvar("r_worldshader", shader)
        s.frame(VIEW, twod=caption(CAPTION))
