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
FIRING = 4  # the frame of tomgun.mdx whose muzzle flash emitter has type 0x66
FLASHES = 8


@scene("picture", list(range(1, FLASHES + 1)), game="retail")
def retail_tommy_flash(s: Scene) -> None:
    """the original game's tommy gun as the engine sends the player's gun, held at its firing frame (frame 4, whose
    muzzle flash emitter has type 0x66) over eight frames in kpdm1's street: the flash's type is rolled among 0x66,
    0x6b and 0x6c for each flash, so the flash's picture varies from frame to frame"""
    s.begin("kpdm1")
    parts = [s.model(f"models/weapons/v_tomgun/{p}.mdx") for p in ("tomgun", "lhand", "rhand")]
    map_end(s, "st")
    view: View = {"org": (-328, 1384, 302), "ang": (0, 0, 0)}
    ents: list[Entity] = [
        {"model": h, "origin": view["org"], "angles": view["ang"], "frame": FIRING, "flags": GUN, "has_parts": 1}
        for h in parts
    ]
    for _ in range(FLASHES):
        s.frame(view, ents, gun_fov_y=73.7397953, twod=caption("view weapon: the tommy gun firing"))
