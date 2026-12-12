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
from scenes.common import room, scene


@scene(("drop", "Mod_ForName: NULL name"))
def limits_name_empty(s: Scene) -> None:
    """RegisterModel with an empty name: the renderer drops (ERR_DROP); the scene goes on with a 2D frame"""
    room(s)
    s.drop('RegisterModel ""', "Mod_ForName: NULL name")
    s.frame(None, twod=["DrawFill 0 0 640 480 4"])
