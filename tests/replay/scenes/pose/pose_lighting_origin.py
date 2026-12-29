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

DLIGHT = ((150, 128, 60), (1, 1, 1), 120.0)  # lights the middle of the room only
LIT, DARK = (150, 128, 40), (240, 20, 100)  # the lighting origins: inside the dynamic light, and far from it


@scene("picture", [2, 4])
def pose_lighting_origin(s: Scene) -> None:
    """four posed models around a dynamic light: the left pair's lighting origin is inside it, the right pair's is
    in a far dark corner; in each pair the second has directional lighting. First without, then with planar shadows
    (the shadow of the dark pair is as the dark corner's light places it)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses: list[PoseRequest] = [
        {"pieces": [IDENTITY, IDENTITY], "lightorigin": LIT},
        {"pieces": [IDENTITY, IDENTITY], "lightorigin": DARK},
    ]
    ents: list[Entity] = [
        lit(
            two,
            (150, y, 24),  # above the floor, so that the planar shadows show (as in ent_shadows)
            (110, 30, 90),
            anim=RPOSE_HANDLE + k,
            renderfx2=RF2_DIR_LIGHTS if k % 2 else 0,
        )
        for k, y in enumerate((196, 160, 96, 60))
    ]
    refs = [(0, 0), (0, 0), (1, 0), (1, 0)]
    for shadows, text in (
        ("0", "lit origin | + dir light | dark origin | + dir light"),
        ("1", "the same with shadows"),
    ):
        s.cvar("gl_shadows", shadows)
        for _ in range(2):
            s.frame(EYE, ents, dlights=[DLIGHT], poses=(poses, refs), twod=caption(text))
