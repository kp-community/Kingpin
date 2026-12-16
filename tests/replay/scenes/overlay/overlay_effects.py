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


@scene("picture", "marked")
def overlay_effects(s: Scene) -> None:
    """a map with an overlay that asks for fog and bloom (gen_ovl_fx.overlay.glb), with r_post 1 and r_bloom 1: a
    glowing bulb (an emissive material), a pipe over the room and two drip emitters, run for two seconds so that drops
    fall and splash"""
    s.cvar("r_post", "1")
    s.cvar("r_bloom", "1")
    s.restart()
    room(s, "gen_ovl_fx")
    for _ in range(19):
        s.frame(EYE, [], dt=0.1)
    s.frame(EYE, [], twod=caption("overlay: fog, bloom, a bulb, drips"), shot=True)
