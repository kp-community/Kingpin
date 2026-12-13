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
def ent_model_dlights(s: Scene) -> None:
    """directional model lighting with dynamic lights: a light at a model's origin is the muzzle flash, which the
    model's light set leaves out; a light beside a model lights it from its own side"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])

    def model(y: float) -> Entity:
        return {"model": two, "origin": (180, y, 0), "renderfx2": RF2_DIR_LIGHTS, "num_dir_lights": 0}

    e = [model(170), model(120), model(70)]
    flash = ((180, 170, 0), (1.0, 0.6, 0.23), 200.0)
    left = ((180, 150, 20), (0.2, 1.0, 0.2), 160.0)
    right = ((180, 20, 20), (0.2, 0.3, 1.0), 160.0)
    s.frame(
        EYE, e, dlights=[flash, left], twod=caption("flash at the first model's origin; green beside the first two")
    )
    s.frame(EYE, e, dlights=[left, right], twod=caption("green beside the first two, blue beside the last"))
