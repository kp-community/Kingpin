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
def retail_actors_parts(s: Scene) -> None:
    """a thug's sub-objects (seven on the body and legs): whole; with pain skins per sub-object (skinnum_parts 1 and
    2, the SKINp1 and SKINp2 skins); with sub-objects hidden (invisible_objects); and with a fedora as a fourth part"""
    s.begin("kpdm1")
    thug = actor(s, "thug")
    hat = s.model("models/actors/thug/fedora.mdx")
    s.model_skin(hat, "001")
    map_end(s, "st")
    hurt: Entity = {"skinnum_parts": (1, 2, 1, 2, 1, 2, 1, 2)}
    hidden: Entity = {"invisible_objects": 0x0A}
    ents = [
        *person(thug, (-170, 1456, 280)),
        *person(thug, (-170, 1408, 280), more=hurt),
        *person(thug, (-170, 1360, 280), more=hidden),
        *person([*thug, hat], (-170, 1312, 280)),
    ]
    for _ in range(2):
        s.frame(KPDM1_STREET, ents, twod=caption("whole, pain skins, parts hidden, fedora"))
