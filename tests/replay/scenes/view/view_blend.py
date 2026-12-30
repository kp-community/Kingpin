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


@scene("picture", [1, 2], differ=[(1, 2, (0, 448, 128, 480))])
def view_blend(s: Scene) -> None:
    """a full-screen blend over the world view: red at 0.25, then blue at 0.75"""
    room(s)
    s.frame({**EYE, "blend": (1, 0, 0, 0.25)}, twod=caption("blend red 0.25"))
    s.frame({**EYE, "blend": (0, 0, 1, 0.75)}, twod=caption("blend blue 0.75: the room faint"))
