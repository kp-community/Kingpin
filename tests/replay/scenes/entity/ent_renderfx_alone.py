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
from scenes.common import EYE, RF2_MODULUS_FRAME, RF2_PASSALPHA, RF2_PASSLIGHT, RF_DIMLIGHT, caption, room, scene


@scene("picture", [2])
def ent_renderfx_alone(s: Scene) -> None:
    """RF_DIMLIGHT, RF2_PASSLIGHT at levels 8 and 31, RF2_PASSALPHA, and frame 12 with and without RF2_MODULUS_FRAME"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    e: list[Entity] = [
        {"model": two, "flags": RF_DIMLIGHT},
        {"model": two, "renderfx2": RF2_PASSLIGHT | 8},
        {"model": two, "renderfx2": RF2_PASSLIGHT | 31},
        {"model": two, "renderfx2": RF2_PASSALPHA, "alpha": 0.4},
        {"model": two, "renderfx2": RF2_MODULUS_FRAME, "frame": 12, "oldframe": 12},
        {"model": two, "frame": 12, "oldframe": 12},
    ]
    for k, ent in enumerate(e):
        ent["origin"] = (180, 200 - 34 * k, 0)
    for _ in range(2):
        s.frame(EYE, e, twod=caption("dim, pass 8, pass 31, passalpha, frame 12: wrapped, reset"))
