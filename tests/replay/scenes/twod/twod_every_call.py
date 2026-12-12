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


@scene("picture", [1], order=1)
def twod_every_call(s: Scene) -> None:
    """every retail 2D call once over a world frame: pictures (plain, alpha, stretched), fills, tile clear, the three
    fonts, the scoreboard font, a fade, a picture size query"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    calls = [
        'DrawGetPicSize "/pics/gen_panel.tga" -> 64 32',
        'DrawPic 8 8 "/pics/gen_panel.tga"',
        'DrawPicAlpha 80 8 "/pics/gen_icon.tga" 0.5',
        'DrawStretchPic 120 8 128 64 "/pics/gen_panel.tga"',
        'DrawStretchPicAlpha 260 8 64 64 "/pics/gen_icon.tga" 0.7',
        "DrawFill 340 8 40 40 79",
        "DrawFillRGBAlpha 390 8 40 40 0.2 0.8 0.3 0.6",
        'DrawTileClear 440 8 64 64 "/pics/gen_back.tga"',
    ]
    calls += [f"DrawChar {8 + (c % 32) * 8} {100 + (c // 32) * 10} {c}" for c in range(256)]
    calls += [f"DrawNewChar {8 + k * 8} 200 {65 + k}" for k in range(26)]
    calls += [f"DrawCharNote {8 + k * 8} 212 {97 + k}" for k in range(26)]
    calls += [f"DrawCharScoreboard {8 + k * 12} 230 {48 + k} 1,0.6,0.2 1.5 0.9" for k in range(10)]
    s.frame(EYE, twod=[*calls, *caption("every retail 2d call once", bottom=True)])
    s.frame(EYE, twod=["DrawFadeScreen", 'DrawPic 300 300 "gen_cross"'])
