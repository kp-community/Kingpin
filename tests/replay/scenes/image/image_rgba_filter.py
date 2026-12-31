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
from scenes.common import EYE, RIMG_EXACT, RIMG_NEAREST, caption, quarters, room, scene

NAME = "/scene/filter.tga"
# orange top left, purple top right, cyan bottom left, white bottom right
COLOURS = (b"\xf0\x80\x10\xff", b"\x80\x20\xc0\xff", b"\x10\xc0\xd0\xff", b"\xff\xff\xff\xff")
AREA = (160, 96, 480, 416)  # where the picture is drawn; its edges are on the 32 x 32 tiles the frames are compared by


@scene("picture", [2, 3, 5, 6], same=[(2, 5, AREA), (3, 6, AREA)], differ=[(2, 3, AREA)])
def image_rgba_filter(s: Scene) -> None:
    """a 2 x 2 picture of four colours made from pixels and stretched to 320 x 320, made again under one name. With
    gl_texturemode GL_NEAREST: RIMG_EXACT and RIMG_NEAREST give four sharp squares (frame 2); RIMG_EXACT alone blends
    them (frame 3). With gl_texturemode GL_LINEAR_MIPMAP_NEAREST the same two give the same pictures (frames 5 and 6):
    the flags choose the filter, not the player's setting"""
    room(s)
    pixels = quarters(2, COLOURS)
    draw = f'DrawStretchPic {AREA[0]} {AREA[1]} {AREA[2] - AREA[0]} {AREA[3] - AREA[1]} "{NAME}"'
    for mode in ("GL_NEAREST", "GL_LINEAR_MIPMAP_NEAREST"):
        s.cvar("gl_texturemode", mode)
        s.frame(EYE, twod=caption(f"gl_texturemode {mode.lower()}"))  # the renderer takes the mode at this frame
        for flags, text in ((RIMG_EXACT | RIMG_NEAREST, "exact, nearest: sharp"), (RIMG_EXACT, "exact: blended")):
            s.image_rgba(NAME[1:], 2, 2, pixels, flags)
            s.frame(EYE, twod=[draw, *caption(f"{mode.lower()}, {text}")])
