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

# the panel's and the letters' tiles, clear of the tiles where the first frame differs from later ones (the caption
# is at the bottom)
PANEL = (
    0,
    32,
    128,
    64,
)


@scene("picture", [1, 2, 3], same=[(1, 3, PANEL)], differ=[(1, 2, PANEL)])
def twod_scale_half_and_three(s: Scene) -> None:
    """Set2DScale 0.5 (drawn as 1), then 3, then nothing: the scale is back to 1 in the next frame"""
    room(s, pics=["/pics/gen_panel.tga"])
    body = ['DrawPic 8 30 "/pics/gen_panel.tga"', "DrawChar 80 30 65", "DrawChar 88 30 66"]
    s.frame(EYE, twod=[*caption("2d scale 0.5: drawn at 1", bottom=True), "Set2DScale 0.5", *body])
    s.frame(EYE, twod=[*caption("2d scale 3: three times as large", bottom=True), "Set2DScale 3", *body])
    s.frame(EYE, twod=[*body, *caption("no scale: back to 1", bottom=True)])
