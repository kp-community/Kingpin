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
def ent_parts_on_off(s: Scene) -> None:
    """every sub-object hidden, none hidden, part skins without has_parts (ignored) and with it"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.model_skin(two, "models/gen/twobox_b.tga")
    green = (1, 1, 1, 1, 1, 1, 1, 1)
    e: list[Entity] = [
        {"model": two, "origin": (180, 180, 0), "has_parts": 1, "invisible_objects": 255},
        {"model": two, "origin": (180, 140, 0), "has_parts": 1, "invisible_objects": 0},
        {"model": two, "origin": (180, 100, 0), "has_parts": 0, "skinnum_parts": green},
        {"model": two, "origin": (180, 60, 0), "has_parts": 1, "skinnum_parts": green},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("all hidden, none hidden, part skins off (red), on (green)"))
