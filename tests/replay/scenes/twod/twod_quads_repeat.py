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
from scenes.common import EYE, R2D_ADDITIVE, R2D_REPEAT, Rgba, caption, quads, rect, room, scene

PANEL, BACK, ICON = "/pics/gen_panel.tga", "/pics/gen_back.tga", "/pics/gen_icon.tga"
TINTS: list[Rgba] = [(1, 0.3, 0.3, 1), (0.3, 1, 0.3, 1), (0.3, 0.3, 1, 1), (1, 1, 1, 1)]


@scene("picture", [1])
def twod_quads_repeat(s: Scene) -> None:
    """Draw2DQuads with R2D_REPEAT: the panel at s, t 0..3 (three by three copies), beside the same quad without the
    flag (one panel, its edge texels stretched out); the back tile from -1 to 2 repeated; the icon repeated and added
    over a grey band; a name of NULL with the flag (the colours alone, the flag ignored); then, after the repeating
    batches, the panel from -0.5 to 1.5 without the flag (still clamped) and DrawTileClear of the back tile (still
    repeated)"""
    room(s, pics=[PANEL, BACK, ICON])
    calls = quads(PANEL, rect(20, 20, 288, 144, st=(0, 0, 3, 3)), R2D_REPEAT)
    calls += quads(PANEL, rect(332, 20, 288, 144, st=(0, 0, 3, 3)))
    calls += quads(BACK, rect(20, 190, 192, 128, st=(-1, -1, 2, 2)), R2D_REPEAT)
    calls.append("DrawFillRGBAlpha 232 190 192 128 0.4 0.4 0.4 1")
    calls += quads(ICON, rect(232, 190, 192, 128, st=(0, 0, 3, 2)), R2D_REPEAT | R2D_ADDITIVE)
    calls += quads(None, rect(444, 190, 176, 128, TINTS, st=(0, 0, 3, 3)), R2D_REPEAT)
    calls += quads(PANEL, rect(20, 340, 192, 96, st=(-0.5, -0.5, 1.5, 1.5)))
    calls.append(f'DrawTileClear 232 340 192 96 "{BACK}"')
    text = "panel 0..3: repeated, clamped; back; icon; colours; clamped again; tiled"
    calls += caption(text, bottom=True)
    s.frame(EYE, twod=calls)
