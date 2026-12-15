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
from scenes.common import EYE, caption, scene


@scene("picture", [3])
def ent_skin_missing_then_skin(s: Scene) -> None:
    """a player skin that is not on disk (RegisterSkin of a missing file) asked for just before a model is registered:
    the missing file leaves no upload setting behind, so the model's skin is scaled by intensity as it is without the
    missing file (a cube in its own skin, not about half as bright)"""
    s.begin("gen_rooms")
    s.missing_skin("models/gen/not_installed.tga")
    cube = s.model("models/gen/cube.md2")
    s.sky("gen")
    s.end()
    e: list[Entity] = [{"model": cube, "origin": (180, 60, 0)}]
    for _ in range(3):
        s.frame(EYE, e, twod=caption("the cube at its full brightness"))
