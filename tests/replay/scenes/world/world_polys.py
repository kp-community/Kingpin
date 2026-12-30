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

from gen.scene import Scene, View
from scenes.common import caption, room, scene

# gen_polys: a room whose floor is one warped face and whose ceiling is one sky face, each a regular polygon of 200
# edges inside the room's square (the corners outside it show the backdrop)
DOWN: View = {"org": (128, 128, 100), "ang": (70, 0, 0)}
UP: View = {"org": (128, 128, 28), "ang": (-70, 0, 0)}


@scene("picture", [1, 2], differ=[(1, 2, (0, 12, 640, 480))])
def world_polys(s: Scene) -> None:
    """gen_polys: the 200-edge warped floor (the water's turbulence over the face's subdivisions) seen from above,
    then the 200-edge sky ceiling seen from below"""
    room(s, "gen_polys", pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    s.frame(DOWN, extra_calls=back, twod=caption("the 200-edge water floor"))
    s.frame(UP, extra_calls=back, twod=caption("the 200-edge sky ceiling"))
