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
from scenes.common import EYE, RF_TRANSLUCENT, caption, room, scene


@scene("picture", [2])
def ent_alpha_extremes(s: Scene) -> None:
    """translucent entities with alpha 1, above 1, 0.25 and negative"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    alphas = (1.0, 1.5, 0.25, -0.5)
    e: list[Entity] = [
        {"model": two, "origin": (180, 186 - 40 * k, 0), "angles": (0, 30, 0), "flags": RF_TRANSLUCENT, "alpha": a}
        for k, a in enumerate(alphas)
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("alpha 1 and 1.5: solid; 0.25: faint; -0.5: not drawn"))
