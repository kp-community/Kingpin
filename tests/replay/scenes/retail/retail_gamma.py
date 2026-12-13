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
from scenes.common import caption, chars, scene
from scenes.retail.retail_hud import HUD


@scene("picture", "marked", game="retail")
def retail_gamma(s: Scene) -> None:
    """vid_gamma 0.5 at a video restart, 2D only: the console background (uploaded as it is) under the original game's
    HUD pictures and the new font (which take the gamma table) and the console font (uploaded as it is)"""
    s.cvar("vid_gamma", "0.5")
    s.restart()
    twod = [
        "DrawStretchPic 0 0 640 480 /pics/conback.tga",
        *HUD,
        *chars(8, 24, "Kingpin 1.21 console font"),
        *chars(8, 40, "the new font", "DrawNewChar"),
        *caption("vid_gamma 0.5: HUD, new font brighter; conback, console font as stored", bottom=True),
    ]
    s.frame(None, twod=twod, shot=True)
