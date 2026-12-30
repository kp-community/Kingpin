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
from scenes.common import EYE, caption, chars, room, scene

# room B, looking up at its sky and its far wall (the water, which moves with the time, out of view)
UP_TO_SKY: View = {**EYE, "org": (300, 128, 64), "ang": (-40, 0, 0)}


def gamma_frame(s: Scene, text: str) -> None:
    """the world (wall textures and the sky) and the 2D pictures the gamma and intensity tables treat differently: the
    console font (DrawChar) and the scoreboard font (DrawCharScoreboard), uploaded unscaled; the capitals font
    (DrawNewChar) and two HUD pictures, which take the gamma table at their own size"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    twod = [
        'DrawPic 8 400 "/pics/gen_panel.tga"',
        'DrawPic 8 436 "/pics/gen_icon.tga"',
        *chars(80, 400, "conchars"),
        *chars(80, 412, "NEWCHAR", "DrawNewChar"),
        *[f"DrawCharScoreboard {80 + 12 * k} 424 {48 + k} 1,1,1 1 1" for k in range(10)],
        *caption(text),
    ]
    s.frame(UP_TO_SKY, twod=twod, shot=True)


@scene("picture", "marked", same=[(1, 2)])
def state_gamma_intensity(s: Scene) -> None:
    """vid_gamma 0.5 and intensity 2 at a video restart; then vid_gamma 0.25 and intensity 4, which the renderer
    limits to the same 0.5 and 2, so the second picture is the first"""
    s.cvar("vid_gamma", "0.5")
    s.cvar("intensity", "2")
    s.restart()
    gamma_frame(s, "vid_gamma 0.5, intensity 2")
    s.cvar("vid_gamma", "0.25")
    s.cvar("intensity", "4")
    s.restart()
    gamma_frame(s, "vid_gamma 0.5, intensity 2")
