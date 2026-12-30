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

from gen.bsp import FAR_OFFSET
from gen.content import REFLECTION_SKY
from gen.formats import Point
from gen.scene import Light, Scene, View
from scenes.common import EYE, caption, room, scene


def far(p: Point) -> Point:
    """a point of the two rooms in gen_far_refl, which has them moved by FAR_OFFSET"""
    return (p[0] + FAR_OFFSET[0], p[1] + FAR_OFFSET[1], p[2] + FAR_OFFSET[2])


VIEW: View = {**EYE, "org": far(EYE["org"])}
LIGHT: Light = (far((236, 208, 48)), (0.4, 1.0, 0.4), 90.0)  # green, 20 units in front of the wall left of the doorway


@scene("picture", [1, 2, 3, 4])
def world_reflect_far(s: Scene) -> None:
    """the sky's window reflection (env/genreflwinrefl.tga, a yellow and blue checker) over gen_far_refl's shared wall,
    seen from room A: the two rooms 24,576 units along x, 16,384 against y and 4,096 up from the origin. The wall's
    faces on room A's side are opaque and reflect strongly (SURF_REFLECT_STRONG): the reflection is drawn over them at
    their own depth; the window's pane is translucent and reflects too. Frame 1: the map's fog (on, density 0). Frame
    2: real fog, grey-blue. Frame 3: no fog (gl_fog 0). Frame 4: no fog, a green light on the wall left of the
    doorway, drawn from the dynamic page under its reflection"""
    room(s, "gen_far_refl", sky=REFLECTION_SKY)
    s.frame(VIEW, twod=caption("reflecting wall and window far from the origin; fog of density 0"))
    s.x("SetEnvironmentMap 0.004 0.45,0.5,0.6 0 0,0,0")
    s.frame(VIEW, twod=caption("reflecting wall and window far from the origin; fog"))
    s.cvar("gl_fog", "0")
    s.frame(VIEW, twod=caption("reflecting wall and window far from the origin; fog off"))
    s.frame(VIEW, dlights=[LIGHT], twod=caption("reflecting wall and window far from the origin; a green light"))
