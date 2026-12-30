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

RIMG_REPEAT = 2
CLAMPED, REPEATED = "/scene/clamped.tga", "/scene/repeated.tga"


def quarters(n: int) -> bytes:
    """n x n pixels in four squares: red top left, green top right, blue bottom left, white bottom right"""
    colours = (b"\xe0\x20\x20\xff", b"\x20\xc0\x20\xff", b"\x20\x40\xe0\xff", b"\xff\xff\xff\xff")
    return b"".join(colours[(y * 2 // n) * 2 + x * 2 // n] for y in range(n) for x in range(n))


@scene("picture", [1])
def image_rgba_repeat(s: Scene) -> None:
    """the same 16 x 16 pixels made twice, without and with RIMG_REPEAT, each filling a box with DrawTileClear, which
    draws the picture once every 64 pixels from the screen's top left and relies on the texture's own wrap mode. The
    box on the left starts at the screen's corner: one copy of the picture, then its edge texels stretched to the
    right (green, white) and downwards (blue, white). The box on the right repeats the picture across it"""
    room(s)
    s.image_rgba(CLAMPED[1:], 16, 16, quarters(16))
    s.image_rgba(REPEATED[1:], 16, 16, quarters(16), RIMG_REPEAT)
    calls = [f'DrawTileClear 0 0 288 192 "{CLAMPED}"', f'DrawTileClear 320 0 320 192 "{REPEATED}"']
    s.frame(EYE, twod=[*calls, *caption("left: edges (no flag); right: RIMG_REPEAT", bottom=True)])
