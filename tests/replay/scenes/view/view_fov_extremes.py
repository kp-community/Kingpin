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


@scene("picture", [1, 2, 3], order=1)
def view_fov_extremes(s: Scene) -> None:
    """fields of view 10, 90 and 170 degrees"""
    room(s)
    for fov in (10.0, 90.0, 170.0):
        s.frame({**EYE, "fov_x": fov, "fov_y": fov_y(fov)}, twod=caption(f"fov {fov:g}"))
