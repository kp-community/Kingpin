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

from gen.scene import RDF_UNDERWATER, Scene, View
from scenes.common import caption, room, scene


@scene("picture", [2], order=2)
def view_underwater_quarter(s: Scene) -> None:
    """the view inside room B's water (RDF_UNDERWATER), drawn into a quarter-screen viewport off the centre, with a
    full-screen blend, over a full-screen 2D background drawn first (see view_model_without_world)"""
    room(s, pics=["/pics/gen_back.tga"])
    view: View = {
        "org": (380, 128, 12),
        "ang": (-10, 180, 0),
        "x": 320,
        "y": 120,
        "w": 320,
        "h": 240,
        "fov_x": 90,
        "fov_y": 73.7397953,
        "blend": (0, 0.2, 0.4, 0.3),
    }
    for _ in range(2):
        s.frame(
            view,
            rdflags=RDF_UNDERWATER,
            extra_calls=['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"'],
            twod=caption("underwater, a quarter of the screen, blue-green blend"),
        )
