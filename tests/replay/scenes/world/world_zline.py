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

from gen.scene import Light, Scene, View
from scenes.common import EYE, caption, room, scene

# gen_chain: the room's node chain cut along x by 1,500 planes
FAR_END: View = {"org": (255.9, 128, 56), "ang": (10, 180, 0)}
LINE_KP_EXT = 1.0  # kp_ext[0] not zero: a line light, from the point kp_ext[1..3] through its origin to twice as far


@scene("picture", "marked")
def world_zline(s: Scene) -> None:
    """line lights (R_MarkSegment): on gen_chain from x 10 through x 130 to x 250 along the room's middle, so the
    segment crosses all 1,500 planes of the chain and its walk keeps each crossing pending; in gen_rooms a line from
    room A's floor corner up through room A, crossing the room's planes"""
    line: Light = ((130, 128, 64), (1.0, 0.5, 0.2), 200.0)
    room(s, "gen_chain")
    s.frame(
        FAR_END,
        dlights=[line],
        kp_ext=[(LINE_KP_EXT, 10, 128, 64)],
        twod=caption("a line light along the chain"),
        shot=True,
    )
    room(s)
    line2: Light = ((200, 128, 64), (1.0, 0.5, 0.2), 200.0)
    s.frame(
        EYE, dlights=[line2], kp_ext=[(LINE_KP_EXT, 10, 40, 30)], twod=caption("a line light across room a"), shot=True
    )
