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


@scene("picture", "marked", game="retail")
def retail_console(s: Scene) -> None:
    """2D only, as the menus and the console draw: the console background stretched over the screen, the main menu's
    pictures, the screen faded behind them and console text"""
    twod = [
        "DrawStretchPic 0 0 640 480 /pics/conback.tga",
        *chars(8, 8, "] map kpdm1"),
        *chars(8, 16, "Kingpin console"),
        "DrawFadeScreen",
        "DrawPic 220 120 /pics/m_game.tga",
        "DrawPic 220 180 /pics/m_option2.tga",
        "DrawPic 220 240 /pics/m_exit3.tga",
        *caption("console background, faded; three menu items", bottom=True),
    ]
    s.frame(None, twod=twod, shot=True)
