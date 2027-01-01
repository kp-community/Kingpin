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

from gen.lightsroom import VIEW, enter, point, show
from gen.scene import Scene
from scenes.common import BELOW_CAPTION, scene

WHITE, RED, GREEN, BLUE = (1.0, 1.0, 1.0), (1.0, 0.1, 0.1), (0.1, 1.0, 0.1), (0.2, 0.3, 1.0)
NEAR_WALL = (430.0, 256.0, 40.0)  # 82 units from the far wall, 40 over the floor
ALONE = (256.0, 130.0, 150.0)  # no face within 30 units: the ceiling is 42 away, the glass pane 70


@scene(
    "picture",
    "marked",
    counts={2: {"light_passes": 0}, 3: {"light_passes": 1}},
    same=[(2, 9, BELOW_CAPTION), (3, 10, BELOW_CAPTION), (3, 11, BELOW_CAPTION)],
    differ=[
        (2, 3, BELOW_CAPTION),
        (3, 4, BELOW_CAPTION),
        (4, 5, BELOW_CAPTION),
        (5, 6, BELOW_CAPTION),
        (3, 7, BELOW_CAPTION),
        (3, 8, BELOW_CAPTION),
    ],
)
def lights_point_kinds(s: Scene) -> None:
    """gen_lights from its eye, a point light near the far wall and the floor. 1: no light (the hall is dim). 2:
    a white light of range 260, a pool on the floor and the wall. 3, 4, 5: the same light red, green, blue. 6:
    range 60, a pool on the floor only. 7: range 400, most of the hall lit. 8: a light whose range reaches no
    face: the picture of 1. 9, 10: the light of 2 with gl_ztrick 1, in two frames so that both depth functions
    are met: the picture of 2. The frame numbers of the counts and the pairs are one past the numbers here
    (frame 1 is the warm-up): frame 2 has no light and no pass, frame 3 has one pass"""
    enter(s)
    show(s, "no light: the dim hall")
    for text, colour, reach in (
        ("white point light, range 260", WHITE, 260.0),
        ("the same light red", RED, 260.0),
        ("the same light green", GREEN, 260.0),
        ("the same light blue", BLUE, 260.0),
        ("range 60: the floor only", WHITE, 60.0),
        ("range 400: most of the hall", WHITE, 400.0),
    ):
        show(s, text, [point(NEAR_WALL, colour, reach)])
    show(s, "range 30 reaching nothing: as the first", [point(ALONE, WHITE, 30.0)])
    s.cvar("gl_ztrick", "1")
    for _ in range(2):
        show(s, "gl_ztrick 1: as the second", [point(NEAR_WALL, WHITE, 260.0)], VIEW)
    s.cvar("gl_ztrick", "0")
