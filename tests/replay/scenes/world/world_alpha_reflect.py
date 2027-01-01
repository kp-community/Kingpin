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

from gen import glassroom
from gen.content import REFLECTION_SKY
from gen.scene import Entity, Scene, View
from scenes.common import BELOW_CAPTION, RF_TRANSLUCENT, caption, room, scene

VIEW: View = {"org": glassroom.EYE, "ang": (0, 0, 0)}
LIGHTS = [glassroom.light_in_front(name, (1.0, 0.9, 0.7), 120.0) for name in glassroom.PANES]
# the frames that change one thing against frame 2, by what they change; each pane must differ from frame 2 in each
CHANGED = {
    3: "a dynamic light on each pane",
    4: "light style 32 off",
    5: "gl_lightmap 1",
    6: "gl_saturatelighting 1",
    7: "r_fullbright 1",
}
FOG_FRAME = 8


@scene(
    "picture",
    [2, 3, 4, 5, 6, 7, FOG_FRAME],
    differ=[(2, f, glassroom.screen_rect(name)) for f in CHANGED for name in glassroom.PANES]
    + [(2, FOG_FRAME, BELOW_CAPTION)],
)
def world_alpha_reflect(s: Scene) -> None:
    """gen_glass (gen/glassroom.py) near the origin: the faces of the translucent chain that reflect the sky (the alpha
    pass draws the window reflection, then the face over it at the same depth), lit, each with light styles 0 and 32: a
    trans33 pane (strong), a trans66 pane (weak), a blended face (.props alpha = blend 0.5, weak), a fence with a
    transparent border (strong) and one whose .props sets its cutoff (GL_GEQUAL 0.2, weak). A translucent model is in
    front of the trans33 pane and one behind it, and the glass box *1 (RF_TRANSLUCENT, turned 30 degrees) shows its
    translucent sky face, flat white, and a glass face. Frame 1, not saved, draws every face one at a time. Frame 2: the
    room as it is. Frames 3 to 7 each change one thing, and every pane must differ from frame 2: 3 a dynamic light in
    front of each pane (each pane's lightmap rebuilt into the dynamic page), 4 light style 32 off (rebuilt in the pane's
    own page), 5 gl_lightmap 1, 6 gl_saturatelighting 1, 7 r_fullbright 1 (unlit). Frame 8: real fog, which must change
    the picture"""
    (glass, box), _ = room(s, glassroom.MAP, models=["*1", "models/gen/box.md2"], sky=REFLECTION_SKY)
    ents: list[Entity] = [
        {"model": glass, "origin": glassroom.point_at(208, 368), "angles": (0, 30, 0), "flags": RF_TRANSLUCENT},
        {"model": box, "origin": glassroom.point_at(120, 124, 276), "flags": RF_TRANSLUCENT, "alpha": 0.6},
        {"model": box, "origin": glassroom.point_at(140, 100, 380), "flags": RF_TRANSLUCENT, "alpha": 0.6},
    ]
    s.frame(VIEW, ents, twod=caption("warm-up"))
    s.frame(VIEW, ents, twod=caption("reflecting panes, models by the trans33 pane, glass box"))
    s.frame(VIEW, ents, dlights=LIGHTS, twod=caption(CHANGED[3]))
    s.frame(VIEW, ents, styles={glassroom.SWITCHED_STYLE: (0, 0, 0)}, twod=caption(CHANGED[4]))
    for frame, cvar in ((5, "gl_lightmap"), (6, "gl_saturatelighting"), (7, "r_fullbright")):
        s.cvar(cvar, "1")
        s.frame(VIEW, ents, twod=caption(CHANGED[frame]))
        s.cvar(cvar, "0")
    s.x("SetEnvironmentMap 0.004 0.45,0.5,0.6 0 0,0,0")
    s.frame(VIEW, ents, twod=caption("real fog"))
