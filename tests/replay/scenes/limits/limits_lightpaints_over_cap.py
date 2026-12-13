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
from scenes.common import EYE, room, scene


@scene("survive")
def limits_lightpaints_over_cap(s: Scene) -> None:
    """48 lightpaints, more than the engine's buffer of 32: the renderer loops num_lightpaints"""
    room(s)
    lp = [((40 + (k % 8) * 28, 20 + (k // 8) * 36, 4), 14.0, (1.0, 1.0, 0.4, 0.2)) for k in range(48)]
    for _ in range(2):
        s.frame(EYE, lightpaints=lp)
