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
from scenes.common import EYE, RF_TRANSLUCENT, caption, room, scene


@scene("picture", [2], order=1)
def models_mdx_md2_sprite(s: Scene) -> None:
    """an MDX with two sub-objects and two skins (skinnum 1), an MD2, and a sprite"""
    (two, box, spr), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2", "sprites/gen_flare.sp2"])
    e: list[Entity] = [
        {"model": two, "origin": (180, 70, 0), "skinnum": 1, "frame": 2},
        {"model": box, "origin": (180, 130, 0), "frame": 1},
        {"model": spr, "origin": (180, 190, 48), "flags": RF_TRANSLUCENT, "alpha": 0.9},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("sprite, md2 box, mdx with its second skin"))
