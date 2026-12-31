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

GRAD = "/scene/grad.tga"


def gradient(w: int, h: int) -> bytes:
    """red rising to the right, green rising downwards, a little blue, opaque"""
    return bytes(v for y in range(h) for x in range(w) for v in (x * 255 // (w - 1), y * 255 // (h - 1), 64, 255))


@scene("picture", [1])
def image_rgba_pic(s: Scene) -> None:
    """a 64 x 32 gradient made from pixels (RegisterImageRGBA) under the name scene/grad.tga, found by that name as
    any picture: DrawGetPicSize gives its size; DrawPic at its own size, DrawStretchPic and Draw2DQuads stretched
    (dark blue top left, red top right, green bottom left, yellow bottom right)"""
    room(s)
    s.image_rgba(GRAD[1:], 64, 32, gradient(64, 32))
    calls = [
        f'DrawGetPicSize "{GRAD}" -> 64 32',
        f'DrawPic 40 40 "{GRAD}"',
        f'DrawStretchPic 40 120 256 128 "{GRAD}"',
        *quads(GRAD, rect(340, 120, 256, 128)),
    ]
    s.frame(EYE, twod=[*calls, *caption("made from pixels: own size; stretched; 2d quads", bottom=True)])
