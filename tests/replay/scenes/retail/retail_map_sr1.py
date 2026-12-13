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


@scene("picture", [1, 2, 3], game="retail")
def retail_map_sr1(s: Scene) -> None:
    """sr1, a story map of the original game, from its three player starts (sky sr)"""
    s.begin("sr1")
    map_end(s, "sr")
    s.frame({"org": (768, 1328, 78), "ang": (5, 90, 0)}, twod=caption("sr1, first start"))
    s.frame({"org": (2448, 1920, -82), "ang": (5, 180, 0)}, twod=caption("sr1, second start"))
    s.frame({"org": (-1788, 2720, 46), "ang": (5, 225, 0)}, twod=caption("sr1, third start"))
