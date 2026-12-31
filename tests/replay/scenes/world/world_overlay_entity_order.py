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

from gen.content import WARPSKY_OVERLAY2_MAP, WARPSKY_OVERLAY_MAP
from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

# the overlay's water (x, y 128..384 at z 96) is two triangles: the earlier in the file covers x > y, the later y > x
ABOVE: View = {"org": (287, 302, 180), "ang": (90, 0, 0)}
LATER_SIDE: View = {"org": (170, 240, 170), "ang": (49.2, 24.4, 0)}
# gen_warpsky_ovl2: the upper layer covers the water's half at y > 256
OVER_LAYERS: View = {"org": (256, 180, 185), "ang": (35, 90, 0)}


@scene(
    "picture",
    "marked",
    logs=[
        f"map overlay: maps/{WARPSKY_OVERLAY_MAP}.overlay.glb: 1 pieces, 2 surfaces",
        f"map overlay: maps/{WARPSKY_OVERLAY2_MAP}.overlay.glb: 2 pieces, 4 surfaces",
    ],
)
def world_overlay_entity_order(s: Scene) -> None:
    """translucent entities about a map overlay's water, whose two triangles are at one distance from the eye: each
    entity is drawn before both triangles when either hides it. 1 a translucent slab and a translucent box under the
    water from above, each across the edge between the triangles: both are under the water all over, with no edge
    across them. 2 the same seen at a slant from the later triangle's side, where the edge crosses the slab elsewhere.
    3 from above, the box over the slab, its centre under the other triangle: the slab shows through the box.
    4 gen_warpsky_ovl2: the slab between the water and a still water layer over half of it, drawn over the water and
    under the upper layer"""
    (slab, box), _ = room(s, WARPSKY_OVERLAY_MAP, models=["*2", "models/gen/twobox.mdx"])
    across: list[Entity] = [
        {"model": slab, "origin": (240, 264, 24), "flags": RF_TRANSLUCENT},
        {"model": box, "origin": (334, 340, 8), "flags": RF_TRANSLUCENT, "alpha": 0.8},
    ]
    s.frame(ABOVE, across, twod=caption("entities under the water, across its triangles"), shot=True)
    s.frame(LATER_SIDE, across, twod=caption("the same, seen at a slant"), shot=True)
    stacked: list[Entity] = [
        {"model": slab, "origin": (240, 264, 24), "flags": RF_TRANSLUCENT},
        {"model": box, "origin": (300, 240, 40), "frame": 4, "flags": RF_TRANSLUCENT, "alpha": 0.8},
    ]
    s.frame(ABOVE, stacked, twod=caption("the box over the slab, under the other triangle"), shot=True)

    (slab,), _ = room(s, WARPSKY_OVERLAY2_MAP, models=["*2"])
    between: list[Entity] = [{"model": slab, "origin": (256, 310, 112), "flags": RF_TRANSLUCENT}]
    s.frame(OVER_LAYERS, between, twod=caption("the slab between the water and the layer over it"), shot=True)
