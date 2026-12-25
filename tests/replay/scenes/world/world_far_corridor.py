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
from scenes.common import caption, fov_y, room, scene

# gen_wide: the corridor from x -40,000 to 40,000 under a sky ceiling, seen from near its x = -40,000 end along +x
NEAR_END: View = {"org": (-39000, 128, 128), "ang": (0, 0, 0)}
NARROW = 2.0  # the field of view that makes the far end, 79,000 units away, about 60 pixels wide


@scene("picture", "marked")
def world_far_corridor(s: Scene) -> None:
    """the far plane and the sky box follow the map's size: gen_wide's diagonal is about 80,000 units, so its sky box
    is about 80,064 units from the view to each side and the far plane about 140,000 away. From x = -39,000 along the
    corridor: at fov 90 the corridor to its vanishing point; at fov 2 its far end wall, 79,000 units away, with the
    pillars against its y = 0 wall every 2,048 units, all drawn in front of the sky"""
    room(s, "gen_wide")
    s.frame(NEAR_END, twod=caption("the corridor to its far end"), shot=True)
    s.frame(
        {**NEAR_END, "fov_x": NARROW, "fov_y": fov_y(NARROW)},
        twod=caption("the far end wall, 79,000 units away"),
        shot=True,
    )
