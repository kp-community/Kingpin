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

from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

# from room A, right of the door (y is left) and above its middle: the door's faces towards room A and towards y = 0,
# and the warped panel to their right, where no face of the door covers it
VIEW: View = {"org": (150, 40, 80), "ang": (15, 35, 0)}


def _pair(s: Scene, flags: int, text: str) -> None:
    """two frames at the same scene time: the door with the panel as its first face, then as its last"""
    for mapname, dt in (("gen_doorwarp_first", 0.1), ("gen_doorwarp_last", 0.0)):
        (door,), _ = room(s, mapname, models=["*1"])
        e: list[Entity] = [{"model": door, "flags": flags}]
        s.frame(VIEW, e, dt=dt, twod=caption(text), shot=True)


@scene("picture", "marked", same=[(1, 2), (3, 4), (5, 6)])
def ent_door_after_warp(s: Scene) -> None:
    """the door (model *1) with a warped panel beside it, the panel its first face in the odd frames
    (gen_doorwarp_first) and its last in the even ones (gen_doorwarp_last). A face of the door must look the same
    whether it is drawn before the panel or after it, so each pair of frames must be equal: 1-2 textured and lit; 3-4
    the door translucent; 5-6 translucent after gl_ext_multitexture 0, which no longer changes how the world is drawn
    (it draws as 3-4, at a later time). Both frames of a pair are drawn at the same time (dt), so the panel's warp is
    the same in both"""
    _pair(s, 0, "door textured and lit, warped panel beside it")
    _pair(s, RF_TRANSLUCENT, "door translucent, warped panel beside it")
    s.cvar("gl_ext_multitexture", "0")
    s.restart()
    _pair(s, RF_TRANSLUCENT, "gl_ext_multitexture 0: door translucent, warped panel beside it")
