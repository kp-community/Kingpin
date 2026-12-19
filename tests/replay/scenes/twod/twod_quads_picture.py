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
from scenes.common import EYE, R2D_ADDITIVE, Rgba, Vert2D, caption, quads, rect, room, scene

PANEL, BACK, ICON = "/pics/gen_panel.tga", "/pics/gen_back.tga", "/pics/gen_icon.tga"
TINTS: list[Rgba] = [(1, 0.3, 0.3, 1), (0.3, 1, 0.3, 1), (0.3, 0.3, 1, 1), (1, 1, 1, 1)]


@scene("picture", [1])
def twod_quads_picture(s: Scene) -> None:
    """Draw2DQuads with pictures that have their own texture: the panel at s, t 0..1, from -0.5 to 1.5 (its edge texels
    stretched out, no repeat), tinted by its corners and cut into 8 pieces drawn apart in one call; the back tile from
    -1 to 2, then DrawTileClear of it beside (still repeated); the icon blended and added over a grey band; at 2D scale
    2, the panel once more"""
    room(s, pics=[PANEL, BACK, ICON])
    calls = quads(PANEL, rect(20, 20, 128, 64))
    calls += quads(PANEL, rect(170, 20, 256, 128, st=(-0.5, -0.5, 1.5, 1.5)))
    calls += quads(PANEL, rect(450, 20, 128, 64, TINTS))
    pieces: list[Vert2D] = []
    for k in range(8):
        col, row = k % 4, k // 4
        pieces += rect(450 + col * 36, 100 + row * 20, 32, 16, st=(col / 4, row / 2, (col + 1) / 4, (row + 1) / 2))
    calls += quads(PANEL, pieces)
    calls += quads(BACK, rect(20, 170, 192, 192, st=(-1, -1, 2, 2)))
    calls.append(f'DrawTileClear 230 170 192 192 "{BACK}"')
    calls.append("DrawFillRGBAlpha 440 170 190 110 0.4 0.4 0.4 1")
    calls += quads(ICON, rect(450, 180, 80, 80))
    calls += quads(ICON, rect(540, 180, 80, 80), R2D_ADDITIVE)
    text = "panel: 0..1, -0.5..1.5, tinted, pieces; back: clamped, tiled; icon"
    calls += [*caption(text, bottom=True), "Set2DScale 2"]
    calls += quads(PANEL, rect(230, 190, 64, 32))
    s.frame(EYE, twod=calls)
