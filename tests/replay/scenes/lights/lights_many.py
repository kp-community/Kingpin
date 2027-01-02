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

from gen.lightsroom import LightMember, arrow, enter, point, show, spot
from gen.scene import RLIGHT_SHADOWS, LightRecord, Scene
from scenes.common import BELOW_CAPTION, scene

COLOURS = [(1.0, 0.3, 0.3), (0.3, 1.0, 0.3), (0.4, 0.5, 1.0), (1.0, 0.9, 0.3), (0.3, 1.0, 1.0), (1.0, 0.4, 1.0)]
TINTS = [
    (255, 255, 255),
    (255, 120, 120),
    (120, 255, 120),
    (120, 160, 255),
    (255, 230, 100),
    (120, 255, 255),
    (255, 140, 255),
    (255, 180, 100),
]
POINT_ROWS = (250.0, 340.0, 430.0)  # the x of three rows of point lights: six, six and five
ROW_Y = [70.0 + 75.0 * k for k in range(6)]


def points() -> list[LightRecord]:
    """17 small point lights over the floor, in rows of six, six and five"""
    places = [(x, y) for x in POINT_ROWS for y in ROW_Y][:17]
    return [point((x, y, 30.0), COLOURS[k % 6], 60.0) for k, (x, y) in enumerate(places)]


def ceiling_spots(xs: list[float], ys: list[float], **more: LightMember) -> list[LightRecord]:
    """a spot light under the ceiling over each (x, y), shining at the floor below it"""
    return [
        spot((x, y, 180.0), (x, y, 0.0), COLOURS[k % 6], 260.0, (40.0, 20.0), **more)
        for k, (x, y) in enumerate((x, y) for x in xs for y in ys)
    ]


@scene(
    "picture",
    "marked",
    counts={
        2: {"light_passes": 2},
        3: {"light_passes": 2},
        4: {"light_passes": 1, "light_cells": 8},
        5: {"light_cells": 1},
        6: {"light_cells": 8},
    },
    differ=[(4, 5, BELOW_CAPTION), (4, 6, BELOW_CAPTION)],
)
def lights_many(s: Scene) -> None:
    """gen_lights with more lights than one pass holds. 1: 17 point lights, 16 to a pass (two passes). 2: eight
    spot lights, each with a cookie picture of its own, seven cookies to a pass (two passes). 3: nine spot
    lights with the shadow flag: eight get a cell and the ninth is unshadowed (eight cells, one pass). 4: the
    same nine with r_light_shadowcells 1 (one cell). 5: the same nine with r_light_shadowsize 256 (smaller
    cells, eight cells). The frame numbers of the counts and the pairs are one past the numbers here (frame 1 is
    the warm-up)"""
    _, cookies = enter(s, cookies=[arrow(t) for t in TINTS])
    show(s, "17 point lights: two passes", points())
    show(
        s,
        "8 spots with 8 cookies: two passes",
        [
            {**c, "cookie": h}
            for c, h in zip(ceiling_spots([330.0, 430.0], [90.0, 190.0, 320.0, 420.0]), cookies, strict=True)
        ],
    )
    nine = ceiling_spots([330.0, 400.0, 470.0], [130.0, 256.0, 380.0], flags=RLIGHT_SHADOWS)
    show(s, "9 shadowed spots: 8 cells", nine)
    s.cvar("r_light_shadowcells", "1")
    show(s, "r_light_shadowcells 1: one cell", nine)
    s.cvar("r_light_shadowcells", "8")
    s.cvar("r_light_shadowsize", "256")
    show(s, "r_light_shadowsize 256: smaller cells", nine)
