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
from scenes.common import scene


@scene(("drop", "gen_nosuch"), order=5)
def state_drop_missing_map(s: Scene) -> None:
    """BeginRegistration of a map that does not exist: the renderer drops (ERR_DROP); the scene goes on with a 2D
    frame"""
    s.drop('BeginRegistration "gen_nosuch"', "maps/gen_nosuch.bsp not found")
    s.frame(None, twod=["DrawFill 0 0 640 480 4"])
