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

from collections.abc import Mapping

from gen.scene import Colour, Entity, Light, Scene
from scenes.common import EYE, caption, room, scene

# an orange light in front of the shared wall, reaching the wall, the door and the baked-light pane
LIGHT: Light = ((200, 150, 48), (1.0, 0.4, 0.1), 160.0)
# the map's light styles at a quarter, so that the light added to the textures stays mostly below white
DIM: Mapping[int, Colour] = {0: (0.25, 0.25, 0.25), 1: (0.25, 0.25, 0.25), 2: (0.25, 0.25, 0.25)}
FULLBRIGHT = "r_fullbright 1: textures only, no light"
SATURATE = "gl_saturatelighting 1, light at a quarter: added"


def _frame(
    s: Scene, door: str, text: str, *, light: bool = True, dt: float = 0.0, styles: Mapping[int, Colour] | None = None
) -> None:
    ents: list[Entity] = [{"model": door}]
    s.frame(EYE, ents, dlights=[LIGHT] if light else [], styles=styles, dt=dt, twod=caption(text), shot=True)


@scene("picture", "marked", same=[(2, 3), (3, 4)])
def world_fullbright_saturate(s: Scene) -> None:
    """gen_panes (the shared wall with a plain translucent pane and a baked-light one left of the doorway) and its door
    (model *1), with an orange dynamic light in front of the wall, every frame after the first at the second's time so
    that the water seen through the window does not move. 1: the defaults. 2 and 3, r_fullbright 1 without the light
    and with it; 4, the same with r_worldshader 1, which r_fullbright turns off; 5, gl_saturatelighting 1 with the
    map's light at a quarter: the light is added to the textures. After gl_ext_multitexture 0, which no longer changes
    how the world is drawn: 6, r_fullbright 1, and 7, gl_saturatelighting 1, drawn as 3 and 5. Frames 2, 3 and 4 must
    be equal: at full brightness neither the lightmaps nor the dynamic lights show, on either world path. Frame 6 is
    the same picture as 3 but for two pixels at an edge"""
    (door,), _ = room(s, "gen_panes", models=["*1"])
    _frame(s, door, "defaults: lit, orange light on the wall", dt=0.1)
    s.cvar("r_fullbright", "1")
    _frame(s, door, FULLBRIGHT, light=False, dt=0.1)
    _frame(s, door, FULLBRIGHT)
    s.cvar("r_worldshader", "1")
    _frame(s, door, FULLBRIGHT)
    s.cvar("r_worldshader", "0")
    s.cvar("r_fullbright", "0")
    s.cvar("gl_saturatelighting", "1")
    _frame(s, door, SATURATE, styles=DIM)
    s.cvar("gl_saturatelighting", "0")
    s.cvar("gl_ext_multitexture", "0")
    s.restart()
    (door,), _ = room(s, "gen_panes", models=["*1"])
    s.cvar("r_fullbright", "1")
    _frame(s, door, FULLBRIGHT)
    s.cvar("r_fullbright", "0")
    s.cvar("gl_saturatelighting", "1")
    _frame(s, door, "gl_ext_multitexture 0: " + SATURATE, styles=DIM)
