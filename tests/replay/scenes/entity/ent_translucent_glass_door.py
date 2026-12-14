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
def ent_translucent_glass_door(s: Scene) -> None:
    """a glass door (inline model *1, translucent faces) moved and turned by its entity, with translucent models in
    front of it and behind it"""
    (door, two), _ = room(s, "gen_glassdoor", models=["*1", "models/gen/twobox.mdx"])
    glass: list[Entity] = [
        {"model": two, "origin": (150, 60, 0), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # in front of the door
        {"model": door, "origin": (-70, -40, 0), "angles": (0, 20, 0)},
        {"model": two, "origin": (330, 70, 0), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # behind the wall and the door
        {"model": two, "origin": (120, 76, 0), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # between the door and the eye
    ]
    for _ in range(2):
        s.frame(EYE, glass, twod=caption("glass door moved 70, 40 and turned 20; models in front of and behind it"))
