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


@scene("picture", [1, 2, 3], order=3)
def state_cvars_activate_depth(s: Scene) -> None:
    """cvar changes between frames (directional lighting 0, 1, 2), the window losing and regaining focus, and a depth
    clear before a second model; the model has one light from the left, as the game always sends lights with
    RF2_DIR_LIGHTS"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    ents: list[Entity] = [
        {
            "model": two,
            "origin": (180, 128, 0),
            "renderfx2": RF2_DIR_LIGHTS,
            "num_dir_lights": 1,
            "light_colors": (1, 0.9, 0.8, 0, 0, 0, 0, 0, 0),
            "light_intensities": (300, 0, 0),
            "light_orgs": (130, 200, 60, 0, 0, 0, 0, 0, 0),
        }
    ]
    for v, text in (
        ("0", "r_directional_lighting 0"),
        ("1", "r_directional_lighting 1, one light from the left"),
        ("2", "r_directional_lighting 2, depth cleared"),
    ):
        s.cvar("r_directional_lighting", v)
        if v == "1":
            s.x("AppActivate 0")
            s.x("AppActivate 1")
        twod = caption(text)
        if v == "2":
            twod = ["ClearDepthBuffer", *twod]
        s.frame(EYE, ents, twod=twod)
