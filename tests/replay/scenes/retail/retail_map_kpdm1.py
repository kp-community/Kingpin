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
from scenes.common import KPDM1_STREET, caption, map_end, scene


@scene("picture", [1, 2, 3, 4], game="retail")
def retail_map_kpdm1(s: Scene) -> None:
    """kpdm1, a map of the original game, from four places: the street at the player start, the sky above it (st), a
    staircase and a pillared hall; the world's textures and lightmaps"""
    s.begin("kpdm1")
    map_end(s, "st")
    s.frame(KPDM1_STREET, twod=caption("kpdm1 street: brick fronts, boards, lit windows"))
    s.frame({"org": (-328, 1384, 302), "ang": (-60, 0, 0)}, twod=caption("kpdm1 sky st above the roofs"))
    s.frame({"org": (-1512, 2600, 46), "ang": (5, 315, 0)}, twod=caption("kpdm1: a staircase, beams, lamps"))
    s.frame({"org": (288, 1696, 46), "ang": (5, 200, 0)}, twod=caption("kpdm1: pillars on a dark floor"))
