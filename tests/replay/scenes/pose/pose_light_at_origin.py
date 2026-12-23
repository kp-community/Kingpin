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

from gen.scene import IDENTITY, RPOSE_HANDLE, Entity, PoseRequest, Scene
from scenes.common import EYE, RF2_DIR_LIGHTS, caption, room, scene
from scenes.entity.ent_shadows import lit

DARK = (240, 20, 100)  # the lighting origin of both poses: a far corner the dynamic light does not reach
FIRST = (150, 196, 24)  # the first entity's origin, which is exactly the dynamic light's origin
DLIGHT = (FIRST, (1, 1, 1), 120.0)


@scene("picture", [2])
def pose_light_at_origin(s: Scene) -> None:
    """two posed models with directional lighting, both following a pose whose lighting origin is the far dark
    corner, with r_gunflashlight on; a dynamic light stands exactly at the first model's origin and the second
    model a few units from it. Both are lit as the dark corner lights them: a light at a posed model's origin is an
    ordinary light, not a muzzle flash, so the first is no brighter than the second"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, IDENTITY], "lightorigin": DARK}]
    ents: list[Entity] = [
        lit(two, origin, (110, 30, 90), anim=RPOSE_HANDLE, renderfx2=RF2_DIR_LIGHTS)
        for origin in (FIRST, (150, 160, 24))
    ]
    s.cvar("r_gunflashlight", "1")
    for _ in range(2):
        s.frame(
            EYE,
            ents,
            dlights=[DLIGHT],
            poses=(poses, [(0, 0), (0, 0)]),
            twod=caption("light at the first model's origin | the second: both lit from the dark corner"),
        )
