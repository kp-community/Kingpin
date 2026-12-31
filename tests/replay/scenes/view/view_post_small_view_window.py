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
from scenes.common import EYE, caption, room, scene


@scene("picture", [2])
def view_post_small_view_window(s: Scene) -> None:
    """bloom (r_bloom 2, threshold 0.3) over a 320 x 240 view off the window's corner, drawn into the window
    (r_post_frame 0) and copied out at its place for the bloom: the glow stays inside the view's rectangle"""
    for name, value in (("r_post", "1"), ("r_post_frame", "0"), ("r_bloom", "2"), ("r_bloom_threshold", "0.3")):
        s.cvar(name, value)
    s.restart()
    room(s, pics=["/pics/gen_back.tga"])
    view: View = {**EYE, "x": 200, "y": 60, "w": 320, "h": 240}
    for _ in range(2):
        s.frame(
            view,
            extra_calls=['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"'],
            twod=caption("bloom in a small view, window"),
        )
