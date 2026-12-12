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
from scenes.common import EYE, caption, room, scene


@scene("picture", [2], order=3)
def models_gltf_replacement(s: Scene) -> None:
    """a static glTF replacement with an embedded PNG and a .props file (lighting = flat)"""
    (m,), _ = room(s, models=["models/gen/gltfbox.mdx"])
    for _ in range(2):
        s.frame(
            EYE,
            [{"model": m, "origin": (180, 128, 0), "angles": (0, 30, 0)}],
            twod=caption("the larger gltf box drawn for the mdx, flat light"),
        )
