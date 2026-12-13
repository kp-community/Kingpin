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

from gen.scene import Entity, Scene
from scenes.common import EYE, RF_TRANSLUCENT, caption, room, scene


@scene("picture", [1, 2, 3, 4])
def state_texturemode_alpha(s: Scene) -> None:
    """gl_texturemode changed between frames while a sprite is drawn: with the stock OpenGL driver (gl_driver
    opengl32) its texture has alpha and only one level, so it keeps its texture when the mode has a mipmap filter
    (GL_NEAREST_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_LINEAR) and with GL_NEAREST, then with the default mode again"""
    s.cvar("gl_driver", "opengl32")  # the name the stock driver has; the tests' library is a path (--gl-driver)
    (spr,), _ = room(s, models=["sprites/gen_flare.sp2"])
    e: list[Entity] = [{"model": spr, "origin": (180, 130, 48), "flags": RF_TRANSLUCENT, "alpha": 0.9}]
    for mode in ("GL_NEAREST_MIPMAP_LINEAR", "GL_LINEAR_MIPMAP_LINEAR", "GL_NEAREST", "GL_LINEAR_MIPMAP_NEAREST"):
        s.cvar("gl_texturemode", mode)
        s.frame(EYE, e, twod=caption(f"sprite, gl_texturemode {mode.lower()}"))
