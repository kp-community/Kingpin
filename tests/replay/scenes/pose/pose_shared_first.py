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

from gen.scene import IDENTITY, RPOSE_HANDLE, Entity, PoseRequest, Scene, turn
from scenes.common import EYE, caption, room, scene

HINGE = (0, 0, 24)


@scene("picture", [2])
def pose_shared_first(s: Scene) -> None:
    """two models that share one pose: the two-box model's top piece is turned 90 degrees, and the one-piece box starts
    at the pose's second piece, so it swings with the top; the same two unposed stand beside them"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, turn(0, 90, HINGE)]}]
    ents: list[Entity] = [
        {"model": two, "origin": (150, 170, 0), "anim": RPOSE_HANDLE},
        {"model": box, "origin": (150, 170, 0), "anim": RPOSE_HANDLE + 1},
        {"model": two, "origin": (150, 80, 0)},
        {"model": box, "origin": (150, 80, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0), (0, 1)]), twod=caption("one pose, two models | the same unposed"))
