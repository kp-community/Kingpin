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
from scenes.common import EYE, caption, scene


@scene("picture", [2])
def ent_skin_replacements(s: Scene) -> None:
    """skins whose original TGA has a replacement: a hires/ TGA (blue), a hires/ PNG (green) and a PNG beside it
    (yellow), the first registered while the map loads and the others once it runs"""
    s.begin("gen_rooms")
    (box,) = (s.model("models/gen/box.md2"),)
    a = s.skin("models/gen/hskin_a.tga")
    s.sky("gen")
    s.end()
    b = s.skin("models/gen/hskin_b.tga")
    c = s.skin("models/gen/hskin_c.tga")
    e: list[Entity] = [
        {"model": box, "origin": (180, 150, 0), "skin": a},
        {"model": box, "origin": (180, 100, 0), "skin": b},
        {"model": box, "origin": (180, 50, 0), "skin": c},
    ]
    for _ in range(3):
        s.frame(EYE, e, twod=caption("blue, green and yellow skins"))
