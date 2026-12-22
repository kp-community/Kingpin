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

import math

from gen.scene import IDENTITY, RPOSE_HANDLE, Entity, PoseRequest, Scene, scaled, turn
from scenes.common import EYE, caption, room, scene

HINGE = (0, 0, 24)
NOT_A_NUMBER = (*IDENTITY[:3], math.nan, *IDENTITY[4:])
FAR = (*IDENTITY[:3], 1e6, *IDENTITY[4:])  # a translation past the largest the interface allows

# each pose is refused for its own reason, and its references draw as unposed does
POSES: list[PoseRequest] = [
    {"pieces": [IDENTITY, turn(0, 90, HINGE)], "frame": 99},  # a source frame the model does not have
    {"pieces": [IDENTITY, NOT_A_NUMBER]},
    {"pieces": [IDENTITY, scaled(IDENTITY, (-1, 1, 1))]},  # a mirrored piece
    {"pieces": [IDENTITY, FAR]},
    {"pieces": [turn(0, 90, HINGE)]},  # one piece for a model of two
]
REFS = [(0, 0), (1, 0), (2, 0), (3, 0), (4, 0), (9, 0)]  # the last names a pose there is not


def entities(model: str, *, posed: bool) -> list[Entity]:
    return [
        {"model": model, "origin": (150, 215 - 36 * k, 0), **({"anim": RPOSE_HANDLE + k} if posed else {})}
        for k in range(len(REFS))
    ]


@scene("picture", [2])
def pose_refused(s: Scene) -> None:
    """six models whose poses are refused (a source frame the model does not have, NaN, a mirrored piece, a translation
    out of range, too few pieces, a reference to no pose): each is drawn as unposed, so this scene's picture is the
    one pose_unposed has"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    for _ in range(2):
        s.frame(EYE, entities(two, posed=True), poses=(POSES, REFS), twod=caption("six refused poses draw as unposed"))
