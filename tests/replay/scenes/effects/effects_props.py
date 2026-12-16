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
from scenes.common import EYE, RF_BEAM, caption, room, scene


@scene("picture", [2], game="effects")
def effects_props(s: Scene) -> None:
    """a game folder with a sprites/effects.props that changes the plain particle (additive, tinted, brighter, larger,
    soft, faded near the eye), the three fire particles (their colour ramp and sizes), the weather particles and the
    beam (width, colour): the same kinds of particles as in the other scenes, and two beams, over two frames"""
    room(s)
    s.x("SetEnvironmentMap 0 0,0,0 0 0,0,0")  # as the engine at each map: the renderer reads sprites/effects.props here
    plain = [((120 + (k % 8) * 12, 70 + (k // 8) * 12, 20 + (k % 3) * 20), (k * 11) % 255, 0.8, 0) for k in range(32)]
    fire = [((150 + 14 * k, 120, 30 + 12 * j), 0, 0.2 + 0.2 * k, 50 + j) for k in range(4) for j in range(3)]
    weather = [((100 + (k % 10) * 14, 40 + (k // 10) * 20, 110 - (k % 7) * 8), 7, 0.7, 0) for k in range(40)]
    beams: list[Entity] = [
        {
            "model": "0",
            "flags": RF_BEAM,
            "origin": (140, 176 - 40 * k, 8),
            "oldorigin": (200, 196 - 40 * k, 112),
            "frame": 8,
            "skinnum": 0x0F,
            "alpha": 0.3,
        }
        for k in range(2)
    ]
    twod = caption("effects.props: particles, fire, weather, beams")
    for _ in range(2):
        s.frame(EYE, beams, particles=plain + fire, weather=weather, twod=twod)
