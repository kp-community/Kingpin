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

PIC = (
    "/pics/gen_cross.pcx"  # small enough for the 2D scrap texture, which has the number after the last lightmap page's
)
CAPTION = "overlay quad in the middle on 126 + 1 pages, the cross is a 2D picture"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "immediate": 0, "shader": 4034, "draws": 127, "overlay": 2},
        2: {"batched": 0, "immediate": 0, "shader": 4034, "draws": 127, "overlay": 2},
    },
    logs=["shader path (126 lightmap pages + 1 of the map overlay x 4 style slots)"],
)
def world_overlay_128(s: Scene) -> None:
    """a map of 126 lightmap pages with a map overlay of one: 128 lightmap pages in all, the most there are, the
    overlay's page the last one, number 127; a picture from the 2D scrap texture is drawn in the same frame, so the
    last lightmap page's texture number and the scrap's (the one after it) are both in use. The overlay puts the map on
    the world shader from its first frame, which takes every surface (4,032 tiles and the quad's two triangles), as
    nothing on that path brings a surface's cached light up to date, in 127 draws, one for each page"""
    room(s, "gen_t3_ovl128", pics=[PIC])
    for _ in range(2):
        s.frame(VIEW, twod=[*caption(CAPTION), f'DrawPic 304 224 "{PIC}"'])
