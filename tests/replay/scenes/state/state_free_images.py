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
from scenes.common import EYE, caption, room, scene


@scene("picture", "marked")
def state_free_images(s: Scene) -> None:
    """FreeImages between two registrations of the same map, as at a game change: the world, the model's skin and the
    pictures load again, the fonts stay"""
    pics = ["/pics/gen_panel.tga", "/pics/gen_cross.pcx"]
    twod = ['DrawPic 8 40 "/pics/gen_panel.tga"', 'DrawPic 80 40 "/pics/gen_cross.pcx"', "DrawChar 100 44 65"]
    (two,), _ = room(s, models=["models/gen/twobox.mdx"], pics=pics)
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], twod=[*caption("before FreeImages"), *twod], shot=True)
    s.x("FreeImages")
    (two,), _ = room(s, models=["models/gen/twobox.mdx"], pics=pics)
    s.frame(
        EYE, [{"model": two, "origin": (180, 128, 0)}], twod=[*caption("after it: the same picture"), *twod], shot=True
    )
