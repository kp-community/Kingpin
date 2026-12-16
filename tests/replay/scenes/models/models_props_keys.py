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
from scenes.common import EYE, RF2_DIR_LIGHTS, RF_GLOW, RF_MINLIGHT, caption, room, scene


@scene("picture", [2])
def models_props_keys(s: Scene) -> None:
    """a ball with a .props that sets the lighting (directional, vertex3, ambient, minimum, point scale, lights), the
    glow, smooth normals and the shadow, drawn with directional lights, with directional lights glowing at minimum
    light, and plain; and a glTF box with PBR shading keys (metallic, roughness, environment, reflection strength) and
    a material block; all under one dynamic light"""
    (ball, box), _ = room(s, models=["models/gen/propsball.mdx", "models/gen/pbrbox.mdx"])
    e: list[Entity] = [
        {"model": ball, "origin": (180, 170, 0), "renderfx2": RF2_DIR_LIGHTS},
        {"model": ball, "origin": (180, 120, 0), "renderfx2": RF2_DIR_LIGHTS, "flags": RF_GLOW | RF_MINLIGHT},
        {"model": ball, "origin": (180, 70, 0), "angles": (0, 40, 0)},
        {"model": box, "origin": (140, 150, 0), "angles": (0, 30, 0)},
    ]
    light = ((150, 120, 30), (1.0, 0.8, 0.5), 180.0)
    for _ in range(2):
        s.frame(EYE, e, dlights=[light], twod=caption("props keys: balls, and a pbr box"))
