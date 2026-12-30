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
from scenes.common import EYE, caption, room, scene

RIMG_SKIN = 1


def quarters(n: int) -> bytes:
    """n x n pixels in four squares: orange top left, purple top right, cyan bottom left, white bottom right"""
    colours = (b"\xf0\x80\x10\xff", b"\x80\x20\xc0\xff", b"\x10\xc0\xd0\xff", b"\xff\xff\xff\xff")
    return b"".join(colours[(y * 2 // n) * 2 + x * 2 // n] for y in range(n) for x in range(n))


@scene("picture", [2])
def image_rgba_skin(s: Scene) -> None:
    """a 32 x 32 skin made from pixels with RIMG_SKIN (mipmapped, filtered as a model skin), set as the skin of the
    box on the left; the box on the right has its own skin from its file"""
    (box,), _ = room(s, models=["models/gen/box.md2"])
    skin = s.image_rgba("scene/skin.tga", 32, 32, quarters(32), RIMG_SKIN)
    e: list[Entity] = [
        {"model": box, "origin": (180, 150, 0), "skin": skin},
        {"model": box, "origin": (180, 100, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("left: skin made from pixels; right: the model's own"))
