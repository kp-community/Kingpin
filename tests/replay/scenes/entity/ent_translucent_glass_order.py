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

from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

# room A's eye in front of the window (x 256, y 16..64, z 48..96), looking through it into room B
THROUGH_WINDOW: View = {"org": (30, 40, 70), "ang": (0, 0, 0)}


@scene("picture", [2])
def ent_translucent_glass_order(s: Scene) -> None:
    """translucent models behind and in front of the window's glass, and two in front that overlap listed near to far"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    # nearest first: the list is in the opposite order to the drawing
    glass: list[Entity] = [
        {"model": two, "origin": (110, 46, 52), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # nearest, over the next one
        {"model": two, "origin": (150, 32, 52), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # in front of the glass
        {"model": two, "origin": (320, 40, 52), "flags": RF_TRANSLUCENT, "alpha": 0.6},  # behind the glass
    ]
    for _ in range(2):
        text = "behind the glass drawn first, the glass, then the nearer two far to near"
        s.frame(THROUGH_WINDOW, glass, twod=caption(text))
