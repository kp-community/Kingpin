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
from scenes.common import caption, room, scene


@scene("picture", "marked")
def overlay_relief_water(s: Scene) -> None:
    """a map with an overlay (gen_ovl_rw.overlay.glb) whose north wall is brick with a normal map, relief and a detail
    map, lit by the file's lamps, and whose water of room B is a water piece with a normal map (ripples, highlights):
    the wall seen from room A, then the water from above"""
    room(s, "gen_ovl_rw")
    s.frame({"org": (128, 60, 56), "ang": (8, 90, 0)}, [], twod=caption("overlay: relief wall, detail"), shot=True)
    s.frame(
        {"org": (300, 128, 70), "ang": (28, 0, 0)}, [], twod=caption("overlay: ripples on a water piece"), shot=True
    )
