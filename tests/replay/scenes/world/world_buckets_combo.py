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
        3: {"batched": 0, "draws": 4032, "immediate": 0, "style": 0, "shader": 4032, "uploads": 0},
    },
    logs=["world vertex buffer: 4032 surfaces", "shader path (126 lightmap pages x 4 style slots)"],
    same=[(1, 2)],
)
def world_buckets_combo(s: Scene) -> None:
    """126 lightmap pages and 4,032 (texture, page) pairs at once: a set has a bucket for every surface in the vertex
    buffer, so each pair's bucket is drawn once, 4,032 draws; with a changed style the world shader takes every
    tile, 4,032 draws"""
    room(s, "gen_t3_bkcombo")
    s.frame(VIEW, twod=caption(PLAIN))
    s.frame(VIEW, twod=caption(PLAIN))
    s.cvar("r_worldshader", "1")
    s.frame(VIEW, styles=HALF, twod=caption("style 32 at half: every tile through the shader"))
