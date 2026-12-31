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
from scenes.common import caption, room, scene

VIEW: View = {"org": glassroom.EYE, "ang": (0, 0, 0)}
BOX_DEPTH = 400  # the boxes' middles: 80 units behind the panes, 80 in front of the far wall
BEHIND = ("trans33", "fence")  # the reflecting panes with a box behind them
BESIDE_X = 40  # the third box's middle on the screen (pixels), left of the panes' row


@scene("picture", [2, 3], differ=[(2, 3, glassroom.screen_rect(name)) for name in BEHIND])
def world_reflect_behind(s: Scene) -> None:
    """gen_glass (gen/glassroom.py) with the opaque box *2 behind reflecting see-through panes: the window reflection
    must not hide what is behind a pane. Frame 1, not saved, draws every face one at a time. Frame 2: the room with no
    box. Frame 3: one box 80 units behind the trans33 pane (strong reflection), one behind the fence (strong), and one
    beside the panes at the same depth; each pane must differ from frame 2"""
    (box,), _ = room(s, glassroom.MAP, models=["*2"], sky=REFLECTION_SKY)
    middle_y = glassroom.PANES_TOP + glassroom.PANEL_SIZE / 2
    places = [glassroom.screen_rect(name) for name in BEHIND]
    ents: list[Entity] = [
        {"model": box, "origin": glassroom.point_at((x0 + x1) / 2, middle_y, BOX_DEPTH)} for x0, _, x1, _ in places
    ]
    ents.append({"model": box, "origin": glassroom.point_at(BESIDE_X, middle_y, BOX_DEPTH)})
    s.frame(VIEW, twod=caption("warm-up"))
    s.frame(VIEW, twod=caption("reflecting panes, no box"))
    s.frame(VIEW, ents, twod=caption("a box behind the trans33 pane, one behind the fence, one beside: all drawn"))
