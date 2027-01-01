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

import hashlib

from gen.scene import Scene
from scenes.common import caption, room, scene


@scene("picture", "marked", same=[(1, 2)])
def twod_stretchraw_freed_slot(s: Scene) -> None:
    """a cinematic frame (DrawStretchRaw, a 64x64 pattern stretched over most of the screen), then the same frame after
    a level change that frees a skin's image slot and a change of gl_texturemode to GL_LINEAR_MIPMAP_LINEAR, with
    gl_anisotropy at its default (16). The cinematic's texture keeps its nearest filtering, so the two pictures must
    be equal"""
    s.begin("gen_rooms")
    s.skin("models/gen/box.tga")
    s.sky("gen")
    s.end()
    s.blob = bytes(((x // 4) ^ (y // 4)) * 16 & 255 for y in range(64) for x in range(64))
    sha = hashlib.sha256(s.blob).hexdigest()
    pal = "".join(f"{k:02x}{k:02x}{255 - k:02x}" for k in range(256))
    twod = [
        "CinematicSetPalette " + pal,
        "DrawFill 0 0 640 480 4",
        "DrawStretchRaw 64 48 512 384 64 64 blob=0 sha256=" + sha,
        *caption("cinematic: hard-edged squares, the same in both frames", bottom=True),
    ]
    s.frame(None, twod=twod, shot=True)
    room(s)  # the skin is not registered again, so its slot is freed
    s.cvar("gl_texturemode", "GL_LINEAR_MIPMAP_LINEAR")
    s.frame(None, twod=twod, shot=True)
