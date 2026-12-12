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

from gen.scene import AnimRequest, Entity, Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [2], order=2)
def anim_rigid_layer(s: Scene) -> None:
    """a request with a rigid offset and angles (the layer the client evaluated) on one of two entities"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    for _ in range(2):
        reqs: list[AnimRequest] = [{"samples": [(4.0, 4, 4, 1, 1.0)], "offset": (0, 0, 8), "angles": (0, 25, 0)}]
        e: list[Entity] = [
            {"model": am, "origin": (180, 90, 0), "frame": 4, "anim": 1},
            {"model": am, "origin": (180, 170, 0), "frame": 4},
        ]
        s.frame(EYE, e, anims=reqs, twod=caption("left: plain; right: rigid layer, up 8, turned 25"))
