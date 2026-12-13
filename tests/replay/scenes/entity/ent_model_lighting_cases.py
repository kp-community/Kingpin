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


@scene("picture", [1, 2])
def ent_model_lighting_cases(s: Scene) -> None:
    """directional model lighting: no light, a light at the model's origin, a radius of 0, a light on style 255"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])

    def lit(y: float, org: tuple[float, float, float], radius: float, style: int = 0, n: int = 1) -> Entity:
        return {
            "model": two,
            "origin": (180, y, 0),
            "renderfx2": RF2_DIR_LIGHTS,
            "num_dir_lights": n,
            "light_colors": (1, 0.9, 0.8, 0, 0, 0, 0, 0, 0),
            "light_intensities": (radius, 0, 0),
            "light_styles": (style, 0, 0),
            "light_orgs": (*org, 0, 0, 0, 0, 0, 0),
        }

    e = [
        lit(190, (130, 240, 60), 300, n=0),
        lit(150, (180, 150, 0), 300),
        lit(110, (130, 160, 60), 0),
        lit(70, (130, 120, 60), 300, style=255),
        lit(30, (130, 80, 60), 300),
    ]
    for rgb, text in (
        ((1.0, 1.0, 1.0), "none, at origin, radius 0, style 255, left"),
        ((0.2, 0.3, 1.5), "style 255 blue: only the fourth changes"),
    ):
        s.frame(EYE, e, styles={255: rgb}, twod=caption(text))
