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

RIMG_SKIN = 1
SKIN, PIC = "/scene/reg_skin.tga", "/scene/reg_pic.tga"


def solid(w: int, h: int, rgba: bytes) -> bytes:
    return rgba * (w * h)


@scene("picture", "marked")
def image_rgba_registration(s: Scene) -> None:
    """two images made from pixels: a magenta one with RIMG_SKIN and a cyan one without. A map registration that does
    not touch them frees the skin, as it frees any unused skin, and keeps the picture, as it keeps every picture: the
    first frame draws both by name, the second (after the registration) only the cyan one"""
    room(s)
    s.image_rgba(SKIN[1:], 16, 16, solid(16, 16, b"\xff\x00\xff\xff"), RIMG_SKIN)
    s.image_rgba(PIC[1:], 16, 16, solid(16, 16, b"\x10\xc0\xd0\xff"))
    calls = [f'DrawStretchPic 40 40 128 128 "{SKIN}"', f'DrawStretchPic 200 40 128 128 "{PIC}"']
    s.frame(EYE, twod=[*calls, *caption("before a registration: magenta skin, cyan picture", bottom=True)], shot=True)
    room(s)
    s.frame(EYE, twod=[*calls, *caption("after it: the skin is gone, the picture stays", bottom=True)], shot=True)
