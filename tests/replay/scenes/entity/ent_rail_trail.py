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

RF2_TRAIL_BEAM, RF2_TRAIL_FLARE = 1 << 16, 1 << 17
REFEX_HOST_ENTITY_ANIM, REFEX_HOST_TRAIL_FX = 1, 2


def rgb(r: int, g: int, b: int) -> int:
    return r | g << 8 | b << 16


@scene("picture", [2], caps=REFEX_HOST_ENTITY_ANIM | REFEX_HOST_TRAIL_FX)
def ent_rail_trail(s: Scene) -> None:
    """the railgun's trail as the engine sends it: three strips (the first beam's, a third of the way through its fade,
    and its last moment, alpha and width as the engine gives them) with a flare at each end, lying on the floor,
    on the wall and tilted, one of them dark, and a plain laser beside them"""
    room(s)
    trail: Entity = {"model": "0", "flags": RF_BEAM | RF_TRANSLUCENT}
    e: list[Entity] = [
        {
            **trail,
            "renderfx2": RF2_TRAIL_BEAM,
            "origin": (140, 176 - 56 * k, 8),
            "oldorigin": (200, 196 - 56 * k, 112),
            "skinnum": rgb(255, 57, 57) if k == 0 else rgb(255, 255, 0) if k == 1 else rgb(60, 120, 255),
            "alpha": (1.0, 0.7, 0.1)[k],
            "scale": (2.5, 3.0, 4.75)[k],
        }
        for k in range(3)
    ]
    flares = [
        ((200, 196, 112), (-0.8, 0.0, -0.6), rgb(255, 57, 57), 1.0, 4.0),
        ((200, 140, 112), (-1.0, 0.0, 0.0), rgb(255, 255, 0), 0.7, 5.6),
        ((200, 84, 112), (-0.577, 0.577, 0.577), rgb(60, 120, 255), 0.4, 3.0),
        ((120, 40, 8), (0.0, 0.0, 1.0), rgb(64, 14, 14), 0.3, 2.0),
    ]
    for origin, normal, colour, alpha, size in flares:
        e.append(
            {
                **trail,
                "renderfx2": RF2_TRAIL_FLARE,
                "origin": origin,
                "oldorigin": normal,
                "skinnum": colour,
                "alpha": alpha,
                "scale": size,
            }
        )
    e.append(
        {**trail, "origin": (110, 100, 30), "oldorigin": (110, 30, 100), "frame": 8, "skinnum": 0x6F, "alpha": 0.5}
    )
    for _ in range(2):
        s.frame(EYE, e, twod=caption("rail: strips red, yellow, blue; four flares; laser"))
