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
from scenes.common import EYE, caption, room, scene


@scene("picture", [2])
def models_replacement_only(s: Scene) -> None:
    """models registered as X.mdx that exist only as X.md3 and as X.glb"""
    (md3, glb), _ = room(s, models=["models/gen/md3only.mdx", "models/gen/glbonly.mdx"])
    e: list[Entity] = [
        {"model": md3, "origin": (180, 160, 0), "angles": (0, 30, 0)},
        {"model": glb, "origin": (180, 96, 0), "angles": (0, 30, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, e, twod=caption("md3 only: orange post on a base; glb only: green and white block"))
