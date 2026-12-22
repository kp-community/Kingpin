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

HINGE = (0, 0, 24)  # where the top box of twobox.mdx meets the lower one at frame 4 (at frame 0 it is lifted 16)


@scene("picture", [2])
def pose_piece_turned(s: Scene) -> None:
    """a model's top piece turned 90 and 45 degrees about its hinge by a pose (a frame-4 source for the second),
    between the model drawn unposed: the bottom box stays where it is"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses: list[PoseRequest] = [
        {"pieces": [IDENTITY, turn(0, 90, HINGE)]},
        {"pieces": [IDENTITY, turn(0, 45, HINGE)], "frame": 4},
    ]
    base: Entity = {"model": two, "origin": (150, 0, 0)}
    ents: list[Entity] = [
        {**base, "origin": (150, 196, 0)},
        {**base, "origin": (150, 150, 0), "anim": RPOSE_HANDLE},
        {**base, "origin": (150, 100, 0), "anim": RPOSE_HANDLE + 1},
        {**base, "origin": (150, 50, 0), "frame": 4},
    ]
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0), (1, 0)]), twod=caption("plain | top 90 | top 45 frame 4 | plain 4"))
