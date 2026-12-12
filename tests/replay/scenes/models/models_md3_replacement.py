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

from gen.scene import Entity, Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [2, 3], order=2)
def models_md3_replacement(s: Scene) -> None:
    """an MD3 replacement of an MDX (same frame count, a .frames range line): drawn in place of the original"""
    (m,), _ = room(s, models=["models/gen/md3box.mdx"])
    for n in range(3):
        e: Entity = {
            "model": m,
            "origin": (180, 128, 0),
            "frame": n,
            "oldframe": max(0, n - 1),
            "backlerp": 0.5 if n else 0,
        }
        s.frame(EYE, [e], twod=caption("the taller md3 drawn in place of the mdx box"))
