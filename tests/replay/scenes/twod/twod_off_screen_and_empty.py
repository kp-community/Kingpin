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

from gen.scene import Scene
from scenes.common import EYE, room, scene


@scene("survive", order=4)
def twod_off_screen_and_empty(s: Scene) -> None:
    """2D calls half off the screen, past every edge, with zero and negative sizes, and a picture that does not
    exist"""
    room(s, pics=["/pics/gen_panel.tga"])
    calls = [
        'DrawPic -32 -16 "/pics/gen_panel.tga"',
        'DrawPic 620 470 "/pics/gen_panel.tga"',
        'DrawStretchPic 10 10 0 0 "/pics/gen_panel.tga"',
        'DrawStretchPic 10 10 -50 -50 "/pics/gen_panel.tga"',
        "DrawFill -10 -10 2000 4 3",
        "DrawFill 100 100 -5 -5 3",
        'DrawTileClear -64 -64 32 32 "/pics/gen_back.tga"',
        'DrawPic 50 50 "gen_nosuch"',
        "DrawChar -8 -8 65",
        "DrawChar 2000 2000 65",
        'DrawGetPicSize "gen_nosuch" -> -1 -1',
    ]
    for _ in range(2):
        s.frame(EYE, twod=calls)
