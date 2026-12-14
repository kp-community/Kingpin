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
def ent_skins(s: Scene) -> None:
    """skinnum 0, 1 and out of range, and a skin set on the entity, on the two-skin model"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    orange = s.skin("models/gen/md3only.tga")
    e: list[Entity] = [
        {"model": two, "origin": (180, 180, 0), "skinnum": 0},
        {"model": two, "origin": (180, 140, 0), "skinnum": 1},
        {"model": two, "origin": (180, 100, 0), "skinnum": 7},
        {"model": two, "origin": (180, 60, 0), "skinnum": 1, "skin": orange},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("skin 0 red, 1 green, 7 (out of range), set: orange"))
