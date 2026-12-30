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

from gen.scene import Light, Scene, View
from scenes.common import caption, room, scene

FENCES: View = {"org": (150, 208, 40), "ang": (0, 0, 0)}  # room A, close to the three fences in the shared wall
LIGHT: Light = ((236, 196, 32), (1.0, 0.8, 0.2), 90.0)  # yellow, 20 units in front of the fences
FOG = "SetEnvironmentMap 0.006 0.6,0.5,0.4 0 0,0,0"  # brown, about half the colour at the fences


@scene("picture", "marked")
def world_fences_lit_fog(s: Scene) -> None:
    """the shared wall's three wire fences in fog, as view_fences sees them: the first one tile high, its texture
    clamped (SURF_CLAMP_T), and the middle one drawn with the opaque faces, the last one (a transparent border) with
    the translucent ones. Frames 1 and 2, gen_fences: the default alpha test (GL_GREATER at the texture's cutoff),
    without and with a yellow light in front of the fences. Frames 3 and 4, gen_fences_props: the first two fences'
    texture has a .props that makes the test GL_GEQUAL 0.2 (the wire's filtered edges kept: thicker wire); the last
    one's has none; without and with the light"""
    for name, what in (("gen_fences", "default alpha test"), ("gen_fences_props", "alpha test >= 0.2 (.props)")):
        room(s, name)
        s.x(FOG)
        s.frame(FENCES, twod=caption(f"fences in fog, {what}"), shot=True)
        s.frame(FENCES, dlights=[LIGHT], twod=caption(f"lit fences in fog, {what}"), shot=True)
