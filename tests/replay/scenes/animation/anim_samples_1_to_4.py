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
from scenes.common import caption, room, scene


@scene("picture", [2])
def anim_samples_1_to_4(s: Scene) -> None:
    """requests of 1 to 4 samples of the walk pose whose weights sum to 1, beside the plain walk and idle poses"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    reqs: list[AnimRequest] = [{"samples": [(7.0, 4, 4, 1, 1.0 / n)] * n} for n in (1, 2, 3, 4)]
    side: Entity = {"model": am, "angles": (0, 90, 0), "frame": 1}
    e: list[Entity] = [{**side, "origin": (150, 200, 0), "frame": 7}]
    e += [{**side, "origin": (150, 160 - 34 * k, 0), "anim": k + 1} for k in range(4)]
    e += [{**side, "origin": (150, 4, 0)}]
    view: View = {"org": (4, 102, 30), "ang": (0, 0, 0)}
    for _ in range(2):
        s.frame(view, e, anims=reqs, twod=caption("walk | 1, 2, 3, 4 samples: all as walk | idle"))
