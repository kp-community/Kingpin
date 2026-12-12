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

from gen.scene import Scene
from scenes.common import KPDM1_STREET, actor, caption, map_end, person, scene


@scene("picture", [2], game="retail", api="retail")
def retail_original_interface(s: Scene) -> None:
    """the original engine's interface on the original data: connected through GetRefAPI (tables by value on x86, at
    retail level through GetRefAPIEx on x64), the refdef_t without gun_fov_y and the entities ending at a no-access
    page (kpreplay --guard, their anim bytes set to 0xFFFF): kpdm1's street with a thug and a runt"""
    s.begin("kpdm1")
    thug = actor(s, "thug")
    runt = actor(s, "runt")
    map_end(s, "st")
    ents = [*person(thug, (-200, 1424, 280)), *person(runt, (-200, 1344, 280))]
    for _ in range(2):
        s.frame(KPDM1_STREET, ents, twod=caption("original interface: thug and runt in kpdm1"))
