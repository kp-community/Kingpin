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

from gen.scene import Entity, Scene, View
from scenes.common import RF_DEPTHHACK, RF_MINLIGHT, RF_WEAPONMODEL, caption, map_end, scene

GUN = RF_MINLIGHT | RF_DEPTHHACK | RF_WEAPONMODEL


@scene("picture", [1, 2, 3], game="retail")
def retail_view_weapons(s: Scene) -> None:
    """the original game's view weapons, as the engine sends the player's gun (the view's origin and angles,
    RF_MINLIGHT | RF_DEPTHHACK | RF_WEAPONMODEL, one entity per part with has_parts): the tommy gun, the pistol and
    the shotgun (held, frames 40, 30 and 5), in kpdm1's street"""
    s.begin("kpdm1")
    guns = [
        ([s.model(f"models/weapons/v_tomgun/{p}.mdx") for p in ("tomgun", "lhand", "rhand")], 40, "tommy gun"),
        ([s.model(f"models/weapons/v_colt/{p}.mdx") for p in ("pistol", "handl", "handr")], 30, "pistol"),
        ([s.model(f"models/weapons/shotgun/{p}.mdx") for p in ("shotgun", "hand")], 5, "shotgun"),
    ]
    map_end(s, "st")
    view: View = {"org": (-328, 1384, 302), "ang": (0, 0, 0)}
    for parts, frame, text in guns:
        ents: list[Entity] = [
            {"model": h, "origin": view["org"], "angles": view["ang"], "frame": frame, "flags": GUN, "has_parts": 1}
            for h in parts
        ]
        s.frame(view, ents, gun_fov_y=73.7397953, twod=caption(f"view weapon: {text} in the right hand"))
