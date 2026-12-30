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


@scene("picture", [1, 2, 3], differ=[(1, 2, (0, 192, 256, 288)), (1, 3, (0, 12, 640, 480))])
def view_map_without_lighting(s: Scene) -> None:
    """a map compiled without lighting (an empty lighting lump, its faces keep their styles and offset 0): it loads,
    and its faces draw without lightmaps, fully bright; then with a dynamic light, then with light painted on it"""
    room(s, "gen_unlit")
    light = [((220, 40, 72), (1.0, 0.8, 0.2), 120.0)]
    paint = [((255, 40, 72), 24.0, (1.0, 1.0, 0.1, 0.1))]
    s.frame(EYE, twod=caption("no lighting: fully bright"))
    s.frame(EYE, dlights=light, twod=caption("a dynamic light"))
    s.frame(EYE, lightpaints=paint, twod=caption("light painted"))
