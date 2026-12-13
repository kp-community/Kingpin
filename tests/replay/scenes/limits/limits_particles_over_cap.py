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
from scenes.common import EYE, room, scene


@scene("survive")
def limits_particles_over_cap(s: Scene) -> None:
    """5000 particles, more than the engine's MAX_PARTICLES (4096): the renderer loops num_particles"""
    room(s)
    ps = [
        ((120 + (k % 20) * 5, 80 + ((k // 20) % 20) * 5, 8 + (k // 400) * 6), (k * 7) % 255, 0.8) for k in range(5000)
    ]
    for _ in range(2):
        s.frame(EYE, particles=ps)
