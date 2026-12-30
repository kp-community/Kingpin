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

from gen.scene import Scene, View
from scenes.common import EYE, caption, fov_y, room, scene


@scene("picture", [1, 2, 3], differ=[(1, 2, (0, 32, 640, 96)), (1, 2, (0, 352, 640, 480)), (2, 3, (0, 96, 192, 352))])
def state_lightstyles_animated(s: Scene) -> None:
    """light styles 0, 1 and 2 changed between frames: room A's walls use style 0, its floor 1 and its ceiling 2"""
    room(s)
    view: View = {**EYE, "ang": (0, 0, 0), "fov_x": 110.0, "fov_y": fov_y(110.0)}
    frames = (
        ({1: (0.0, 0.0, 0.0), 2: (0.0, 0.0, 0.0)}, "styles 1 and 2 off"),
        ({1: (2.0, 0.3, 0.3), 2: (0.3, 0.3, 2.0)}, "style 1 red: floor red; style 2 blue: ceiling violet"),
        ({0: (0.0, 0.0, 0.0), 1: (2.0, 0.3, 0.3), 2: (0.3, 0.3, 2.0)}, "style 0 off: walls dark"),
    )
    for styles, text in frames:
        s.frame(view, styles=styles, twod=caption(text))
