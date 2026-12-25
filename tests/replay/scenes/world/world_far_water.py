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

# gen_farwater: a room from x 30,000 to 30,256 with a water floor, seen from its x = 30,000 end, looking down
ROOM_END: View = {"org": (30040, 128, 120), "ang": (30, 0, 0)}


@scene("picture", "marked")
def world_far_water(s: Scene) -> None:
    """the warped faces' range follows the map's bounds: gen_farwater's water floor lies at x 30,000 to 30,256, past
    the 16,384 units that range has at least, and is cut into its 64-unit pieces and drawn"""
    room(s, "gen_farwater")
    s.frame(ROOM_END, twod=caption("a water floor at x = 30,000"), shot=True)
