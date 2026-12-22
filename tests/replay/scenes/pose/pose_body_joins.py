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
def pose_body_joins(s: Scene) -> None:
    """a body of two models, two pieces each, that meet face to face (the upper model's top piece leaves the one below
    it after frame 0, so those two are no join): ModelPosePoints for the lower with the upper as its other model, at
    frame 0 and between frames 1 and 2, for the upper alone, with four other models (more than a body names: the
    points and no joins) and at a frame the models do not have (refused). The hash file holds each result, the points,
    the pieces and the joins with their centres. Expected: at frame 0, two joins, a=0 b=1 centre 0,0,12 and a=1 b=2
    centre 0,0,24; between frames 1 and 2 (backlerp 0.5, both lifted 3) the same at z 15 and 27; the upper alone,
    joins=0; four other models, -> 1 joins=0; frame 9, -> 0. The body is drawn with its top piece turned 30 degrees"""
    (low, up), _ = room(s, models=["models/gen/bodylow.mdx", "models/gen/bodyup.mdx"])
    s.pose_points(low, 0, with_=[up])
    s.pose_points(low, 2, oldframe=1, backlerp=0.5, with_=[up])
    s.pose_points(up)
    s.pose_points(low, 0, with_=[up, up, up, up])
    s.pose_points(low, 9, with_=[up])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, IDENTITY, IDENTITY, turn(0, 30, (0, 0, 36))]}]
    ents: list[Entity] = [
        {"model": low, "origin": (150, 170, 0), "anim": RPOSE_HANDLE},
        {"model": up, "origin": (150, 170, 0), "anim": RPOSE_HANDLE + 1},
        {"model": low, "origin": (150, 80, 0)},
        {"model": up, "origin": (150, 80, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0), (0, 2)]), twod=caption("a two-model body, posed | unposed"))
