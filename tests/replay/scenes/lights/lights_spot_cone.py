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

from gen.lightsroom import enter, show, spot
from gen.scene import Scene
from scenes.common import BELOW_CAPTION, scene

WHITE = (1.0, 1.0, 1.0)
ORIGIN = (100.0, 150.0, 170.0)  # over the clear floor on the eye's side of the panes, out of the pillar's way
AHEAD = (230.0, 150.0, 0.0)
AIMED_LEFT = (230.0, 330.0, 0.0)


@scene(
    "picture",
    "marked",
    differ=[(2, 3, BELOW_CAPTION), (3, 4, BELOW_CAPTION), (5, 6, BELOW_CAPTION), (6, 7, BELOW_CAPTION)],
)
def lights_spot_cone(s: Scene) -> None:
    """gen_lights, a spot light over the clear floor on the eye's side of the panes. 1: no light. 2: a narrow
    cone (20 degrees): a small oval on the floor. 3: a wide cone (100 degrees): a large, soft-edged pool. 4: a
    cone of 50 whose inner cone is as wide (a hard edge). 5: the same cone with an inner cone of 5 (the light
    fades from the middle to the edge). 6: the soft spot turned to the left (its oval moves to y 330). The frame
    numbers of the counts and the pairs are one past the numbers here (frame 1 is the warm-up)"""
    enter(s)
    show(s, "no light")
    show(s, "narrow cone, 20 degrees", [spot(ORIGIN, AHEAD, WHITE, 500.0, (20.0, 12.0))])
    show(s, "wide cone, 100 degrees", [spot(ORIGIN, AHEAD, WHITE, 500.0, (100.0, 60.0))])
    show(s, "cone 50, inner 50: a hard edge", [spot(ORIGIN, AHEAD, WHITE, 500.0, (50.0, 50.0))])
    show(s, "cone 50, inner 5: a soft edge", [spot(ORIGIN, AHEAD, WHITE, 500.0, (50.0, 5.0))])
    show(s, "the soft spot turned to the left", [spot(ORIGIN, AIMED_LEFT, WHITE, 500.0, (50.0, 5.0))])
