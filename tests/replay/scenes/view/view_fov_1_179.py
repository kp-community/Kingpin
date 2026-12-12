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
from gen.scene import Scene
from scenes.common import EYE, caption, fov_y, room, scene


@scene("picture", [1])
def view_fov_1_179(s: Scene) -> None:
    """fields of view of 1 and 179 degrees; only fov 1 is compared (179 rounds differently between builds)"""
    room(s)
    for fov, text in (
        (1.0, "fov 1: a corner of a checker on room b's far wall"),
        (179.0, "fov 179: the room squeezed"),
    ):
        s.frame({**EYE, "ang": (0, 0, 0), "fov_x": fov, "fov_y": fov_y(fov)}, twod=caption(text))
