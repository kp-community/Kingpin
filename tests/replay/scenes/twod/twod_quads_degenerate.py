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


import math

from gen.scene import Scene
from scenes.common import EYE, R2D_ADDITIVE, WHITE, Rgba, Vert2D, caption, quads, room, scene

RED: Rgba = (1, 0, 0, 1)
GREEN: Rgba = (0, 1, 0, 1)
BLUE: Rgba = (0, 0, 1, 1)


def vert(x: float, y: float, c: Rgba) -> Vert2D:
    return (x, y, 0, 0, c)


@scene("picture", [1])
def twod_quads_degenerate(s: Scene) -> None:
    """Draw2DQuads with quads that repeat a vertex: a triangle (red, green, blue) as a quad whose last two vertices are
    the same, the same drawn the other way round, one with its first two vertices the same, one with the middle two the
    same, a diamond, and a disc of 16 wedges, each a quad that repeats the centre, in one call with a colour on every
    vertex; the same disc once more added over a grey band"""
    room(s)
    r, g, b = RED, GREEN, BLUE
    tri = [vert(60, 40, r), vert(180, 40, g), vert(120, 140, b)]
    calls = quads(None, [*tri, tri[2]])
    calls += quads(None, [vert(220, 40, r), vert(280, 140, b), vert(340, 40, g), vert(340, 40, g)])
    calls += quads(None, [vert(380, 40, r), vert(380, 40, r), vert(500, 40, g), vert(440, 140, b)])
    calls += quads(None, [vert(520, 40, r), vert(600, 40, g), vert(600, 40, g), vert(560, 140, b)])
    calls += quads(None, [vert(120, 200, WHITE), vert(180, 250, r), vert(120, 300, b), vert(60, 250, g)])
    disc: list[Vert2D] = []
    for k in range(16):
        a0, a1 = 2 * math.pi * k / 16, 2 * math.pi * (k + 1) / 16
        c0: Rgba = (0.5 + 0.5 * math.cos(a0), 0.5 + 0.5 * math.sin(a0), 1 - k / 16, 1)
        c1: Rgba = (0.5 + 0.5 * math.cos(a1), 0.5 + 0.5 * math.sin(a1), 1 - (k + 1) / 16, 1)
        hub = vert(340, 270, WHITE)
        p0 = vert(340 + 80 * math.cos(a0), 270 + 80 * math.sin(a0), c0)
        p1 = vert(340 + 80 * math.cos(a1), 270 + 80 * math.sin(a1), c1)
        disc += [hub, p0, p1, hub]
    calls += quads(None, disc)
    calls.append("DrawFillRGBAlpha 460 190 170 160 0.4 0.4 0.4 1")
    calls += quads(None, [(x + 205, y, 0, 0, c) for x, y, _, _, c in disc], R2D_ADDITIVE)
    text = "degenerate quads: triangles, diamond, 16-wedge disc, disc added"
    s.frame(EYE, twod=[*calls, *caption(text, bottom=True)])
