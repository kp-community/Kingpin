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

import math

from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [2], order=4)
def limits_dlights_32(s: Scene) -> None:
    """32 dynamic lights (MAX_DLIGHTS), in a ring on the floor and walls, around one model"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    dl = [
        (
            (128 + 90 * math.cos(k * 0.196), 128 + 90 * math.sin(k * 0.196), 16 + (k % 4) * 24),
            tuple(float(k % 3 == c) for c in range(3)),
            120.0,
        )
        for k in range(32)
    ]
    for _ in range(2):
        s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], dlights=dl, twod=caption("32 dynamic lights in a ring"))
