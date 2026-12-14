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

RF2_TRAIL_BEAM = 1 << 16


@scene("picture", [2], caps=0)
def ent_rail_trail_without_caps(s: Scene) -> None:
    """a host that does not declare REFEX_HOST_TRAIL_FX: the renderer ignores the rail trail bit, so the entity that has
    it draws as the plain beam (colour from the palette index, diameter from frame) the entity beside it is"""
    room(s)
    beam: Entity = {
        "model": "0",
        "flags": RF_BEAM | RF_TRANSLUCENT,
        "frame": 8,
        "skinnum": 0x6F,
        "alpha": 0.5,
        "scale": 4.0,
    }
    e: list[Entity] = [
        {**beam, "renderfx2": RF2_TRAIL_BEAM, "origin": (140, 176, 8), "oldorigin": (200, 196, 112)},
        {**beam, "origin": (140, 136, 8), "oldorigin": (200, 156, 112)},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("pairs must match: bit set | not set"))
