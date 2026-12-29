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
from scenes.common import caption, room, scene

VIEW: View = {"org": (40, 128, 96), "ang": (45, 0, 0)}  # down at the floor, the room's one lit face
CAPTION = "a floor lit white at gl_modulate 1e5, 1e8 and 1e12: fully bright"
# each frame's gl_modulate and the brightness of light style 0. The style changes every frame so that the floor's
# lightmap is built again with that gl_modulate. At 1e5 the floor comes out at exactly 255 with style 0.4 (254 with 0.5)
STEPS = (("100000", 0.4), ("100000000", 0.6), ("1000000000000", 0.7))


@scene("picture", [1, 2, 3], same=[(1, 2), (2, 3)])
def world_modulate_huge(s: Scene) -> None:
    """gen_luxels_o's floor, lit by one flat white lightmap (160 in each channel) of style 0, at gl_modulate 1e5, 1e8
    and 1e12. At the two larger values the combined light is past the range of an int, and the renderer stops it at
    2^24, so all three frames draw the floor fully bright and are the same. The walls and the ceiling have no
    lightmap"""
    room(s, "gen_luxels_o")
    for modulate, style in STEPS:
        s.cvar("gl_modulate", modulate)
        s.frame(VIEW, styles={0: (style, style, style)}, twod=caption(CAPTION))
