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
def ent_shadows(s: Scene) -> None:
    """two overlapping MDX shadows (each pixel darkened once), an MD2's shadow, a translucent MDX's lighter shadow,
    and a model high above the floor with a fainter shadow"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    e: list[Entity] = [
        {"model": two, "origin": (150, 60, 24), "angles": (0, 0, 0)},
        {"model": two, "origin": (150, 76, 24), "angles": (0, 0, 0)},
        {"model": box, "origin": (150, 130, 24)},
        {"model": two, "origin": (150, 175, 24), "flags": RF_TRANSLUCENT, "alpha": 0.5},
        {"model": two, "origin": (150, 215, 80)},
    ]
    s.cvar("gl_shadows", "1")
    for _ in range(2):
        s.frame(EYE, e, twod=caption("overlapping shadows, md2, translucent, high"))
