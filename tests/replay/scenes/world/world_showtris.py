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

from gen.scene import Entity, Light, Scene
from scenes.common import EYE, caption, room, scene

LIGHT: Light = ((228, 168, 48), (1, 0.2, 0.1), 120.0)  # red, 20 units in front of the door's face


@scene("picture", [1, 2, 3, 4, 5])
def world_showtris(s: Scene) -> None:
    """gl_showtris 1 on gen_rooms, seen from room A: every face the world path draws (the world's, and the map's door as
    a brush entity, moved 40 units to the left) is drawn again as white triangle outlines over the picture. Frame 1: the
    map's first frame, where every face is rebuilt from its styles and drawn one at a time at the end of the walk: the
    outlines of the deferred faces. Frame 2: the faces plain, drawn in the buckets of the world and of the door: the
    outlines of the buckets. Frame 3: a red light in front of the door, on the door, the wall and the floor: those faces
    drawn one at a time from the dynamic page, the others in buckets, all outlined. Frame 4: the same with r_worldshader
    1: the lit faces drawn in the style variants' buckets, outlined. Frame 5: gl_showtris 0: no outline, and filled
    polygons again"""
    (door,), _ = room(s, models=["*1"])
    ents: list[Entity] = [{"model": door, "origin": (0, 40, 0)}]  # the map's door, moved 40 units to the left
    s.cvar("gl_showtris", "1")
    s.frame(EYE, ents, twod=caption("gl_showtris 1: the map's first frame"))
    s.frame(EYE, ents, twod=caption("gl_showtris 1: plain faces in buckets"))
    s.frame(EYE, ents, dlights=[LIGHT], twod=caption("gl_showtris 1: a red light on the door"))
    s.cvar("r_worldshader", "1")
    s.frame(EYE, ents, dlights=[LIGHT], twod=caption("gl_showtris 1: a red light, world shader"))
    s.cvar("gl_showtris", "0")
    s.frame(EYE, ents, dlights=[LIGHT], twod=caption("gl_showtris 0: a red light, world shader"))
