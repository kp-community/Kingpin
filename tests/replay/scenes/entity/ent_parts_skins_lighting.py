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
from scenes.common import EYE, RF2_DIR_LIGHTS, caption, room, scene


@scene("picture", [2], order=7)
def ent_parts_skins_lighting(s: Scene) -> None:
    """sub-object masks (invisible_objects), per-part skins (skinnum_parts), and directional model lighting with three
    lights"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.model_skin(two, "models/gen/twobox_b.tga")
    ml: Entity = {
        "renderfx2": RF2_DIR_LIGHTS,
        "num_dir_lights": 3,
        "light_indexes": (1, 2, 3),
        "light_vecs": (1, 0, 0, 0, 1, 0, 0, 0, 1),
        "light_colors": (1, 0.2, 0.2, 0.2, 1, 0.2, 0.2, 0.2, 1),
        "light_intensities": (1, 0.8, 0.6),
        "light_orgs": (200, 0, 60, 0, 200, 60, 200, 200, 100),
    }
    e: list[Entity] = [
        {"model": two, "origin": (180, 170, 0), "has_parts": 1, "invisible_objects": 2},
        {"model": two, "origin": (180, 110, 0), "has_parts": 1, "skinnum_parts": (1, 0, 0, 0, 0, 0, 0, 0)},
        {"model": two, "origin": (180, 50, 0), **ml},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("top hidden, green base, three coloured lights"))
