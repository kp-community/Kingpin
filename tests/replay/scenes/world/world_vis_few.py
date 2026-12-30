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
from gen.visgrid import eye
from scenes.common import caption, room, scene


@scene(
    "picture",
    [1, 2],
    differ=[(1, 2, (192, 32, 640, 480))],
    counts={
        1: {"batched": 0, "immediate": 3, "style": 3},
        2: {"batched": 1, "draws": 1, "immediate": 0, "style": 0},
    },
    logs=["world vertex buffer: 3 surfaces, 12 vertices"],
)
def world_vis_few(s: Scene) -> None:
    """a map of 65,536 leaves that has 3 clusters, in a visibility lump of 9 (rows of 2 bytes): the renderer copies and
    merges 8,192 bytes of rows of 2; two rows merged show all three bars, and the row of the last cluster, which ends in
    a zero byte at the end of the file, shows the first bar only"""
    room(s, "gen_t3_vis_few")
    s.cvar("gl_clear", "1")
    s.frame(eye((60, 100)), twod=caption("two rows merged: bars 0 1 2, left to right"))
    s.frame(eye((60, 101)), twod=caption("the last row, ending in a zero byte: bar 0 only"))
