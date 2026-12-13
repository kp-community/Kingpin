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

from gen.content import MANY_MODELS
from gen.scene import Entity, Scene, View
from scenes.common import caption, fov_y, room, scene


@scene("picture", [2])
def limits_models_512(s: Scene) -> None:
    """the world and 511 more models fill the renderer's 512 model slots; the last 256 registered are drawn"""
    names = [f"models/gen/many/c{k:03d}.md2" for k in range(MANY_MODELS - 1)]
    handles, _ = room(s, models=names)
    above: View = {"org": (100, 128, 120), "ang": (80, 0, 0), "fov_x": 106.0, "fov_y": fov_y(106.0)}
    last = handles[-256:]
    ents: list[Entity] = [
        {"model": h, "origin": (30 + (k // 16) * 13, 30 + (k % 16) * 13, 0)} for k, h in enumerate(last)
    ]
    for _ in range(2):
        s.frame(above, ents, twod=caption("models 256 to 511: 16 x 16 cubes, colours repeating in fours"))
