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
from scenes.common import EYE, grid, room, scene


@scene("survive", order=2)
def limits_entities_over_cap(s: Scene) -> None:
    """300 entities: more than the engine ever sends (MAX_ENTITIES 256); the renderer loops num_entities, so it
    must cope"""
    (box,), _ = room(s, models=["models/gen/box.md2"])
    for _ in range(2):
        s.frame(EYE, grid(box, 300, step=8, cols=24, scale=0.3))
