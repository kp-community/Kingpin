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

from gen.scene import Entity, Lightpaint, Scene, View
from scenes.common import caption, room, scene

# the room's node chain cut along x by 1,500 planes, each node's front child the next node: from the last slab (x above
# 255.83) the near side of every node is its front, so the world's walk holds every node of the chain at once; from the
# first slab (x below 0.18) it holds about one
FAR_END: View = {"org": (255.9, 128, 56), "ang": (10, 180, 0)}
NEAR_END: View = {"org": (0.1, 128, 56), "ang": (10, 0, 0)}
MIDDLE: View = {"org": (128, 30, 100), "ang": (30, 90, 0)}


@scene("picture", [1, 2, 3])
def world_chain(s: Scene) -> None:
    """gen_chain, a room whose node tree is 1,506 nodes deep, from the far end of the chain, the near end and the
    middle: the walls, a dynamic light whose radius spans every plane of the chain (its walk keeps the slab of each
    node pending at once), a light paint patch on the floor at x 200 (the planes from x 160 to 240) and a model lit
    from the floor below it"""
    (box,), _ = room(s, "gen_chain", models=["models/gen/box.md2"])
    model: Entity = {"model": box, "origin": (128, 160, 0), "angles": (0, 30, 0)}
    light = ((130, 96, 64), (1.0, 0.5, 0.2), 200.0)
    patch: Lightpaint = ((200, 128, 4), 40.0, (0.8, 0.2, 0.4, 1.0))
    s.frame(FAR_END, [model], dlights=[light], lightpaints=[patch], twod=caption("from the far end of the chain"))
    s.frame(NEAR_END, [model], dlights=[light], twod=caption("from the near end of the chain"))
    s.frame(MIDDLE, [model], dlights=[light], twod=caption("from the middle, above the floor"))
