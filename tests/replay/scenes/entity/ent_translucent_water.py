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

from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

# room B above its water (z 24), looking down into it
ABOVE_WATER: View = {"org": (280, 128, 90), "ang": (30, 0, 0)}


@scene("picture", [2])
def ent_translucent_water(s: Scene) -> None:
    """translucent models under room B's translucent water (warped faces) and above it"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    models: list[Entity] = [
        {"model": two, "origin": (380, 100, 30), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # above the water
        {"model": two, "origin": (400, 150, -12), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # under the water
    ]
    for _ in range(2):
        s.frame(ABOVE_WATER, models, twod=caption("the model under the water drawn before it, the one above after"))
