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


@scene("picture", [1, 2], differ=[(1, 2, (0, 32, 160, 128))])
def twod_scale_and_colour(s: Scene) -> None:
    """Set2DScale 2 then the same pictures (half the virtual screen), DrawCharColor and DrawPicColor; the scale resets
    next frame"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    body = [
        'DrawPic 8 8 "/pics/gen_panel.tga"',
        "DrawCharColor 8 60 65 1,0.2,0.2",
        "DrawCharColor 16 60 66 0.2,1,0.2",
        'DrawPicColor 40 40 "/pics/gen_icon.tga" 0.2,0.6,1,0.8',
        'DrawPicColor 80 40 "/pics/gen_panel.tga" 1,1,1,0.5',
    ]
    s.frame(EYE, twod=[*caption("2d scale 2: twice the size of the next frame", bottom=True), "Set2DScale 2", *body])
    s.frame(EYE, twod=[*body, *caption("2d scale 1", bottom=True)])
