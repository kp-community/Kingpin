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
def world_pages_127(s: Scene) -> None:
    """a map of 4,033 tiles needs a 127th lightmap page, which the renderer refuses when it uploads the last page
    (the first lightmap page is the dynamic one, so a map has 126): the map is dropped and the next one draws"""
    s.drop('BeginRegistration "gen_t3_pages127"', "MAX_LIGHTMAPS exceeded")
    room(s)
    s.frame(EYE, twod=caption("the 127-page map was refused: the two rooms draw"))
