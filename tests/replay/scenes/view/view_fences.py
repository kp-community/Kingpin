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


from gen.scene import Scene, View
from scenes.common import caption, room, scene

FENCES: View = {"org": (150, 208, 40), "ang": (0, 0, 0)}  # room A, close to the three fences in the shared wall


@scene("picture", [1, 2, 3], differ=[(1, 2, (0, 64, 480, 192)), (1, 3, (128, 192, 416, 320))])
def view_fences(s: Scene) -> None:
    """the shared wall's three wire fences (alpha-tested, SURF_ALPHA), seen from room A: the first and the middle one
    with a frame of opaque texels, drawn with the opaque faces, the first one tile high (its texture clamped, no
    wire from the opposite edge) and the middle one two tiles high; the last one's texture has a transparent border
    and is drawn with the translucent faces; no light, a dynamic light, and light painted on them"""
    room(s, "gen_fences")
    light = [((236, 208, 32), (1.0, 0.8, 0.2), 100.0)]
    paint = [((255, 176, 32), 20.0, (1.0, 1.0, 0.1, 0.1)), ((255, 240, 32), 20.0, (1.0, 1.0, 0.1, 0.1))]
    s.frame(FENCES, twod=caption("three fences, no light"))
    s.frame(FENCES, dlights=light, twod=caption("a dynamic light in front of the fences"))
    s.frame(FENCES, lightpaints=paint, twod=caption("light painted on the first and the last fence"))
