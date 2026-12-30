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

# from room A, right of the door (y is left) and above its middle: the door's faces towards room A and towards y = 0,
# and the warped panel in front of the face towards room A
VIEW: View = {"org": (150, 40, 80), "ang": (15, 35, 0)}


@scene("picture", "marked", same=[(1, 2)])
def ent_door_after_warp(s: Scene) -> None:
    """the door (model *1) with a warped panel in front of it, on two texture units: 1 the panel is the model's first
    face (gen_doorwarp_first), 2 its last (gen_doorwarp_last). The door's faces drawn after the panel keep their texture
    and lightmap, so the two frames must be equal. Both are drawn at the same time (dt), so the panel's warp is the
    same in both"""
    for mapname, dt in (("gen_doorwarp_first", 0.1), ("gen_doorwarp_last", 0.0)):
        (door,), _ = room(s, mapname, models=["*1"])
        s.frame(VIEW, [{"model": door}], dt=dt, twod=caption("door textured and lit, warped panel in front"), shot=True)
