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


@scene("picture", [2])
def pose_body_frames(s: Scene) -> None:
    """a body whose models have different frame counts: the lower model has 4 frames, the upper 6 (the upper one
    of pose_body_joins with two frames more). ModelPosePoints for the lower with the upper as its other model at
    frame 0 (the joins are found over the 4 frames both have), for the upper with the lower at frame 5 (a frame the
    lower does not have: the points and no joins) and for the upper alone at frame 5. The hash file holds each result,
    the points, the pieces and the joins with their centres. Expected: the lower with the upper at frame 0, two joins,
    a=0 b=1 centre 0,0,12 and a=1 b=2 centre 0,0,24 (as pose_body_joins gives for the upper model of 4 frames); the
    upper with the lower at frame 5, -> 1 joins=0; the upper alone at frame 5, -> 1 joins=0. The body is drawn with
    its top piece turned 30 degrees"""
    (low, up6), _ = room(s, models=["models/gen/bodylow.mdx", "models/gen/bodyup6.mdx"])
    s.pose_points(low, 0, with_=[up6])
    s.pose_points(up6, 5, with_=[low])
    s.pose_points(up6, 5)
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, IDENTITY, IDENTITY, turn(0, 30, (0, 0, 36))]}]
    ents: list[Entity] = [
        {"model": low, "origin": (150, 170, 0), "anim": RPOSE_HANDLE},
        {"model": up6, "origin": (150, 170, 0), "anim": RPOSE_HANDLE + 1},
        {"model": low, "origin": (150, 80, 0)},
        {"model": up6, "origin": (150, 80, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0), (0, 2)]), twod=caption("a body of 4 and 6 frames, posed | unposed"))
