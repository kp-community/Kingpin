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
from scenes.common import EYE, caption, room, scene


@scene("picture", "marked", order=3)
def view_model_without_world(s: Scene) -> None:
    """a model view with no world (RDF_NOWORLDMODEL: the player setup screen) over a full-screen 2D background drawn
    first (a frame that leaves pixels undrawn shows whatever the last swap left, which differs between platforms)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"], pics=["/pics/gen_back.tga"])
    world: Entity = {"model": two, "origin": (EYE["org"][0] + 80, 128, 30), "angles": (0, 150, 0)}
    s.frame(EYE, [world], twod=caption("the model in the world"), shot=True)
    s.frame(
        {"org": (0, 0, 20), "ang": (0, 0, 0), "x": 160, "y": 120, "w": 320, "h": 240},
        [{"model": two, "origin": (80, 0, 0), "angles": (0, 150, 0)}],
        worldmodel=False,
        extra_calls=['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"'],
        twod=['DrawStretchPic 0 0 160 480 "/pics/gen_panel.tga"', *caption("the model alone: no world")],
        shot=True,
    )
