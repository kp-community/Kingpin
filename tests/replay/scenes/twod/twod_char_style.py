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

R2D_CHAR_ITALIC = 1


def styled(x: int, y: int, text: str, rgba: str, style: int) -> list[str]:
    return [f"DrawCharStyle {x + 8 * k} {y} {ord(c)} {rgba} {style}" for k, c in enumerate(text) if c != " "]


@scene("picture", [1])
def twod_char_style(s: Scene) -> None:
    """DrawCharStyle: upright and italic white text, italic in red, green and blue, italic at half opacity over a light
    band; calls that must draw nothing (rgba NULL, style bits not defined); at 2D scale 3, upright and italic once
    more"""
    room(s)
    calls = styled(40, 30, "Upright 0123", "1,1,1,1", 0)
    calls += styled(40, 50, "Italic 0123", "1,1,1,1", R2D_CHAR_ITALIC)
    calls += styled(40, 70, "Red", "1,0.2,0.2,1", R2D_CHAR_ITALIC)
    calls += styled(80, 70, "Green", "0.2,1,0.2,1", R2D_CHAR_ITALIC)
    calls += styled(136, 70, "Blue", "0.3,0.5,1,1", R2D_CHAR_ITALIC)
    calls.append("DrawFillRGBAlpha 32 86 200 14 0.8 0.8 0.8 1")
    calls += styled(40, 90, "Half opacity", "0,0,0,0.5", R2D_CHAR_ITALIC)
    calls += [f"DrawCharStyle {300 + 8 * k} 30 65 null 0" for k in range(8)]
    calls += styled(300, 50, "XXXXXXXX", "1,0,0,1", 2)
    calls += styled(300, 70, "XXXXXXXX", "1,0,0,1", 0x80000001)
    text = "char style: upright, italic, colours, half opacity; scale 3"
    calls += [*caption(text, bottom=True), "Set2DScale 3"]
    calls += styled(14, 50, "Upright", "1,1,0.4,1", 0)
    calls += styled(14, 62, "Italic", "1,1,0.4,1", R2D_CHAR_ITALIC)
    s.frame(EYE, twod=calls)
