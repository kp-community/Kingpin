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

PLAIN = "inline model: 2049 tiles with a pair each, the first 2048 through the shader"


@scene(
    "picture",
    [1, 2],
    counts={
        1: {
            "batched": 0,
            "draws": 2049,
            "immediate": 1,
            "style": 1,
            "shader": 2049,
            "shader_entity": 2048,
            "uploads": 1,
        },
        2: {"batched": 0, "draws": 2049, "immediate": 1, "style": 0, "shader": 2049, "shader_entity": 2048},
    },
    logs=["world vertex buffer: 2050 surfaces"],
)
def world_buckets_entity(s: Scene) -> None:
    """a brush entity of 2,049 tiles with a (texture, page) pair each, on the world shader: the set holds 2,048
    buckets, so the first 2,048 tiles are drawn through it and the 2,049th is refused and drawn at once, the fixed-
    function way (the shader path does not batch the plain surface of an entity), every frame; the world is one
    backdrop face"""
    s.cvar("r_worldshader", "1")
    (entity,), _ = room(s, "gen_t3_bkent", models=["*1"])
    for _ in range(2):
        s.frame(VIEW, [{"model": entity}], twod=caption(PLAIN))
