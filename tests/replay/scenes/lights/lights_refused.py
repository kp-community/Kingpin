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

from gen.lightsroom import EYE, VIEW, enter, point, show, spot
from gen.scene import RDF_NOWORLDMODELALPHA, RLIGHT_SHADOWS, Entity, Scene, View
from scenes.common import BELOW_CAPTION, scene

WHITE = (1.0, 1.0, 1.0)
GOOD = [
    spot((120.0, 256.0, 170.0), (420.0, 256.0, 20.0), WHITE, 500.0, (60.0, 30.0)),
    point((430.0, 256.0, 40.0), (1.0, 0.3, 0.3), 200.0),
]
AWAY: View = {"org": EYE, "ang": (10, 90, 0)}  # looking along +y: a model at x = 220, y = 256 is out of the view


@scene(
    "picture",
    "marked",
    counts={
        2: {"light_passes": 0},
        3: {"light_passes": 1},
        4: {"light_passes": 0},
        5: {"light_passes": 0},
        7: {"light_passes": 0},
        8: {"light_passes": 0},
    },
    same=[
        (2, 4, BELOW_CAPTION),
        (2, 5, BELOW_CAPTION),
        (3, 6, BELOW_CAPTION),
        (2, 7, BELOW_CAPTION),
    ],
    differ=[(2, 3, BELOW_CAPTION)],
)
def lights_refused(s: Scene) -> None:
    """gen_lights, what the renderer does not draw and survives. 1: no set. 2: a spot and a red point light. 3: a set
    the renderer refuses (a count below 0) with a frame after it: the picture of 1. 4: the set of 2 with r_lights 0: the
    picture of 1. 5: a bad light (range 0) between the two good ones: the picture of 2. 6: a light behind the view: no
    pass, the picture of 1. 7: a view with RDF_NOWORLDMODELALPHA and a kept set (the inventory's view over the 2D
    screen), drawn over a 2D fill of the screen: the renderer draws no map and clears no colour, so the picture is the
    fill; the count shows no pass. 8: a view with no map (RDF_NOWORLDMODEL) and a kept set (not a world frame, so no
    count). 9: a model whose frame is out of range, in a shadowed spot. 10: the same model out of the camera's view,
    inside the spot's cone. 11: a model at the origin of a shadowed spot (inside the light). None of 8 to 11 is an
    error. The frame numbers of the counts and the pairs are one past the numbers here (frame 1 is the warm-up)"""
    (box,), _ = enter(s, models=["models/gen/twobox.mdx"])
    show(s, "no set")
    show(s, "a spot and a red point light", GOOD)
    s.x("SetLights -1 0")
    show(s, "a refused set: as the first")
    s.cvar("r_lights", "0")
    show(s, "r_lights 0: as the first", GOOD)
    s.cvar("r_lights", "1")
    bad = point((300.0, 256.0, 60.0), WHITE, 0.0)
    show(s, "a bad light among good ones: as the second", [GOOD[0], bad, GOOD[1]])
    show(s, "behind the view: no pass", [point((10.0, 256.0, 80.0), WHITE, 5.0)])
    show(s, "RDF_NOWORLDMODELALPHA with a set", GOOD, rdflags=RDF_NOWORLDMODELALPHA, under=["DrawFill 0 0 640 480 4"])
    show(s, "no map with a set", GOOD, worldmodel=False)
    shadowed = spot((160.0, 256.0, 160.0), (260.0, 256.0, 0.0), WHITE, 400.0, (80.0, 40.0), flags=RLIGHT_SHADOWS)
    off: Entity = {"model": box, "origin": (220.0, 256.0, 0.0), "frame": 5000, "oldframe": 5000}
    show(s, "a model whose frame is out of range", [shadowed], VIEW, [off])
    show(s, "the same model out of the camera's view", [shadowed], AWAY, [off])
    inside: Entity = {"model": box, "origin": (160.0, 256.0, 150.0)}
    show(s, "a model inside the light", [shadowed], VIEW, [inside])
