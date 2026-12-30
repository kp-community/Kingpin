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
from scenes.common import BELOW_CAPTION, caption, room, scene

REFEX_HOST_ENTITY_ANIM, REFEX_HOST_AREABYTES = 1, 8

# gen_areas: 3,000 rooms in a row along x, room k from x k to k + 1 and in area k + 1, joined by doorways (y 96 to 160,
# z 0 to 96) whose area portals are closed. The eye is in room 2,030 (area 2,031), looking down the row
ROOM_2030: View = {"org": (2030.5, 128, 48), "ang": (0, 0, 0)}
OWN = 2031  # the eye's area: the only bit set
RUN = 255  # protocol 32's most bytes of area bits: areas 0 to 2,039
WHOLE = (3000 + 1 + 7) // 8  # every area of the map, 0 to 3,000


def bits(length: int) -> str:
    """length bytes of area bits with the eye's area alone set, in hex"""
    run = bytearray(length)
    run[OWN >> 3] = 1 << (OWN & 7)
    return run.hex()


@scene(
    "picture",
    [1, 2, 3],
    caps=REFEX_HOST_ENTITY_ANIM | REFEX_HOST_AREABYTES,
    same=[(1, 2, BELOW_CAPTION)],
    differ=[(1, 3, BELOW_CAPTION), (2, 3, BELOW_CAPTION)],
)
def world_areas(s: Scene) -> None:
    """gen_areas, 3,000 areas, from room 2,030 down the row of doorways (the walls nearer than the near plane are not
    drawn): every area drawn without area bits; with the 255 bytes a frame of protocol 32 carries and the eye's area
    alone set, the rooms 2,031 to 2,038 (areas 2,032 to 2,039) are culled and from room 2,039 (area 2,040, past the
    run) on they are drawn; with the whole run of 376 bytes, every other room is culled. The culled rooms 2,031 to 2,038
    cannot show from this view, so the first two pictures are the same"""
    room(s, "gen_areas", pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    s.frame(ROOM_2030, areabits=None, extra_calls=back, twod=caption("no area bits: every room"))
    s.frame(ROOM_2030, areabits=bits(RUN), extra_calls=back, twod=caption("255 bytes: rooms from 2039 on drawn"))
    s.frame(ROOM_2030, areabits=bits(WHOLE), extra_calls=back, twod=caption("376 bytes: every other room culled"))
