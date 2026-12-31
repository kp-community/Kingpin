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

from gen import bsp
from gen.content import REFLECTION_SKY
from gen.scene import Entity, Scene, View
from scenes.common import caption, room, scene

# gen_waterrefl (gen/bsp.py water_reflect_hall): the opaque bay is at z 16, the translucent one at z 64
OPAQUE_ABOVE: View = {"org": (40, 168, 166), "ang": (40, 0, 0)}
OPAQUE_LOW: View = {"org": (100, 168, 56), "ang": (25, 0, 0)}
TRANSLUCENT_SIDE: View = {"org": (300, 760, 180), "ang": (25, 270, 0)}
TRANSLUCENT_CORNER: View = {"org": (60, 660, 100), "ang": (20, 315, 0)}
TRANSLUCENT_BOX: View = {"org": (300, 720, 170), "ang": (35, 270, 0)}
OPAQUE_NEAR: View = {"org": (224, 168, 100), "ang": (75, 0, 0)}
UNDER_TRANSLUCENT: View = {"org": (300, 488, 24), "ang": (-60, 0, 0)}

LOGS = [
    f"textures/{name}.tga: material from its .props (differs 10)"
    for name in (bsp.REFLWATER_OPAQUE, bsp.REFLWATER_TRANS)
]


@scene("picture", "marked", logs=LOGS)
def world_water_reflect(s: Scene) -> None:
    """water whose texture's .props gives it the sky's window reflection, on gen_waterrefl, a map made for this scene:
    an opaque and a translucent bay, each cut into 7 x 5 pieces of unequal size. 1 the opaque bay from above, with a
    plain pool beyond it that does not reflect; 2 the opaque bay low along the water, its near pieces large; 3 the
    translucent bay from the side; 4 the translucent bay low across a corner; 5 an opaque box on the floor under the
    translucent water, seen through it; 6 the opaque bay from close above, looking down at its pieces' edges; 7 the
    translucent bay from under the water, looking up at its face on that side, which reflects too"""
    (box,), _ = room(s, "gen_waterrefl", models=["*1"], sky=REFLECTION_SKY)
    s.frame(OPAQUE_ABOVE, twod=caption("opaque water from above, a plain pool beyond"), shot=True)
    s.frame(OPAQUE_LOW, twod=caption("opaque water, low along it"), shot=True)
    s.frame(TRANSLUCENT_SIDE, twod=caption("translucent water from the side"), shot=True)
    s.frame(TRANSLUCENT_CORNER, twod=caption("translucent water, low across a corner"), shot=True)
    under: list[Entity] = [{"model": box, "origin": (300, 488, 0)}]
    s.frame(TRANSLUCENT_BOX, under, twod=caption("a box under translucent water"), shot=True)
    s.frame(OPAQUE_NEAR, twod=caption("opaque water from close above, piece edges"), shot=True)
    s.frame(UNDER_TRANSLUCENT, twod=caption("translucent water from below"), shot=True)
