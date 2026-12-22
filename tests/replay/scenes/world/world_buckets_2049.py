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
from gen.tiles import VIEW
from scenes.common import caption, room, scene

CAPTION = "2051 faces, 2049 pairs: the middle tile shows texture E, the later of two"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 2051, "style": 2051},
        2: {"batched": 2051, "draws": 2051, "immediate": 0, "style": 0},
        3: {"batched": 2051, "draws": 2051, "immediate": 0, "style": 0},
    },
    logs=["world vertex buffer: 2051 surfaces"],
    same=[(2, 3)],
)
def world_buckets_2049(s: Scene) -> None:
    """2,049 (texture, page) pairs, one more than the 2,048 buckets of a set: when the 2,049th pair arrives the
    renderer draws the 2,048 buckets it has and empties the set, so two quads on one plane that were drawn in one
    order by their buckets (D after E) are drawn in the other (E after D), the order in which they are met after the
    emptying: the middle tile shows E. 2,048 draws at the emptying, the trigger's and the two quads' after it: 2,051
    (2,049 where the set grows to hold every pair), on the fixed-function path and on the world shader, where plain
    tiles are batched the same way"""
    room(s, "gen_t3_bk2049s")
    s.frame(VIEW, twod=caption(CAPTION))
    s.frame(VIEW, twod=caption(CAPTION))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, twod=caption(CAPTION))
