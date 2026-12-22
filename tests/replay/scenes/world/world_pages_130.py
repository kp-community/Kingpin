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


@scene("picture", [1], logs=["MAX_LIGHTMAPS exceeded"])
def world_pages_130(s: Scene) -> None:
    """a map of 4,129 tiles fills the lightmap pages while it loads: the renderer refuses it with the 127th page not yet
    full (the other site of the same refusal as world_pages_127): the map is dropped and the next one draws"""
    s.drop('BeginRegistration "gen_t3_pages130"', "MAX_LIGHTMAPS exceeded")
    room(s)
    s.frame(EYE, twod=caption("the 130-page map was refused: the two rooms draw"))
