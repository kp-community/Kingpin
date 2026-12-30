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
from scenes.common import EYE, caption, scene


@scene("picture", [1, 2])
def view_fire_blend(s: Scene) -> None:
    """a burning blend (1, 0.6, 0.1, 0.3) draws the fire overlay (sprites/firescreen.tga, which SetEnvironmentMap
    loads) over the view in place of the tint, its window of the picture moved at random each frame: the pictures hold
    while nothing drawn before the overlay in the scene takes another random number"""
    s.begin("gen_rooms")
    s.sky("gen")
    s.x("SetEnvironmentMap 0 0,0,0 0 0,0,0")
    s.end()
    for _ in range(2):
        s.frame({**EYE, "blend": (1, 0.6, 0.1, 0.3)}, twod=caption("fire overlay"))
