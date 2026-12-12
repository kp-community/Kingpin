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
from scenes.common import EYE, caption, room, scene, view_weapon


@scene("picture", [1], caps=0, api="retail")
def ent_gun_fov_retail(s: Scene) -> None:
    """a view weapon through the original engine's interface, whose refdef has no gun_fov_y: the view's fov is used"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.frame(EYE, [view_weapon(two)], twod=caption("original interface, no gun_fov_y: as fov_y"))
