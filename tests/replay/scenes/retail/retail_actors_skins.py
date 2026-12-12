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
from scenes.common import KPDM1_STREET, actor, caption, map_end, person, scene


@scene("picture", [2], game="retail")
def retail_actors_skins(s: Scene) -> None:
    """four characters of the original game in kpdm1's street, each part (head, body, legs) its own entity with
    has_parts: a thug in skin set 001, a thug in skin set 002 (skinnum_parts 3: the second set registered on the same
    models), a runt and a woman (bitch)"""
    s.begin("kpdm1")
    thug = actor(s, "thug", ("001", "002"))
    runt = actor(s, "runt")
    bitch = actor(s, "bitch")
    map_end(s, "st")
    second: Entity = {"skinnum_parts": (3,) * 8}
    ents = [
        *person(thug, (-170, 1456, 280)),
        *person(thug, (-170, 1408, 280), more=second),
        *person(runt, (-170, 1360, 280)),
        *person(bitch, (-170, 1312, 280)),
    ]
    for _ in range(2):
        s.frame(KPDM1_STREET, ents, twod=caption("thug 001, thug 002, runt, bitch"))
