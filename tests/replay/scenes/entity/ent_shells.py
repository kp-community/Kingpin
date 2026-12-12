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
from scenes.common import EYE, RF_SHELL_BLUE, RF_SHELL_GREEN, RF_SHELL_RED, caption, room, scene


@scene("picture", [1, 2], order=2)
def ent_shells(s: Scene) -> None:
    """each powerup shell colour and their sum on a round model with smooth normals: first between two frames (the
    shell closed around the ball), then on one frame, where the shell offsets use other vertices' normals as Kingpin
    1.21 does"""
    (ball,), _ = room(s, models=["models/gen/ball.mdx"])
    fl = [RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE, RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE]
    for frame, text in (
        (1, "closed shells: red, green, blue, all three"),
        (0, "one frame: offsets as in kingpin 1.21"),
    ):
        e: list[Entity] = [
            {
                "model": ball,
                "origin": (170, 196 - 45 * k, 0),
                "frame": frame,
                "oldframe": 0,
                "backlerp": 0.5 * frame,
                "flags": fl[k],
            }
            for k in range(4)
        ]
        s.frame(EYE, e, twod=caption(text))
