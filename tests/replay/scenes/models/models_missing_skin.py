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


@scene("picture", [2], refuses="hires/models/gen/hiresbad.mdx rejected")
def models_missing_skin(s: Scene) -> None:
    """a model whose skin file does not exist, beside the same shape with its skin (that model has a hires replacement
    that the renderer refuses, so it draws the original)"""
    (bad, good), _ = room(s, models=["models/gen/noskin.mdx", "models/gen/hiresbad.mdx"])
    e: list[Entity] = [
        {"model": bad, "origin": (180, 160, 0), "angles": (0, 30, 0)},
        {"model": good, "origin": (180, 96, 0), "angles": (0, 30, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("missing skin: the no-texture pattern; beside it the blue skin"))
