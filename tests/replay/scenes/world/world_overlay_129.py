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

CAPTION = "overlay of two quads on 126 + 2 pages: loaded"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "immediate": 0, "shader": 4036, "draws": 128, "overlay": 4},
        2: {"batched": 0, "immediate": 0, "shader": 4036, "draws": 128, "overlay": 4},
    },
    logs=["shader path (126 lightmap pages + 2 of the map overlay x 4 style slots)"],
)
def world_overlay_129(s: Scene) -> None:
    """a map of 126 lightmap pages with a map overlay of two: 129 pages with the dynamic one, past the original game's
    128, which the page tables now hold: the overlay loads, and every surface (4,032 tiles and the quads' four
    triangles) is on the world shader, in 128 draws"""
    room(s, "gen_t3_ovl129")
    for _ in range(2):
        s.frame(VIEW, twod=caption(CAPTION))
