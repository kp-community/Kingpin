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
def view_viewport_oversized(s: Scene) -> None:
    """viewports wider and taller than the screen, from the top left corner and from off the screen"""
    room(s)
    s.frame({**EYE, "x": 0, "y": 0, "w": 700, "h": 560})
    s.frame({**EYE, "x": -40, "y": -30, "w": 720, "h": 540})
