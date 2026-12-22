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

HALF = {32: (0.5, 0.5, 0.5)}
PLAIN = "126 pages and 4032 pairs of texture and page"


@scene(
    "picture",
    [1, 2, 3],
    counts={
        1: {"batched": 0, "immediate": 4032, "style": 4032},
        2: {"batched": 4032, "draws": 4032, "immediate": 0, "style": 0, "shader": 0},
        3: {"batched": 0, "draws": 2048, "immediate": 1984, "style": 1984, "shader": 2048, "uploads": 1984},
    },
    logs=["world vertex buffer: 4032 surfaces", "shader path (126 lightmap pages x 4 style slots)"],
    same=[(1, 2)],
)
def world_buckets_combo(s: Scene) -> None:
    """both limits at once: the most lightmap pages, 126, and 4,032 (texture, page) pairs, so the set is emptied
    once (at the 2,049th pair) and 4,032 are drawn; with a changed style the world shader takes the tiles of the
    first 2,048 pairs and 1,984 are drawn at once"""
    room(s, "gen_t3_bkcombo")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half: the first 2048 through the shader"))
