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

from gen.scene import Scene
from scenes.common import EYE, caption, room, scene
from scenes.entity.ent_shadows import DLIGHT, shadow_entities


@scene("picture", [2])
def ent_shadows_original(s: Scene) -> None:
    """the scene of ent_shadows with gl_shadowstyle 0, the shadow of Kingpin 1.21: opaque, no fade, none for the
    translucent model"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    s.cvar("gl_shadows", "1")
    s.cvar("gl_shadowstyle", "0")
    for _ in range(2):
        s.frame(
            EYE,
            shadow_entities(two, box),
            dlights=[DLIGHT],
            twod=caption("shadow style 0: opaque, no translucent shadow"),
        )
