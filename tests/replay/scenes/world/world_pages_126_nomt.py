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
from gen.tiles import VIEW
from scenes.common import BELOW_CAPTION, caption, room, scene

HALF = {1: (0.5, 0.5, 0.5)}  # style 1, an animated style, at half


@scene("picture", [1, 2, 3, 4], differ=[(2, 3, BELOW_CAPTION)])
def world_pages_126_nomt(s: Scene) -> None:
    """the 4,032-tile map of 126 lightmap pages with gl_ext_multitexture 0, which changes nothing now: the world is
    drawn with two texture units whatever the cvar says, so these are the pictures of world_pages_126's map. Frames 1
    and 2: every tile from its own page; frame 3: an animated style changed, every tile built into the dynamic page;
    frame 4: the triangle outlines of every tile (gl_showtris)"""
    s.cvar("gl_ext_multitexture", "0")
    s.restart()
    room(s, "gen_t3_pages126")
    s.frame(VIEW, twod=caption("no multitexture: first frame, 126 pages blended"))
    s.frame(VIEW, twod=caption("no multitexture: 126 pages blended, one colour in 17"))
    s.frame(VIEW, styles=HALF, twod=caption("style 1 at half: tiles built on the dynamic page"))
    s.cvar("gl_showtris", "1")
    s.frame(VIEW, styles=HALF, twod=caption("triangle outlines of every tile"))
