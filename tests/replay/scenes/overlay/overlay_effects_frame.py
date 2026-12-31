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
def overlay_effects_frame(s: Scene) -> None:
    """overlay_effects with the view in the offscreen frame (r_post_frame 1): the bulb's emissive glow drawn with the
    depth resolved out of that frame"""
    s.cvar("r_post", "1")
    s.cvar("r_post_frame", "1")
    s.cvar("r_bloom", "1")
    s.restart()
    room(s, "gen_ovl_fx")
    for _ in range(19):
        s.frame(EYE, [], dt=0.1)
    s.frame(EYE, [], twod=caption("overlay, offscreen frame: fog, bloom, a bulb"), shot=True)
