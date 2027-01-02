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

from gen.lightsroom import VIEW, around, enter, show, spot
from gen.scene import RLIGHT_SHADOWS, Scene, View
from scenes.common import BELOW_CAPTION, scene

WHITE = (1.0, 1.0, 1.0)
BEAM_AT, BEAM_AIM = (130.0, 256.0, 130.0), (400.0, 256.0, 40.0)  # the cone crosses the pillar (x 240..272, 128 high)
SIDE: View = {"org": (200.0, 60.0, 90.0), "ang": (5, 90, 0)}  # the beam seen from its side
GLOW_AT = (350.0, 200.0, 80.0)  # in view, clear of the pillar and the glass pane
HIDDEN_AT = (350.0, 256.0, 60.0)  # behind the pillar, seen from the eye
GLOW = around(VIEW, GLOW_AT, 48)
FLARE = {"flare": 1.0, "flare_size": 40.0}


@scene(
    "picture",
    "marked",
    same=[(5, 6, BELOW_CAPTION), (9, 10, BELOW_CAPTION)],
    differ=[
        (2, 3, BELOW_CAPTION),
        (2, 4, BELOW_CAPTION),
        (2, 5, BELOW_CAPTION),
        (7, 8, GLOW),
        (7, 9, GLOW),
        (7, 10, GLOW),
    ],
)
def lights_beams_flares(s: Scene) -> None:
    """gen_lights, the light's cone in the air and its glow, the beams seen from the side of the hall. 1: a spot
    with beam 1 and no shadow flag: the cone shows in the air all the way, through the pillar. 2: with the flag
    (a cell): the cone stops at the pillar. 3: r_light_beams 0.5: the cone half as bright. 4: r_light_beams 0:
    no cone. 5: a spot with beam 0: the picture of 4. The flares' lights reach no face (range 8), so only the
    glow differs in its region. 6: a spot aimed at the eye with a flare: a glow on its origin. 7: the same spot
    aimed elsewhere: the eye is outside its cone and the glow is not drawn. 8: the light behind the pillar: no
    glow. 9: r_light_flares 0: no glow, the picture of 8. The frame numbers of the counts and the pairs are one
    past the numbers here (frame 1 is the warm-up)"""
    enter(s)
    cone = spot(BEAM_AT, BEAM_AIM, WHITE, 400.0, (30.0, 20.0), beam=1.0)
    show(s, "beam 1 without shadows: through the pillar", [cone], SIDE)
    show(s, "beam 1 with shadows: stopped by the pillar", [{**cone, "flags": RLIGHT_SHADOWS}], SIDE)
    s.cvar("r_light_beams", "0.5")
    show(s, "r_light_beams 0.5", [cone], SIDE)
    s.cvar("r_light_beams", "0")
    show(s, "r_light_beams 0: no cone", [cone], SIDE)
    s.cvar("r_light_beams", "1")
    show(s, "a spot with beam 0: no cone", [{**cone, "beam": 0.0}], SIDE)
    toward = spot(GLOW_AT, VIEW["org"], WHITE, 8.0, (60.0, 30.0), flare_origin=GLOW_AT, **FLARE)
    show(s, "flare on axis: a glow", [toward])
    away = spot(GLOW_AT, (450.0, 100.0, 0.0), WHITE, 8.0, (60.0, 30.0), flare_origin=GLOW_AT, **FLARE)
    show(s, "flare off axis, outside the cone: no glow", [away])
    hidden = spot(HIDDEN_AT, VIEW["org"], WHITE, 8.0, (60.0, 30.0), flare_origin=HIDDEN_AT, **FLARE)
    show(s, "flare behind the pillar: no glow", [hidden])
    s.cvar("r_light_flares", "0")
    show(s, "r_light_flares 0: no glow", [toward])
