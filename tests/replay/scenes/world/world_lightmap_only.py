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
from scenes.common import caption, room, scene

VIEW: View = {"org": (40, 150, 56), "ang": (10, 10, 0)}  # room A: the fences on the left, the door in front
LIGHT: Light = ((150, 150, 40), (0.3, 0.6, 1.0), 120.0)  # blue, between the door and the fences


@scene("picture", [1, 2])
def world_lightmap_only(s: Scene) -> None:
    """gl_lightmap 1 on gen_fences: the world drawn as its lightmap pages alone; the two fences of the opaque faces
    still cut out by their texture's alpha, the third (a transparent border) drawn with the translucent faces; the
    map's door moved into room A as a brush entity, drawn as its texture times its page (gl_lightmap changes the
    world's faces only). Frame 1: no light. Frame 2: a blue light between the door and the fences, on the floor, the
    left wall and the door, the lit faces drawn from the dynamic page"""
    (door,), _ = room(s, "gen_fences", models=["*1"])
    s.cvar("gl_lightmap", "1")
    ents: list[Entity] = [{"model": door, "origin": (-80, 0, 0)}]
    s.frame(VIEW, ents, twod=caption("gl_lightmap 1: fences, a door"))
    s.frame(VIEW, ents, dlights=[LIGHT], twod=caption("gl_lightmap 1: fences, a door, a blue light"))
