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
from scenes.common import EYE, caption, room, scene, solid

PANEL = "/pics/gen_panel.tga"
LONGEST = "scene/" + "l" * 53 + ".tga"  # MAX_QPATH - 1 characters
TOO_LONG = "scene/" + "t" * 54 + ".tga"  # MAX_QPATH characters
SHORTEST = "a.tga"
SIZE = "refused: the width or height is under 1 or over the largest texture"


@scene(
    "picture",
    [1],
    refuses="RegisterImageRGBA",
    logs=[
        "RegisterImageRGBA: NULL (4 x 4) refused: no name",
        "RegisterImageRGBA: abcd (4 x 4) refused: the name is shorter than 5 characters",
        f"RegisterImageRGBA: {TOO_LONG} (4 x 4) refused: the name is longer than MAX_QPATH - 1 characters",
        "RegisterImageRGBA: scene/nopixels.tga (4 x 4) refused: no pixels",
        f"RegisterImageRGBA: scene/zero.tga (0 x 4) {SIZE}",
        f"RegisterImageRGBA: scene/negative.tga (-1 x 4) {SIZE}",
        f"RegisterImageRGBA: scene/wide.tga (16385 x 1) {SIZE}",
        f"RegisterImageRGBA: scene/over.tga (4097 x 1) {SIZE}",
        f"RegisterImageRGBA: scene/tall.tga (1 x 4097) {SIZE}",
        "RegisterImageRGBA: scene/flag.tga (4 x 4) refused: an unknown flag",
        "RegisterImageRGBA: pics/gen_panel.tga (4 x 4) refused: an image loaded from a file has the name",
        "RegisterImageRGBA: PICS/Gen_Panel.TGA (4 x 4) refused: an image loaded from a file has the name",
    ],
)
def image_rgba_refused(s: Scene) -> None:
    """RegisterImageRGBA refuses, each with NULL and one line: a NULL name, a name of 4 characters and one of MAX_QPATH,
    NULL pixels, 0, -1, 16385 and 4097 pixels wide and 4097 high (the renderer's largest image is 4096), the flag 16,
    and the name of a picture loaded from its file (as given and in capitals). Names of 5 and of MAX_QPATH - 1
    characters are made. Drawn: the file's panel (unchanged), green from the 5-character name and blue from the
    longest"""
    room(s, pics=[PANEL])
    red = solid(4, 4, b"\xff\x00\x00\xff")
    s.image_rgba(None, 4, 4, red, made=False)
    s.image_rgba("abcd", 4, 4, red, made=False)
    s.image_rgba(TOO_LONG, 4, 4, red, made=False)
    s.image_rgba("scene/nopixels.tga", 4, 4, None, made=False)
    s.image_rgba("scene/zero.tga", 0, 4, b"", made=False)
    s.image_rgba("scene/negative.tga", -1, 4, b"", made=False)
    s.image_rgba("scene/wide.tga", 16385, 1, b"", made=False)
    s.image_rgba("scene/over.tga", 4097, 1, b"", made=False)
    s.image_rgba("scene/tall.tga", 1, 4097, b"", made=False)
    s.image_rgba("scene/flag.tga", 4, 4, red, 16, made=False)
    s.image_rgba(PANEL[1:], 4, 4, red, made=False)
    s.image_rgba("PICS/Gen_Panel.TGA", 4, 4, red, made=False)
    s.image_rgba(SHORTEST, 4, 4, solid(4, 4, b"\x00\xff\x00\xff"))
    s.image_rgba(LONGEST, 4, 4, solid(4, 4, b"\x00\x00\xff\xff"))
    calls = [
        f'DrawStretchPic 40 40 128 64 "{PANEL}"',
        f'DrawStretchPic 200 40 64 64 "/{SHORTEST}"',
        f'DrawStretchPic 300 40 64 64 "/{LONGEST}"',
    ]
    s.frame(EYE, twod=[*calls, *caption("refused: none drawn; panel from its file, green, blue", bottom=True)])
