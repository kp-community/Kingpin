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

NAME = "/scene/remade.tga"


def checker_bytes(w: int, h: int, a: bytes, b: bytes, cell: int) -> bytes:
    """w x h pixels in squares of cell pixels, a at the top left"""
    return b"".join(a if (x // cell + y // cell) % 2 == 0 else b for y in range(h) for x in range(w))


def stripes(w: int, h: int, a: bytes, b: bytes, cell: int) -> bytes:
    """w x h pixels in columns of cell pixels, a at the left"""
    return b"".join(a if (x // cell) % 2 == 0 else b for _ in range(h) for x in range(w))


@scene("picture", "marked")
def image_rgba_remake(s: Scene) -> None:
    """one name made from pixels twice: first a 32 x 32 dark red and white checker, then 64 x 16 dark blue and yellow
    stripes. The second call remakes the image under the same handle: the box whose skin is the first call's handle
    shows the stripes in the second frame, DrawGetPicSize gives the new size, DrawPic and DrawStretchPic draw the
    stripes, and DrawPicColor (the picture's brightness tinted green: dark and light green) shows stripes, not the
    checker, as its copy is made again"""
    (box,), _ = room(s, models=["models/gen/box.md2"])
    first = s.image_rgba(NAME[1:], 32, 32, checker_bytes(32, 32, b"\x90\x10\x10\xff", b"\xff\xff\xff\xff", 8))
    ents: list[Entity] = [{"model": box, "origin": (180, 128, 0), "skin": first}]
    draws = [
        f'DrawPic 20 20 "{NAME}"',
        f'DrawStretchPic 120 20 128 64 "{NAME}"',
        f'DrawPicColor 280 20 "{NAME}" 0,1,0,1',
    ]
    s.frame(EYE, ents, twod=[f'DrawGetPicSize "{NAME}" -> 32 32', *draws, *caption("first: red checker")], shot=True)
    s.image_rgba(NAME[1:], 64, 16, stripes(64, 16, b"\x10\x20\x80\xff", b"\xf0\xe0\x20\xff", 8))
    text = "made again: blue and yellow stripes"
    s.frame(EYE, ents, twod=[f'DrawGetPicSize "{NAME}" -> 64 16', *draws, *caption(text)], shot=True)
