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

CAPTION = "a map with no visibility: every tile is seen"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "immediate": 64, "style": 64},
        2: {"batched": 64, "draws": 2, "immediate": 0, "style": 0},
    },
    logs=["world vertex buffer: 64 surfaces"],
    same=[(1, 2)],
)
def world_vis_none(s: Scene) -> None:
    """a map with no visibility lump: the renderer marks every leaf, and every tile is drawn"""
    room(s, "gen_t3_novis")
    s.frame(VIEW, twod=caption(CAPTION))
    s.frame(VIEW, twod=caption(CAPTION))
