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

REFEX_HOST_ENTITY_ANIM, REFEX_HOST_AREABYTES = 1, 8


@scene("picture", [1, 2], caps=REFEX_HOST_ENTITY_ANIM | REFEX_HOST_AREABYTES)
def world_areabytes(s: Scene) -> None:
    """a host that gives the length of the area bits (REFEX_HOST_AREABYTES): one byte of them, with room A's area (1)
    alone set, then with both rooms' areas (1 and 2) set"""
    room(s, pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    s.frame(EYE, areabits="02", extra_calls=back, twod=caption("one byte, room a only: no room b in the doorway"))
    s.frame(EYE, areabits="06", extra_calls=back, twod=caption("one byte, both rooms: room b in the doorway"))
