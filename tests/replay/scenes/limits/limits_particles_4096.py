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


@scene("picture", [2], order=3)
def limits_particles_4096(s: Scene) -> None:
    """4096 particles (MAX_PARTICLES), a cube of colour ramps"""
    room(s)
    ps = [
        ((120 + (k % 16) * 6, 80 + ((k // 16) % 16) * 6, 8 + (k // 256) * 6), (k * 7) % 255, 0.8) for k in range(4096)
    ]
    for _ in range(2):
        s.frame(EYE, particles=ps, twod=caption("4096 particles: a cube of 16 x 16 x 16"))
