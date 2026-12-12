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

from gen.scene import Scene, View
from scenes.common import caption, fov_y, grid, room, scene


@scene("picture", [2], order=1)
def limits_entities_256(s: Scene) -> None:
    """256 entities (the engine's MAX_ENTITIES) in one frame: every one drawn, the list at its cap; seen from above at
    a slant, a 16 x 16 grid of small cubes with space between them, so a missing one leaves a gap"""
    (cube,), _ = room(s, models=["models/gen/cube.md2"])
    above: View = {"org": (100, 128, 120), "ang": (80, 0, 0), "fov_x": 106.0, "fov_y": fov_y(106.0)}
    for _ in range(2):
        s.frame(above, grid(cube, 256, x0=30, y0=30, step=13), twod=caption("256 cubes, 16 x 16: none missing"))
