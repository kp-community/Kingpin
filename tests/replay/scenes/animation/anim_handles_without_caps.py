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


@scene("picture", [2], caps=0, order=4)
def anim_handles_without_caps(s: Scene) -> None:
    """a host that does not declare REFEX_HOST_ENTITY_ANIM: non-zero anim bytes must be ignored. Two pairs: in each,
    an entity with an anim handle (1, then 7) and beside it the same entity without one; each pair must look the
    same"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    pairs = [(196, 1), (151, 0), (96, 7), (51, 0)]
    for _ in range(2):
        e: list[Entity] = [{"model": am, "origin": (180, y, 0), "frame": 5, "anim": h} for y, h in pairs]
        s.frame(EYE, e, twod=caption("pairs must match: anim handle 1 | none, 7 | none"))
