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

from gen.scene import AnimRequest, Entity, Scene, View
from scenes.common import caption, fov_y, room, scene


@scene("picture", [2])
def limits_anim_requests_256(s: Scene) -> None:
    """256 SetEntityAnims requests (RANIM_MAX_REQS), one per entity, each turning its model by its own angle"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    above: View = {"org": (100, 128, 140), "ang": (80, 0, 0), "fov_x": 106.0, "fov_y": fov_y(106.0)}
    reqs: list[AnimRequest] = [
        {"samples": [(0.0, 0, 4, 1, 1.0)], "angles": (0, k * 45 / 256, 0), "offset": (0, 0, 0.25)} for k in range(256)
    ]
    ents: list[Entity] = [
        {"model": am, "origin": (30 + (k // 16) * 13, 30 + (k % 16) * 13, 0), "scale": -0.75, "anim": k + 1}
        for k in range(256)
    ]
    for _ in range(2):
        s.frame(
            above, ents, anims=reqs, twod=caption("256 requests: squares at the front turn to diamonds at the back")
        )
