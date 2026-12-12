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
from scenes.common import EYE, room, scene


@scene("survive", order=5)
def ent_frames_out_of_range(s: Scene) -> None:
    """frame numbers past the last and negative, an oldframe far from frame, backlerp outside 0..1"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    e: list[Entity] = [
        {"model": two, "origin": (180, 60, 0), "frame": 8, "oldframe": 0},
        {"model": two, "origin": (180, 120, 0), "frame": -1, "oldframe": -5},
        {"model": box, "origin": (180, 180, 0), "frame": 1000, "oldframe": 3, "backlerp": 1.5},
        {"model": box, "origin": (150, 90, 0), "backlerp": -0.5},
    ]
    for _ in range(2):
        s.frame(EYE, e)
