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
from scenes.common import EYE, caption, quads, rect, room, scene

FRAMED = "/pics/gen_framed.pcx"


@scene("picture", [1])
def twod_quads_pcx(s: Scene) -> None:
    """Draw2DQuads with a small 8-bit .pcx picture framed by its red edge texels (blue inside), magnified: at s, t 0..1
    (red to the quad's edges), from -0.5 to 1.5 (the edge texels stretched out to the quad's edges, no repeat) and its
    top left quarter; then DrawStretchPic of it, and the picture drawn by name with no leading slash"""
    room(s, pics=[FRAMED])
    calls = quads(FRAMED, rect(20, 20, 160, 160))
    calls += quads(FRAMED, rect(200, 20, 160, 160, st=(-0.5, -0.5, 1.5, 1.5)))
    calls += quads(FRAMED, rect(380, 20, 160, 160, st=(0, 0, 0.5, 0.5)))
    calls.append(f'DrawStretchPic 20 220 160 160 "{FRAMED}"')
    calls += quads("gen_cross", rect(200, 220, 160, 160))
    text = "framed pcx: 0..1, -0.5..1.5, quarter; stretchpic; cross"
    s.frame(EYE, twod=[*calls, *caption(text, bottom=True)])
