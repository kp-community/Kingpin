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
def twod_colour_extremes(s: Scene) -> None:
    """DrawCharColor and DrawPicColor with colours above 1, negative and 0, and alphas 0 and above 1, at scale 2"""
    room(s, pics=["/pics/gen_panel.tga"])
    tints = ("2,2,2", "-1,0.5,1", "0,0,0", "1,0,0")
    calls = [f"DrawCharColor {60 + 36 * k + 8 * c} 80 {65 + c} {t}" for k, t in enumerate(tints) for c in range(3)]
    rgba = ("2,2,2,1", "1,0.5,-1,1", "1,1,1,0", "1,1,1,2")
    calls += [f'DrawPicColor {20 + 72 * k} 120 "/pics/gen_panel.tga" {c}' for k, c in enumerate(rgba)]
    text = "abc: white, blue, black, red | panels: white, orange, none, white"
    s.frame(EYE, twod=[*caption(text), "Set2DScale 2", *calls])
