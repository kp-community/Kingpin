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

from gen.lightsroom import ARROW, arrow, point, show, spot
from gen.scene import Scene
from scenes.common import BELOW_CAPTION, EYE, caption, scene

LAMPS = [
    ((80.0, 60.0, 50.0), (1.0, 0.25, 0.2)),
    ((150.0, 200.0, 60.0), (0.2, 0.9, 0.3)),
    ((210.0, 100.0, 40.0), (0.25, 0.35, 1.0)),
]


@scene("picture", "marked", differ=[(2, 3, BELOW_CAPTION)])
def lights_showcase_lamps(s: Scene) -> None:
    """gen_rooms, a lit room (its baked light is bright), without and with scene lights: three coloured point
    lights (red, green, blue) low in room A and a spot lamp under the ceiling with an arrow cookie shining at
    the wall beside the doorway. The lit surfaces keep their detail (headroom) and the brightest spots roll off
    instead of clipping (shoulder). The frame numbers of the counts and the pairs are one past the numbers here
    (frame 1 is the warm-up)"""
    s.begin("gen_rooms")
    cookie = s.image_rgba("lights/cookie0", ARROW, ARROW, arrow())
    s.sky("gen")
    s.end()
    s.frame(EYE, twod=caption("warm-up"))
    show(s, "a lit room, no scene light", (), EYE)
    lamp = spot((20.0, 128.0, 120.0), (256.0, 208.0, 64.0), (1.0, 0.95, 0.8), 400.0, (40.0, 40.0), cookie=cookie)
    show(s, "three coloured lights and a cookie lamp", [lamp, *(point(at, c, 140.0) for at, c in LAMPS)], EYE)
