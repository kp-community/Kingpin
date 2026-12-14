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

from gen.scene import Entity, Scene
from scenes.common import EYE, RF_BEAM, RF_TRANSLUCENT, caption, room, scene


@scene("picture", [2])
def ent_beam(s: Scene) -> None:
    """beams as the engine sends them (RF_BEAM, alone and with RF_TRANSLUCENT) in four colours and two widths, and
    two that draw nothing (diameter 0, oldorigin at the origin)"""
    room(s)
    beam: Entity = {"model": "0", "alpha": 0.3}
    flags = (RF_BEAM, RF_BEAM, RF_BEAM | RF_TRANSLUCENT, RF_BEAM | RF_TRANSLUCENT)
    e: list[Entity] = [
        {
            **beam,
            "flags": flags[k],
            "origin": (140, 176 - 40 * k, 8),
            "oldorigin": (200, 196 - 40 * k, 112),
            "frame": (4, 16)[k % 2],
            "skinnum": (0x0F, 0x9F, 0x6F, 0xDF)[k],
        }
        for k in range(4)
    ]
    e += [
        {**beam, "flags": RF_BEAM, "origin": (120, 40, 20), "oldorigin": (120, 216, 20), "frame": 0, "skinnum": 0x0F},
        {**beam, "flags": RF_BEAM, "origin": (120, 128, 40), "oldorigin": (120, 128, 40), "frame": 16, "skinnum": 0x9F},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("beams: red 4, green 16, blue 4, yellow 16 wide"))
