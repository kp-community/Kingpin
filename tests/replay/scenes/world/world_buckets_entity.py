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

PLAIN = "inline model: 2049 tiles with a pair each, all through the shader"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {"batched": 0, "draws": 2050, "immediate": 0, "style": 0, "shader": 2050, "shader_entity": 2049},
        2: {"batched": 0, "draws": 2050, "immediate": 0, "style": 0, "shader": 2050, "shader_entity": 2049},
    },
    logs=["world vertex buffer: 2050 surfaces"],
    same=[(1, 2)],
)
def world_buckets_entity(s: Scene) -> None:
    """a brush entity of 2,049 tiles with a (texture, page) pair each, on the world shader: the set has a bucket for
    every surface in the vertex buffer (2,050), so every tile of the entity is drawn through it, 2,049 draws, and the
    world, one backdrop face, one more, every frame"""
    s.cvar("r_worldshader", "1")
    (entity,), _ = room(s, "gen_t3_bkent", models=["*1"])
    for _ in range(2):
        s.frame(VIEW, [{"model": entity}], twod=caption(PLAIN))
