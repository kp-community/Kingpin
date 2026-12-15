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
from scenes.common import EYE, caption, room, scene


@scene("picture", [3])
def ent_skin_in_game(s: Scene) -> None:
    """a custom player skin registered once the map runs (RegisterSkin after EndRegistration), and a skin added to a
    model there (RegisterModelSkin): the images load when they are asked for here, as the host plays them (r_async 0),
    so the third frame shows both"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    skin = s.skin("models/gen/box.tga")
    s.model_skin(two, "b")
    e: list[Entity] = [
        {"model": two, "origin": (180, 140, 0), "skin": skin},
        {"model": two, "origin": (180, 60, 0), "skinnum": 2},
    ]
    for _ in range(3):
        s.frame(EYE, e, twod=caption("green by skin, green by skinnum 2"))
