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
from scenes.common import EYE, RF2_DIR_LIGHTS, RF_TRANSLUCENT, caption, room, scene

DLIGHT = ((110, 215, 120), (1, 1, 1), 300.0)


def lit(model: str, origin: tuple[float, float, float], light: tuple[float, float, float], **fields: object) -> Entity:
    """an entity with one static light at `light`, white, radius 300"""
    e: Entity = {
        "model": model,
        "origin": origin,
        "num_dir_lights": 1,
        "light_colors": (1, 1, 1, 0, 0, 0, 0, 0, 0),
        "light_intensities": (300, 0, 0),
        "light_orgs": (*light, 0, 0, 0, 0, 0, 0),
    }
    e.update(fields)  # type: ignore[typeddict-item]
    return e


def shadow_entities(two: str, box: str) -> list[Entity]:
    """overlapping MDX shadows (the second one directionally lit), an MD2's, a translucent MDX's, and a high one that
    a dynamic light lights"""
    return [
        lit(two, (150, 60, 24), (110, 30, 90)),
        lit(two, (150, 76, 24), (110, 30, 90), renderfx2=RF2_DIR_LIGHTS),
        lit(box, (150, 130, 24), (190, 130, 70), angles=(0, 90, 0)),
        lit(two, (150, 175, 24), (190, 150, 70), angles=(0, 45, 0), flags=RF_TRANSLUCENT, alpha=0.5),
        {"model": two, "origin": (150, 215, 80)},
    ]


@scene("picture", [2])
def ent_shadows(s: Scene) -> None:
    """two overlapping MDX shadows (each pixel darkened once), an MD2's shadow, a translucent MDX's lighter shadow,
    and a model high above the floor with a fainter shadow; each leans away from its strongest light and turns with
    its yaw"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    s.cvar("gl_shadows", "1")
    for _ in range(2):
        s.frame(
            EYE,
            shadow_entities(two, box),
            dlights=[DLIGHT],
            twod=caption("overlapping shadows, md2, translucent, high"),
        )
