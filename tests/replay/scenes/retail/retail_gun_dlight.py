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

from gen.scene import Entity, Light, Scene, View
from scenes.common import RF2_DIR_LIGHTS, RF_DEPTHHACK, RF_MINLIGHT, RF_WEAPONMODEL, caption, map_end, scene

GUN = RF_MINLIGHT | RF_DEPTHHACK | RF_WEAPONMODEL
VIEW: View = {"org": (-328, 1384, 302), "ang": (0, 0, 0)}  # kpdm1's player start, looking east along the street
# a warm light beside the eye and a little ahead of it, on its right (-y) or on its left (+y)
RIGHT: Light = ((-280, 1288, 302), (1.0, 0.7, 0.3), 300.0)
LEFT: Light = ((-280, 1480, 302), (1.0, 0.7, 0.3), 300.0)
GUN_REGION = (320, 256, 640, 480)  # the bottom right of the frame, where the gun is drawn


@scene("picture", [1, 2, 3], game="retail", differ=[(1, 2, GUN_REGION), (2, 3, GUN_REGION)])
def retail_gun_dlight(s: Scene) -> None:
    """the original game's tommy gun as the engine sends the player's gun, in kpdm1's street, lit by directional model
    lighting (RF2_DIR_LIGHTS, r_directional_lighting 1). Frame 1: no dynamic light. Frame 2: a warm light (radius 300)
    on the eye's right lights the gun from that side, and the street's faces near it, whose lightmaps are rebuilt into
    the dynamic page. Frame 3: the same light on the left. The bottom right of the frame, where the gun is, must differ
    from frame 1 to 2 and from 2 to 3; the street's faces there change too, so the pairs show the light acted and the
    hashes hold the gun's look"""
    s.begin("kpdm1")
    parts = [s.model(f"models/weapons/v_tomgun/{p}.mdx") for p in ("tomgun", "lhand", "rhand")]
    map_end(s, "st")
    s.cvar("r_directional_lighting", "1")
    ents: list[Entity] = [
        {
            "model": h,
            "origin": VIEW["org"],
            "angles": VIEW["ang"],
            "frame": 40,
            "flags": GUN,
            "renderfx2": RF2_DIR_LIGHTS,
            "has_parts": 1,
        }
        for h in parts
    ]
    for lights, text in (
        ([], "no light"),
        ([RIGHT], "a warm light on the right"),
        ([LEFT], "a warm light on the left"),
    ):
        s.frame(VIEW, ents, dlights=lights, gun_fov_y=73.7397953, twod=caption(f"the tommy gun: {text}"))
