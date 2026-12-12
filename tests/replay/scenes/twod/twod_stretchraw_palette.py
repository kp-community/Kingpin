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
from scenes.common import EYE, caption, room, scene


@scene("picture", [1], order=3)
def twod_stretchraw_palette(s: Scene) -> None:
    """a cinematic frame: DrawStretchRaw with a generated 256x256 image and palette (setting a palette clears the
    screen, as in 1999), then the palette reset in the next frame"""
    room(s)
    pal = "".join(f"{k:02x}{255 - k:02x}{(k * 3) % 256:02x}" for k in range(256))
    s.blob = bytes(((x ^ y) & 255) for y in range(256) for x in range(256))
    sha = hashlib.sha256(s.blob).hexdigest()
    raw = "DrawStretchRaw 64 48 512 384 256 256 blob=0 sha256=" + sha
    s.frame(EYE, twod=["CinematicSetPalette " + pal, raw, *caption("cinematic: 256x256 pattern, its own palette")])
    s.frame(EYE, twod=["CinematicSetPalette null"])
