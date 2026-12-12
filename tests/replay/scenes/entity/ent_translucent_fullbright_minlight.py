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
from scenes.common import EYE, RF_FULLBRIGHT, RF_GLOW, RF_MINLIGHT, RF_TRANSLUCENT, caption, room, scene


@scene("picture", [2], order=1)
def ent_translucent_fullbright_minlight(s: Scene) -> None:
    """translucent (alpha 0.5 and 0), full-bright, minimum-light and dim entities side by side"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    e: list[Entity] = [{"model": two, "origin": (180, 196 - 34 * k, 0), "angles": (0, 30, 0)} for k in range(5)]
    e[0].update({"flags": RF_TRANSLUCENT, "alpha": 0.5})
    e[1].update({"flags": RF_TRANSLUCENT, "alpha": 0.0})
    e[2].update({"flags": RF_FULLBRIGHT})
    e[3].update({"flags": RF_MINLIGHT})
    e[4].update({"flags": RF_GLOW})
    for _ in range(2):
        s.frame(EYE, e, twod=caption("alpha 0.5, alpha 0 (not drawn), fullbright, minlight, glow"))
