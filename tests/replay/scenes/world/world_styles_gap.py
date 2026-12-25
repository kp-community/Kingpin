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

HALF = {0: (0.5, 0.5, 0.5)}  # style 0 changed: the world shader takes every lit face
CAPTION = "style 0 at half on the world shader: the floor lit by its first style alone"


@scene(
    "picture",
    "marked",
    logs=["world lighting: shader path (1 lightmap pages x 4 style slots)"] * 2,
    same=[(1, 2)],
)
def world_styles_gap(s: Scene) -> None:
    """room A's floor with the styles 0, none, 0, 0 (gen_stylegap) and with 0, none, none, none (gen_stylegap_one), each
    map's lighting one style for the floor, drawn on the world shader with style 0 changed so that the shader takes the
    floor: every reader of a face's styles stops at the first unused one, so the shader's other style slots of the floor
    stay empty and the two maps' frames are the same. The maps have no water or sky, so nothing in view changes with
    the time"""
    s.cvar("r_worldshader", "1")
    for mapname in ("gen_stylegap", "gen_stylegap_one"):
        room(s, mapname)
        s.frame(EYE, styles=HALF, twod=caption(CAPTION), shot=True)
