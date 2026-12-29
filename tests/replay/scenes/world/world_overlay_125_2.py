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

CAPTION = "overlay of two quads, left and right, on 125 + 2 pages"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "immediate": 0, "shader": 4004, "draws": 127, "overlay": 4},
        2: {"batched": 0, "immediate": 0, "shader": 4004, "draws": 127, "overlay": 4},
    },
    logs=["shader path (125 lightmap pages + 2 of the map overlay x 4 style slots)"],
)
def world_overlay_125_2(s: Scene) -> None:
    """a map of 125 lightmap pages with a map overlay of two: 126 and 127 are the overlay's pages, 127 in all besides
    the dynamic one, 128 with it: accepted, every surface (4,000 tiles and the quads' four triangles) on the world
    shader, in 127 draws"""
    room(s, "gen_t3_ovl125_2")
    for _ in range(2):
        s.frame(VIEW, twod=caption(CAPTION))
