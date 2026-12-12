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
from scenes.common import KPDM1_STREET, caption, chars, map_end, scene

HUD = [
    "DrawPic 8 420 /pics/h_tgun.tga",
    "DrawPic 64 432 /pics/hud_5.tga",
    "DrawPic 88 432 /pics/hud_0.tga",
    "DrawPic 560 420 /pics/h_money.tga",
    "DrawPic 520 432 /pics/yhud_1.tga",
    "DrawPic 544 432 /pics/yhud_2.tga",
    "DrawPicAlpha 288 380 /pics/h_chest_lt.tga 0.5",
    "DrawStretchPic 288 200 64 64 /pics/head.tga",
]


@scene("picture", [2], game="retail")
def retail_hud(s: Scene) -> None:
    """the original game's HUD pictures over kpdm1's street: a weapon icon, the HUD digits in two colours, the money
    icon, a picture at half alpha and one stretched, and the console font through DrawChar and DrawNewChar"""
    s.begin("kpdm1")
    map_end(s, "st")
    twod = [*HUD, *chars(8, 24, "Kingpin 1.21 console font"), *chars(8, 40, "the new font", "DrawNewChar")]
    for _ in range(2):
        s.frame(KPDM1_STREET, twod=[*twod, *caption("HUD: tommy gun 50, money 12, a head, two fonts")])
