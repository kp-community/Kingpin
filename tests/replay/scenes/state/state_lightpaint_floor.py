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

from gen.scene import Lightpaint, Scene
from scenes.common import EYE, caption, room, scene


@scene(
    "picture",
    [1, 2, 6],
    same=[(2, 6, (384, 96, 448, 160))],
    differ=[(1, 2, (192, 96, 288, 192)), (1, 2, (352, 96, 416, 192)), (2, 6, (192, 96, 288, 192))],
)
def state_lightpaint_floor(s: Scene) -> None:
    """light paint on the wall in front of room A: one patch darkens it five frames over and stays a quarter of the
    wall's own light, not black; a second patch beside it lights it (a patch is painted into the lightmap, so it
    stays)"""
    room(s)
    dark: Lightpaint = ((240, 150, 56), 40.0, (-1.0, 1.0, 1.0, 1.0))
    bright: Lightpaint = ((240, 100, 56), 40.0, (0.8, 1.0, 0.4, 0.2))
    s.frame(EYE, twod=caption("no light paint yet"))
    s.frame(EYE, lightpaints=[dark, bright], twod=caption("left: darkened once; right: lit"))
    for _ in range(3):
        s.frame(EYE, lightpaints=[dark])
    s.frame(EYE, lightpaints=[dark], twod=caption("darkened five times: a quarter of the light, not black"))
