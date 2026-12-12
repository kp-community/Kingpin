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


@scene("picture", [2])
def ent_weapon_depthhack_gunfov(s: Scene) -> None:
    """a view weapon (weapon model, depth hack, minimum light) drawn with its own vertical fov (gun_fov_y 40 against
    73.7)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    gun = view_weapon(two)
    s.frame(EYE, [gun], twod=caption("view weapon, gun_fov_y = fov_y"))
    s.frame(EYE, [gun], gun_fov_y=40.0, twod=caption("view weapon drawn with gun_fov_y 40"))
