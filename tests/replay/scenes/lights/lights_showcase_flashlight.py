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

from gen.lightsroom import EYE, enter, hand, show, spot, view_direction
from gen.scene import RLIGHT_SHADOWS, Entity, Scene, View
from scenes.common import scene

WHITE = (1.0, 1.0, 0.92)


@scene("picture", "marked")
def lights_showcase_flashlight(s: Scene) -> None:
    """the dim gen_lights hall and a flashlight held by the player, a shadowed spot with a beam and a flare at the
    eye's right hand, swept over the room in five frames: the glass pane (the light passes it, the pane lit by its
    opacity), the box model in front of the pillar and its shadow, the pillar, and the fence (its mesh on the wall
    behind). The yaw of the view goes -30, -15, 0, 15, 30 degrees"""
    (box,), _ = enter(s, models=["models/gen/twobox.mdx"])
    stand: list[Entity] = [{"model": box, "origin": (170.0, 256.0, 0.0), "angles": (0, 30, 0)}]
    for text, yaw in (
        ("flashlight on the glass pane", -30.0),
        ("the beam crossing the room", -15.0),
        ("the box, its shadow on the floor", 0.0),
        ("the pillar and its shadow", 15.0),
        ("the fence: its wire lit, its mesh on the wall", 30.0),
    ):
        view: View = {"org": EYE, "ang": (5.0, yaw, 0.0)}
        ahead = view_direction(view)
        at = hand(view)
        aim = tuple(a + 300.0 * d for a, d in zip(at, ahead, strict=True))
        torch = spot(
            at,
            aim,
            WHITE,
            450.0,
            (36.0, 18.0),
            flags=RLIGHT_SHADOWS,
            beam=0.6,
            flare=0.5,
            flare_size=24.0,
            flare_origin=at,
        )
        show(s, text, [torch], view, stand)
