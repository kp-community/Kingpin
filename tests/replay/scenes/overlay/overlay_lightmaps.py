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


@scene("picture", "marked", differ=[(1, 2, (0, 288, 640, 480))])
def overlay_lightmaps(s: Scene) -> None:
    """a map with an overlay whose floor has two lightmap layers (light styles 0 and 1) and whose north wall has one
    (.hdr files in raw 1999 lightmap bytes): drawn with the switchable style at full, then off"""
    room(s, "gen_ovl_lm")
    s.frame(EYE, [], styles={1: (1.0, 1.0, 1.0)}, twod=caption("overlay lightmaps: style 1 on"), shot=True)
    s.frame(EYE, [], styles={1: (0.0, 0.0, 0.0)}, twod=caption("overlay lightmaps: style 1 off"), shot=True)
