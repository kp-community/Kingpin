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

from gen.scene import AnimRequest, Scene
from scenes.common import EYE, room, scene


@scene("survive", order=3)
def anim_stale_and_bad_handles(s: Scene) -> None:
    """handles that point at no request: past the count, a handle left from the frame before with no SetEntityAnims
    this frame, and requests whose weights do not sum to 1"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    req: AnimRequest = {"samples": [(0.0, 0, 4, 1, 3.0), (5.0, 4, 4, 1, 2.0)]}
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 5}], anims=[req])
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 1}])
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 65535}], anims=[])
