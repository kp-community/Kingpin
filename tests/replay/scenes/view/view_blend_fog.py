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
def view_blend_fog(s: Scene) -> None:
    """the screen blend under the map's fog (density 0.01: the blend's quad, 10 units from the eye, takes a tenth of
    the fog's colour): the tint (0, 0.4, 1, 0.4), then the fire overlay of a burning blend"""
    s.begin("gen_rooms")
    s.sky("gen")
    s.x("SetEnvironmentMap 0.01 0.5,0.4,0.3 0.002 0.3,0.3,0.4")
    s.end()
    s.frame({**EYE, "blend": (0, 0.4, 1, 0.4)}, twod=caption("blue tint under fog"))
    s.frame({**EYE, "blend": (1, 0.6, 0.1, 0.3)}, twod=caption("fire overlay under fog"))
