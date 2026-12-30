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


@scene("picture", [1, 2], differ=[(1, 2, (256, 96, 384, 192))])
def view_areabits(s: Scene) -> None:
    """area visibility: only room A's area set (room B not drawn through the doorway), then no areabits (every area)"""
    room(s, pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    s.frame(EYE, areabits="02" + "00" * 31, extra_calls=back, twod=caption("room a only: no room b in the doorway"))
    s.frame(EYE, areabits=None, extra_calls=back, twod=caption("all areas: room b in the doorway"))
