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

from gen.scene import Entity, Light, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

# the middle of the room, looking at the door's sky face; the x = 0 wall is behind the view
VIEW: View = {"org": (128, 128, 48), "ang": (0, 0, 0)}
# 8 units in front of the x = 0 wall: it reaches that wall only (the floor and the ceiling are 64 units away)
LIGHT: Light = ((8, 128, 64), (3, 2, 1), 48.0)


@scene("picture", [1, 2, 3], counts={2: {"uploads": 1}}, same=[(1, 2)])
def world_entity_sky_face(s: Scene) -> None:
    """gen_skydoor (gen/bsp.py sky_door_room): a brush entity's sky face, which has no lightmap, is drawn as its
    texture alone, as uploaded (the gen sky's flat blue, doubled by the default intensity 2: a pale cyan). Frame 1: no
    light. Frame 2: a dynamic light on the x = 0 wall behind the view, the map's first lit face: its lightmap is
    rebuilt into the corner of the dynamic page (the one upload of the frame), where a sky face drawn with a lightmap
    would read; nothing in view is lit, so the frame must be frame 1's. Frame 3: the door RF_TRANSLUCENT, with the
    light: the sky face's texture blended at the entity's alpha (0.25) over the wall behind it"""
    (door,), _ = room(s, "gen_skydoor", models=["*1"])
    opaque: list[Entity] = [{"model": door}]
    s.frame(VIEW, opaque, twod=caption("the door's sky face: its texture alone, light or not"))
    s.frame(VIEW, opaque, dlights=[LIGHT], twod=caption("the door's sky face: its texture alone, light or not"))
    translucent: list[Entity] = [{"model": door, "flags": RF_TRANSLUCENT}]
    s.frame(VIEW, translucent, dlights=[LIGHT], twod=caption("translucent door: its sky face at 0.25 over the wall"))
