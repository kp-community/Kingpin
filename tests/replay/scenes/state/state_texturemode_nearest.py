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
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2, 3, 4], differ=[(1, 2, (0, 12, 640, 480)), (1, 3, (0, 12, 640, 480))])
def state_texturemode_nearest(s: Scene) -> None:
    """gl_texturemode changed between frames, with gl_anisotropy at its default (16): GL_LINEAR_MIPMAP_NEAREST (the
    default, anisotropic), GL_NEAREST and GL_NEAREST_MIPMAP_NEAREST (sharp texels, no anisotropy), then back to
    GL_LINEAR_MIPMAP_NEAREST (anisotropic again)"""
    room(s)
    view: View = {**EYE, "org": (8, 128, 40), "ang": (12, 0, 0)}  # along room A's floor, at a grazing angle
    for mode in ("GL_LINEAR_MIPMAP_NEAREST", "GL_NEAREST", "GL_NEAREST_MIPMAP_NEAREST", "GL_LINEAR_MIPMAP_NEAREST"):
        s.cvar("gl_texturemode", mode)
        s.frame(view, twod=caption(f"gl_texturemode {mode.lower()}"))
