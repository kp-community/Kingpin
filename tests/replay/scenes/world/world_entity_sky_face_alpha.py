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

from gen.scene import Entity, Scene
from scenes.common import caption, room, scene
from scenes.world.world_entity_sky_face import LIGHT, VIEW


@scene("picture", [1, 2], counts={2: {"uploads": 1}}, same=[(1, 2)])
def world_entity_sky_face_alpha(s: Scene) -> None:
    """gen_skydoor_t (gen/bsp.py sky_door_room, translucent): the door's sky face is also SURF_TRANS33, so the alpha
    pass draws it: flat white, untextured and unlit, blended at the face's alpha (0.33) over the wall behind it, as
    world_entity_sky_face's opaque one is drawn. Frame 1: no light. Frame 2: the light on the x = 0 wall behind the
    view, which writes the corner of the dynamic page; nothing in view is lit, so the frame must be frame 1's"""
    (door,), _ = room(s, "gen_skydoor_t", models=["*1"])
    opaque: list[Entity] = [{"model": door}]
    s.frame(VIEW, opaque, twod=caption("the door's translucent sky face: flat white, light or not"))
    s.frame(VIEW, opaque, dlights=[LIGHT], twod=caption("the door's translucent sky face: flat white, light or not"))
