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
from scenes.common import EYE, RF_TRANSLUCENT, caption, room, scene, view_weapon


@scene("picture", [1])
def ent_weapon_translucent(s: Scene) -> None:
    """a see-through view weapon (alpha 0.5, as the client sends it with cl_gunalpha 0.5) in front of a translucent
    model: both are drawn after the opaque world, the weapon last, with its depth hack and its own projection"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    gun: Entity = {**view_weapon(two), "alpha": 0.5}
    gun["flags"] |= RF_TRANSLUCENT
    behind: Entity = {"model": two, "origin": (110, 120, 30), "flags": RF_TRANSLUCENT, "alpha": 0.6}
    s.frame(EYE, [gun, behind], twod=caption("view weapon at alpha 0.5 over a translucent model and the wall"))
