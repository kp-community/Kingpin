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
from scenes.common import caption, room, scene


@scene("picture", "marked")
def image_npot_clarity(s: Scene) -> None:
    """a map whose floor is a 48 x 40 TGA with a .props (the clarity filter and sharpening), uploaded at its own size
    (gl_pow2 0, so the mip levels of a size that is not a power of two are made too), and small 8-bit pictures (the
    scrap)"""
    s.cvar("gl_pow2", "0")
    s.restart()
    room(s, "gen_img", pics=["/pics/gen_cross.pcx", "/pics/ch1.pcx"])
    s.frame(
        {"org": (60, 128, 60), "ang": (20, 0, 0)},
        [],
        twod=[
            *caption("image: npot floor with clarity"),
            'DrawPic 300 200 "/pics/gen_cross.pcx"',
            'DrawPic 330 200 "/pics/ch1.pcx"',
        ],
        shot=True,
    )
