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

CAPTION = "overlay refused: the tiles draw, no overlay quads"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "immediate": 4032, "overlay": 0},
        2: {"batched": 4032, "draws": 126, "immediate": 0, "overlay": 0},
    },
    refuses="more than 128",
    logs=[
        "shader path (126 lightmap pages x 4 style",
        "the map has 126 lightmap pages and the overlay 2: more than 128",
    ],
)
def world_overlay_129(s: Scene) -> None:
    """a map of 126 lightmap pages with a map overlay of two would have 129: the overlay is refused as a whole and the
    map draws without it, on the fixed-function path"""
    room(s, "gen_t3_ovl129")
    for _ in range(2):
        s.frame(VIEW, twod=caption(CAPTION))
