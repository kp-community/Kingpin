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

from gen.content import MANY_MODELS
from gen.scene import Scene
from scenes.common import scene


@scene(("drop", "MAX_MOD_KNOWN"))
def limits_models_over_cap(s: Scene) -> None:
    """one model past the renderer's 512 model slots: it drops (ERR_DROP); the scene goes on with a 2D frame"""
    s.begin("gen_rooms")
    for k in range(MANY_MODELS - 1):
        s.model(f"models/gen/many/c{k:03d}.md2")
    s.drop(f'RegisterModel "models/gen/many/c{MANY_MODELS - 1:03d}.md2"', "mod_numknown == MAX_MOD_KNOWN")
    s.frame(None, twod=["DrawFill 0 0 640 480 4"])
