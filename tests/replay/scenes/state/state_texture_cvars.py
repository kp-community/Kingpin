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
from gen.scene import Scene, View
from scenes.common import BELOW_CAPTION, caption, room, scene


@scene("picture", "marked", differ=[(1, 2, BELOW_CAPTION), (1, 3, BELOW_CAPTION)])
def state_texture_cvars(s: Scene) -> None:
    """gl_texturemode GL_NEAREST between frames, then gl_picmip 2 at a video restart, on a near wall; the texture
    cvars are set and the library loaded again before the first frame, so the first textures are made with them"""
    near: View = {"org": (200, 40, 40), "ang": (0, -90, 0)}
    for name, value in (("gl_anisotropy", "1"), ("gl_texturemode", "GL_LINEAR_MIPMAP_NEAREST"), ("gl_picmip", "0")):
        s.cvar(name, value)
    s.restart()
    room(s)
    s.frame(near, twod=caption("GL_LINEAR_MIPMAP_NEAREST: smooth ramps between texels"), shot=True)
    s.cvar("gl_texturemode", "GL_NEAREST")
    s.frame(near, twod=caption("GL_NEAREST: hard texel edges"), shot=True)
    s.cvar("gl_texturemode", "GL_LINEAR_MIPMAP_NEAREST")
    s.cvar("gl_picmip", "2")
    s.restart()
    room(s)
    s.frame(near, twod=caption("gl_picmip 2: the ramps 4 times wider"), shot=True)
