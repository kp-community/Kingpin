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
from scenes.common import EYE, caption, room, scene


@scene("picture", [1])
def twod_corners(s: Scene) -> None:
    """each 2D call placed flush against the four corners of the screen"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    items = [
        (64, 32, 'DrawPic {x} {y} "/pics/gen_panel.tga"'),
        (32, 32, 'DrawStretchPic {x} {y} 32 32 "/pics/gen_icon.tga"'),
        (32, 32, 'DrawPicAlpha {x} {y} "/pics/gen_icon.tga" 0.5'),
        (24, 24, "DrawFill {x} {y} 24 24 79"),
        (24, 24, "DrawFillRGBAlpha {x} {y} 24 24 0.2 0.9 0.3 1"),
        (32, 32, 'DrawTileClear {x} {y} 32 32 "/pics/gen_back.tga"'),
        (8, 8, "DrawChar {x} {y} 65"),
    ]
    calls = caption("2d calls at the corners")
    for right in (False, True):
        for bottom in (False, True):
            at = 0
            for w, h, call in items:
                x = 640 - at - w if right else at
                y = 480 - h if bottom else 0
                calls.append(call.format(x=x, y=y))
                at += w
    s.frame(EYE, twod=calls)
