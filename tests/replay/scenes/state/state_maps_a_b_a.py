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


@scene(
    "picture",
    "marked",
    same=[(1, 3, (0, 12, 256, 480)), (1, 3, (384, 12, 640, 480))],
    differ=[(1, 2, (0, 12, 640, 480))],
)
def state_maps_a_b_a(s: Scene) -> None:
    """map A, map B, map A again: registration reuses and frees models and images across maps (each map one world
    frame)"""
    maps = (
        ("gen_rooms", "gen", "map a"),
        ("gen_rooms2", "gen2", "map b: other colours"),
        ("gen_rooms", "gen", "map a again"),
    )
    for mapname, sky, text in maps:
        (two,), _ = room(s, mapname, models=["models/gen/twobox.mdx"], sky=sky)
        s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], twod=caption(text), shot=True)
