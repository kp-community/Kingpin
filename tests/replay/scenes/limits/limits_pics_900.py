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

from gen.content import MANY_PICS
from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1])
def limits_pics_900(s: Scene) -> None:
    """900 pictures registered, near the renderer's 1024 images, each drawn as a tile of a 30 x 30 grid"""
    names = [f"/pics/gen/many/p{k:03d}.tga" for k in range(MANY_PICS)]
    room(s, pics=names)
    tiles = [f'DrawStretchPic {80 + (k % 30) * 16} {20 + (k // 30) * 15} 15 14 "{n}"' for k, n in enumerate(names)]
    s.frame(EYE, twod=[*tiles, *caption("900 pictures: a smooth colour grid, no gap", bottom=True)])
