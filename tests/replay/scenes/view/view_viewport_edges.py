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


@scene("survive", order=5)
def view_viewport_edges(s: Scene) -> None:
    """viewports at the screen's edges: the full screen, a 40x40 corner, 1x1"""
    room(s)
    s.frame({**EYE, "x": 0, "y": 0, "w": 640, "h": 480})
    s.frame({**EYE, "x": 600, "y": 440, "w": 40, "h": 40})
    s.frame({**EYE, "x": 0, "y": 0, "w": 1, "h": 1})
