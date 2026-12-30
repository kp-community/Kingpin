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

from gen.scene import Scene
from gen.tiles import VIEW
from scenes.common import caption, room, scene

HALF = {1: (0.5, 0.5, 0.5)}  # style 1, an animated style, at half
LIGHT = ((20.0, 24.0, 24.0), (1.0, 0.5, 0.5), 45.0)  # in front of the wide tile, which is the top left cell


@scene("picture", [1, 2, 3], differ=[(2, 3, (0, 32, 256, 224))])
def world_lightmap_large_nomt(s: Scene) -> None:
    """the map of world_lightmap_large without multitexture: its lightmaps are blended from the page's chain; with an
    animated style changed every tile is built into the dynamic page, which is as large as the others (256 x 256), and
    with a dynamic light on the wide tile too"""
    s.cvar("gl_ext_multitexture", "0")
    s.restart()
    room(s, "gen_t3_large")
    s.frame(VIEW, twod=caption("no multitexture: the page blended"))
    s.frame(VIEW, styles=HALF, twod=caption("style 1 at half: tiles built on the dynamic page"))
    s.frame(VIEW, styles=HALF, dlights=[LIGHT], twod=caption("a dynamic light on the wide tile"))
