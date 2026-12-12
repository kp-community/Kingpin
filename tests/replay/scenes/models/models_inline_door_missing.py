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


@scene("picture", [2, 3], order=5)
def models_inline_door_missing(s: Scene) -> None:
    """the map's inline model (*1, the door) moved and turned by its entity; a model that does not exist (registered
    as NULL, drawn as the null-model marker)"""
    (door,), _ = room(s, models=["*1"])
    missing = s.missing_model("models/gen/nosuch.mdx")
    for n in range(3):
        e: list[Entity] = [
            {"model": door, "origin": (0, 40 * n, 0), "angles": (0, 10 * n, 0)},
            {"model": missing, "origin": (150, 128, 0)},
        ]
        s.frame(EYE, e, twod=caption(f"door moved {40 * n}, turned {10 * n}; missing model: null marker"))
