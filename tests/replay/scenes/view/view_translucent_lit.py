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

from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2, 3], differ=[(1, 2, (576, 32, 640, 192)), (1, 3, (416, 96, 512, 192))])
def view_translucent_lit(s: Scene) -> None:
    """the window pane (translucent, with a lightmap): at the texture's own brightness, then lit by a dynamic light
    in room A, then with a red-yellow light painted on it"""
    room(s)
    light = [((220, 40, 72), (1.0, 0.8, 0.2), 120.0)]
    paint = [((255, 40, 72), 24.0, (1.0, 1.0, 0.1, 0.1))]
    s.frame(EYE, twod=caption("window: no light on it"))
    s.frame(EYE, dlights=light, twod=caption("a dynamic light beside the window"))
    s.frame(EYE, lightpaints=paint, twod=caption("light painted on the window"))
