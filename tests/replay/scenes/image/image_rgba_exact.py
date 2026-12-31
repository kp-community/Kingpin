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

from gen.scene import Entity, Scene
from scenes.common import EYE, RIMG_EXACT, RIMG_SKIN, caption, quarters, room, scene

PLAIN, EXACT = "/scene/plain.tga", "/scene/exact.tga"
# orange top left, purple top right, cyan bottom left, white bottom right
COLOURS = (b"\xf0\x80\x10\xff", b"\x80\x20\xc0\xff", b"\x10\xc0\xd0\xff", b"\xff\xff\xff\xff")


def steps(w: int, h: int) -> bytes:
    """w x h pixels in columns of grey steps, 0 to 255; the top left pixel is red with alpha 0"""
    px = [bytes((x * 255 // (w - 1),) * 3 + (255,)) for _ in range(h) for x in range(w)]
    px[0] = b"\xff\x00\x00\x00"
    return b"".join(px)


@scene("picture", [2])
def image_rgba_exact(s: Scene) -> None:
    """the same pixels made without (left) and with RIMG_EXACT (right), with gl_pow2 1 and gl_picmip 1. Top: a 24 x 12
    picture of grey steps whose top left pixel is red with alpha 0, stretched. Left, it is resized to 32 x 16 and the
    clear pixel takes its neighbour's dark colour; right, the clear corner has a red edge. Below: two boxes with a
    24 x 24 skin of four colours: the left one is brightened as a skin file is, the right one is not"""
    for name, value in (("gl_pow2", "1"), ("gl_picmip", "1")):
        s.cvar(name, value)
    s.restart()
    (box,), _ = room(s, models=["models/gen/box.md2"])
    s.image_rgba(PLAIN[1:], 24, 12, steps(24, 12))
    s.image_rgba(EXACT[1:], 24, 12, steps(24, 12), RIMG_EXACT)
    skin = s.image_rgba("scene/skin_plain.tga", 24, 24, quarters(24, COLOURS), RIMG_SKIN)
    exact = s.image_rgba("scene/skin_exact.tga", 24, 24, quarters(24, COLOURS), RIMG_SKIN | RIMG_EXACT)
    e: list[Entity] = [
        {"model": box, "origin": (180, 150, 0), "skin": skin},
        {"model": box, "origin": (180, 100, 0), "skin": exact},
    ]
    calls = [f'DrawStretchPic 20 20 288 144 "{PLAIN}"', f'DrawStretchPic 332 20 288 144 "{EXACT}"']
    for _ in range(2):
        s.frame(EYE, e, twod=[*calls, *caption("left: brightened and resized; right: RIMG_EXACT", bottom=True)])
