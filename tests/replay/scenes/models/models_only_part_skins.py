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
from scenes.common import EYE, caption, room, scene


@scene("picture", [2])
def models_only_part_skins(s: Scene) -> None:
    """the models of models_replacement_only (X.md3 alone, X.glb alone) drawn with part skins and a model skin, as a
    weapon is: each draws its own images, not the missing-texture image"""
    (md3, glb), _ = room(s, models=["models/gen/md3only.mdx", "models/gen/glbonly.mdx"])
    s.model_skin(md3, "models/gen/twobox_b.tga")
    s.model_skin(glb, "models/gen/twobox_b.tga")
    skins = (1, 0, 0, 0, 0, 0, 0, 0)
    e: list[Entity] = [
        {"model": md3, "origin": (180, 160, 0), "angles": (0, 30, 0), "has_parts": 1, "skinnum_parts": skins},
        {"model": glb, "origin": (180, 96, 0), "angles": (0, 30, 0), "has_parts": 1, "skinnum_parts": skins},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("part skins on md3 only and glb only: orange post, green and white block"))
