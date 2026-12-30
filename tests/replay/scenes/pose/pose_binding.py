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


@scene("picture", [2, 4], differ=[(2, 4, (128, 256, 288, 352))])
def pose_binding(s: Scene) -> None:
    """a round model posed with its second piece turned 40 degrees: unbound, all its points go with piece 0 and it
    stays as it is; then, after a binding with a stale handle and one with the wrong point count are refused (the
    hash file holds each call's result), a binding that gives each point a share of the second piece by its height
    leans the top of the ball"""
    (ball,), _ = room(s, models=["models/gen/ball.mdx"])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, turn(0, 40, (0, 0, 8))]}]
    ents: list[Entity] = [
        {"model": ball, "origin": (150, 170, 0), "anim": RPOSE_HANDLE},
        {"model": ball, "origin": (150, 80, 0)},
    ]
    s.pose_points(ball)
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0)]), twod=caption("unbound pose: no change | unposed"))
    s.pose_binding(ball, "zblend", handle="@+1")
    s.pose_binding(ball, "zblend", points="@+1")
    s.pose_binding(ball, "null")
    s.pose_binding(ball, "zblend")
    s.pose_points(ball)
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0)]), twod=caption("bound by height: the top leans | unposed"))
