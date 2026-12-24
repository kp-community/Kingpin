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
def pose_hidden_all(s: Scene) -> None:
    """three entities of twobox.mdx following one pose with the top piece turned 90 degrees: the first hides both
    sub-objects (invisible_objects 3, an entry with no points to pose: nothing is drawn), the second hides the top (the
    lower box only), the third hides none (both boxes, the top turned)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, turn(0, 90, HINGE)]}]
    base: Entity = {"model": two, "anim": RPOSE_HANDLE, "has_parts": 1}
    ents: list[Entity] = [
        {**base, "origin": (150, 150, 0), "invisible_objects": 3},
        {**base, "origin": (150, 100, 0), "invisible_objects": 2},
        {**base, "origin": (150, 50, 0), "invisible_objects": 0},
    ]
    for _ in range(2):
        s.frame(
            EYE,
            ents,
            poses=(poses, [(0, 0)]),
            twod=caption("all hidden: nothing | top hidden | none hidden, top turned"),
        )
