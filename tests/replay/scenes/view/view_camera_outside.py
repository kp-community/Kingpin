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
from scenes.common import caption, fov_y, room, scene


@scene("picture", [1, 2, 3])
def view_camera_outside(s: Scene) -> None:
    """the camera inside the solid behind room A's back wall, then far outside the map, then far enough that the
    rooms reach past the far plane (57344)"""
    room(s, pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    for x, fov, text in (
        (-8.0, 90.0, "in the wall: room a seen through it"),
        (-3500.0, 4.0, "3500 outside: room a's far wall, doorway, window"),
        (-57200.0, 0.28, "57200 outside: walls past 57344 cut, background behind"),
    ):
        v: View = {"org": (x, 128, 64), "ang": (0, 0, 0), "fov_x": fov, "fov_y": fov_y(fov)}
        s.frame(v, extra_calls=back, twod=caption(text))
