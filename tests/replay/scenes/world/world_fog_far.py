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

from gen.scene import Scene, View
from scenes.common import caption, room, scene

# gen_wide: the corridor from x -40,000 to 40,000 under a sky ceiling, pillars against its y = 0 wall every 2,048 units
NEAR_END: View = {"org": (-39000, 128, 128), "ang": (0, 0, 0)}  # near its x = -40,000 end, along +x
MIDDLE: View = {"org": (20000, 200, 96), "ang": (5, -30, 0)}  # x = 20,000, turned towards the pillars' wall
FOG = "SetEnvironmentMap 0.0006 0.55,0.6,0.7 0 0,0,0"  # grey-blue: half the colour at about 1,150 units


@scene("picture", [1, 2, 3], same=[(2, 3)])
def world_fog_far(s: Scene) -> None:
    """real fog (density 0.0006, grey-blue) on gen_wide, the corridor 80,000 units long: the fog of each pixel follows
    its depth in front of the eye, at coordinates up to 40,000; the sky is not fogged. Frame 1: along the corridor
    from near its x = -40,000 end, the walls and the floor fading into the fog colour, a pillar at the right edge.
    Frame 2: at x = 20,000, turned towards the pillars' wall: the next pillar about 500 units off, a quarter fogged,
    the corridor behind it fading; these faces are drawn for the first time, one at a time. Frame 3: the same view, the
    faces now from their buckets: the same picture"""
    room(s, "gen_wide")
    s.x(FOG)
    s.frame(NEAR_END, twod=caption("fog along the corridor from its end"))
    s.frame(MIDDLE, twod=caption("fog at x = 20,000, a pillar 500 units off"))
    s.frame(MIDDLE, twod=caption("fog at x = 20,000, a pillar 500 units off"))
