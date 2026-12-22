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


@scene("picture", [1], logs=["bad inline model number"])
def world_inline_1023(s: Scene) -> None:
    """a map of 1,024 models (the world and 1,023 inline ones, the most a map has): the last, *1023, is the door and
    draws where the door is; *1024 is not a model of the map and the renderer drops (ERR_DROP); the scene goes on"""
    (door,), _ = room(s, "gen_t3_inline1024", models=["*1023"])
    s.drop('RegisterModel "*1024"', "bad inline model number")
    s.frame(EYE, [{"model": door}], twod=caption("model 1023 of 1024: the door, in the doorway"))
