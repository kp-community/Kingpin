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
from gen.scene import Scene
from scenes.common import BELOW_CAPTION, EYE, caption, room, scene, view_weapon


@scene("picture", [2, 4], differ=[(2, 4, BELOW_CAPTION)])
def models_weapon_hands(s: Scene) -> None:
    """a view weapon (a gun with a sight on one side, weapon model, depth hack, minimum light) with hand 0, drawn as
    is, and hand 1, mirrored to the other side of the view"""
    (gun,), _ = room(s, models=["models/gen/feat_gun.mdx"])
    for hand in ("0", "1"):
        s.cvar("hand", hand)
        for _ in range(2):
            s.frame(
                EYE,
                [{**view_weapon(gun), "origin": (66, 118, 46), "angles": (0, 8, 0)}],
                twod=caption(f"view weapon, hand {hand}"),
            )
