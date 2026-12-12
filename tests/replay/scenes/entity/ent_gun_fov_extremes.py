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


@scene("picture", [1, 2, 3, 4])
def ent_gun_fov_extremes(s: Scene) -> None:
    """a view weapon drawn with gun_fov_y 0 and negative (the view's fov is used), 20 and 150"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    gun = view_weapon(two)
    for fov, text in (
        (0.0, "gun_fov_y 0: as fov_y"),
        (-30.0, "gun_fov_y -30: as fov_y"),
        (20.0, "gun_fov_y 20: a large weapon"),
        (150.0, "gun_fov_y 150: a small weapon"),
    ):
        s.frame(EYE, [gun], gun_fov_y=fov, twod=caption(text))
