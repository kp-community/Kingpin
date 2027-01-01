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

from gen.lightsroom import hand, spot, view_direction
from gen.scene import RLIGHT_SHADOWS, Scene, View
from scenes.common import BELOW_CAPTION, caption, map_end, scene

EYE_AT = (288.0, 1696.0, 46.0)  # kpdm1's pillared hall on a dark floor, as retail_map_kpdm1 looks at it
VIEW: View = {"org": EYE_AT, "ang": (5, 200, 0)}


@scene("picture", "marked", game="retail", differ=[(2, 3, BELOW_CAPTION)])
def retail_lights_flashlight(s: Scene) -> None:
    """kpdm1's pillared hall, first as the map lights it, then with a flashlight held by the player: a shadowed spot
    with a beam at the eye's right hand, shining where the view looks"""
    s.begin("kpdm1")
    map_end(s, "st")
    s.frame(VIEW, twod=caption("warm-up"))
    s.frame(VIEW, twod=caption("kpdm1: the pillared hall, as the map lights it"), shot=True)
    ahead = view_direction(VIEW)
    at = hand(VIEW)
    aim = tuple(a + 300.0 * d for a, d in zip(at, ahead, strict=True))
    flashlight = spot(at, aim, (2.5, 2.4, 2.1), 600.0, (56.0, 28.0), flags=RLIGHT_SHADOWS, beam=0.5)
    s.frame(
        VIEW,
        twod=caption("a flashlight: its pool on the floor, the pillar and the wall lit"),
        shot=True,
        lights=([flashlight], []),
    )
