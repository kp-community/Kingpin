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
from scenes.common import caption, map_end, scene


@scene("picture", [1, 2], game="retail")
def retail_map_sy1(s: Scene) -> None:
    """sy1, the first map of the original game's story (sky hl), from its player start: north and south"""
    s.begin("sy1")
    map_end(s, "hl")
    eye = (448, -768, 174)
    s.frame({"org": eye, "ang": (5, 90, 0)}, twod=caption("sy1 start, looking north"))
    s.frame({"org": eye, "ang": (5, 270, 0)}, twod=caption("sy1 start, looking south"))
