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

from gen.lightsroom import enter, point, show, spot
from gen.scene import RLIGHT_SHADOWS, Scene, View
from scenes.common import BELOW_CAPTION, scene

WHITE = (1.0, 1.0, 1.0)
SPOT_AT, SPOT_AIM = (170.0, 256.0, 185.0), (256.0, 256.0, 40.0)  # over the eye's side, shining at the pillar's foot
LAMP = (200.0, 200.0, 90.0)  # a point light beside the pillar (x, y 240..272), on the side of the eye
CORNER: View = {"org": (60.0, 100.0, 90.0), "ang": (15, 45, 0)}  # the far corner, behind the pillar
FAR_X: View = {"org": (60.0, 100.0, 90.0), "ang": (15, 0, 0)}  # the wall at x = 512
FAR_Y: View = {"org": (60.0, 100.0, 90.0), "ang": (15, 90, 0)}  # the wall at y = 512
BACK: View = {"org": (450.0, 450.0, 90.0), "ang": (15, 225, 0)}  # the walls at x = 0 and y = 0


@scene(
    "picture",
    "marked",
    counts={
        2: {"light_cells": 1},
        3: {"light_cells": 0},
        4: {"light_cells": 0},
        5: {"light_cells": 6},
        6: {"light_cells": 6},
        7: {"light_cells": 6},
        8: {"light_cells": 6},
        9: {"light_cells": 0},
    },
    same=[(3, 4, BELOW_CAPTION), (3, 9, BELOW_CAPTION)],
    differ=[(2, 3, BELOW_CAPTION)],
)
def lights_shadows(s: Scene) -> None:
    """gen_lights, shadows. 1: a spot light with the shadow flag over the pillar: the pillar's shadow falls on
    the floor behind it (one cell; its nearclip is 0, which the renderer holds to its least near plane). 2: the
    same light without the flag: no shadow. 3: the flag with r_light_shadows 0: the picture of 2 (no cell). 4,
    5, 6, 7: a point light with the flag beside the pillar seen from a corner of the hall, then the walls at x =
    512, at y = 512, and at x = 0 and y = 0: the shadow of the pillar on the floor and the walls, with no seam
    where the light's six faces meet (six cells each). 8: the flag with a nearclip as large as the range:
    nothing casts, the light is drawn unshadowed (no cell): the picture of 2. The frame numbers of the counts
    and the pairs are one past the numbers here (frame 1 is the warm-up)"""
    enter(s)
    shadowed = spot(SPOT_AT, SPOT_AIM, WHITE, 300.0, (90.0, 60.0), flags=RLIGHT_SHADOWS)
    show(s, "spot with shadows: the pillar's shadow", [shadowed])
    show(s, "the same spot without the flag", [spot(SPOT_AT, SPOT_AIM, WHITE, 300.0, (90.0, 60.0))])
    s.cvar("r_light_shadows", "0")
    show(s, "flag set, r_light_shadows 0: as the last", [shadowed])
    s.cvar("r_light_shadows", "1")
    lamp = point(LAMP, WHITE, 400.0, flags=RLIGHT_SHADOWS)
    show(s, "point light with shadows: the corner", [lamp], CORNER)
    show(s, "the same light: the wall at x = 512", [lamp], FAR_X)
    show(s, "the same light: the wall at y = 512", [lamp], FAR_Y)
    show(s, "the same light: the walls at x = 0 and y = 0", [lamp], BACK)
    unshadowed = spot(SPOT_AT, SPOT_AIM, WHITE, 300.0, (90.0, 60.0), flags=RLIGHT_SHADOWS, nearclip=300.0)
    show(s, "flag, nearclip = range: unshadowed, as 2", [unshadowed])
