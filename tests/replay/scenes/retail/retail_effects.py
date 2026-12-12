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

from gen.scene import Entity, Scene
from scenes.common import KPDM1_STREET, caption, map_end, scene

# SFXSpritesNew TYPE FLAGS ORIGIN DIR EXTRA LIFE ALPHA_START ALPHA_END FADE WIDTH_START WIDTH_END HEIGHT_START
# HEIGHT_END: the renderer's sprite effects (types 9 fire, 8 smoke, 0x6e explosion, 10 corona, 0x47 blood)
SPRITES = [
    "SFXSpritesNew 9 0 -200,1470,290 0,0,0 0 30 1 1 0 32 32 48 48",
    "SFXSpritesNew 8 0 -200,1430,300 0,0,0 0 30 0.8 0.8 0 40 40 40 40",
    "SFXSpritesNew 110 0 -200,1384,300 0,0,0 0 30 1 1 0 48 48 48 48",
    "SFXSpritesNew 10 0 -200,1340,300 0,0,0 0 30 1 1 0 24 24 24 24",
    "SFXSpritesNew 71 0 -200,1300,290 0,0,0 0 30 1 1 0 32 32 32 32",
]


@scene("picture", [2], game="retail")
def retail_effects(s: Scene) -> None:
    """the original game's sprite pictures through the renderer's sprite effects (fire, smoke, an explosion, a
    corona and blood), particles in the game palette and a red dynamic light on a crate, in kpdm1's street"""
    s.begin("kpdm1")
    crate = s.model("models/props/crate/stillCrate48_1.mdx")
    map_end(s, "st")
    ents: list[Entity] = [{"model": crate, "origin": (-150, 1384, 268)}]
    particles = [((-160, 1330 + k * 4, 270 + (k % 5) * 6), 0xE0 + k % 16, 1.0) for k in range(32)]
    light = ((-190, 1384, 300), (1, 0.2, 0.1), 200.0)
    s.frame(KPDM1_STREET, ents, dlights=[light], particles=particles, extra_calls=SPRITES)
    s.frame(
        KPDM1_STREET,
        ents,
        dlights=[light],
        particles=particles,
        twod=caption("fire, smoke, explosion, corona, blood; red light"),
    )
