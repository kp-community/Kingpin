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
from scenes.common import EYE, R2D_ADDITIVE, WHITE, Rgba, Vert2D, caption, quads, rect, room, scene

RED: Rgba = (1, 0, 0, 1)
GREEN: Rgba = (0, 1, 0, 1)
BLUE: Rgba = (0, 0, 1, 1)
CLEAR: Rgba = (1, 1, 1, 0)


@scene("picture", [1])
def twod_quads_colour(s: Scene) -> None:
    """Draw2DQuads with no picture: a solid quad, gradients between the corners (red to blue, four colours, white to
    clear), a quad blended and the same added over a grey band, a gradient added, and a grid of 32 quads in one call;
    then calls that must draw nothing (verts NULL, a negative count, flag bits not defined, a missing picture), each a
    red quad over the whole screen"""
    room(s)
    calls = quads(None, rect(20, 20, 120, 80, [(0.9, 0.2, 0.2, 1)]))
    calls += quads(None, rect(160, 20, 200, 80, [RED, BLUE, BLUE, RED]))
    calls += quads(None, rect(380, 20, 120, 80, [RED, GREEN, BLUE, WHITE]))
    calls += quads(None, rect(520, 20, 100, 80, [WHITE, CLEAR, CLEAR, WHITE]))
    calls.append("DrawFillRGBAlpha 20 130 600 110 0.4 0.4 0.4 1")
    calls += quads(None, rect(40, 150, 160, 70, [(0.3, 0.3, 0.6, 0.8)]))
    calls += quads(None, rect(240, 150, 160, 70, [(0.3, 0.3, 0.6, 0.8)]), R2D_ADDITIVE)
    calls += quads(None, rect(440, 150, 160, 70, [RED, GREEN, BLUE, CLEAR]), R2D_ADDITIVE)
    grid: list[Vert2D] = []
    for k in range(32):
        x, y = 20 + (k % 16) * 38, 270 + (k // 16) * 40
        corners: list[Rgba] = [(k / 31, 1 - k / 31, 0.5, 1), WHITE, (k / 31, 0.2, 1 - k / 31, 1), (0, 0, 0, 1)]
        grid += rect(x, y, 30, 30, corners)
    calls += quads(None, grid)
    everything = rect(0, 0, 640, 480, [RED])
    calls.append("Draw2DQuads null 1 0 null")
    calls += [*quads(None, everything)[:-1], "Draw2DQuads null -1 0"]
    calls += quads(None, everything, 4)
    calls += quads(None, everything, 0x80000000)
    calls += quads("/pics/gen_nothing.tga", everything)
    text = "quads: solid, gradients; blended, added; 32 in one call"
    s.frame(EYE, twod=[*calls, *caption(text, bottom=True)])
