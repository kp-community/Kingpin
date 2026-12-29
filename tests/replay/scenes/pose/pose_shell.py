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
from scenes.common import EYE, RF_SHELL_GREEN, RF_SHELL_RED, caption, room, scene

HINGE = (0, 0, 24)


@scene("picture", [2])
def pose_shell(s: Scene) -> None:
    """a red shell and a green one over a model with its top piece turned 90 degrees, and a red shell over the same
    model unposed: the shell follows the posed points"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, turn(0, 90, HINGE)]}]
    ents: list[Entity] = [
        {"model": two, "origin": (150, 180, 0), "flags": RF_SHELL_RED, "anim": RPOSE_HANDLE},
        {"model": two, "origin": (150, 120, 0), "flags": RF_SHELL_GREEN, "anim": RPOSE_HANDLE},
        {"model": two, "origin": (150, 60, 0), "flags": RF_SHELL_RED},
    ]
    for _ in range(2):
        s.frame(EYE, ents, poses=(poses, [(0, 0)]), twod=caption("posed red | posed green | unposed red"))
