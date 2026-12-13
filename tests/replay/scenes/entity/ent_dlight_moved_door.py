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

import math

from gen.scene import Entity, Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2, 3, 4, 5, 6])
def ent_dlight_moved_door(s: Scene) -> None:
    """a red dynamic light 20 units in front of the map's door (inline model *1), with the door where the map has it,
    moved sideways and turned: the light is on the door's face each time, with the fixed-function and the world shader
    lighting"""
    (door,), _ = room(s, models=["*1"])
    for shader in ("0", "1"):
        s.cvar("r_worldshader", shader)
        for move, turn in [(0, 0), (40, 0), (0, 10)]:
            # the door's face towards the view (x = 248) is centred on (248, 128, 48) in the door's own space:
            # the entity turns it about its origin, then moves it
            yaw = math.radians(turn)
            face = (248 * math.cos(yaw) - 128 * math.sin(yaw), 248 * math.sin(yaw) + 128 * math.cos(yaw) + move)
            away = (-math.cos(yaw), -math.sin(yaw))
            light = ((face[0] + 20 * away[0], face[1] + 20 * away[1], 48), (1, 0.2, 0.1), 120.0)
            e: list[Entity] = [{"model": door, "origin": (0, move, 0), "angles": (0, turn, 0)}]
            text = f"door moved {move}, turned {turn}; red light on its face; world shader {shader}"
            s.frame(EYE, e, dlights=[light], twod=caption(text))
