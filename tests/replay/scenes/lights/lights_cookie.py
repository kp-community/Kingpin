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

from gen.lightsroom import arrow, enter, show, spot
from gen.scene import Scene, View
from scenes.common import BELOW_CAPTION, RIMG_SKIN, scene

WHITE = (1.0, 1.0, 1.0)
FACING: View = {"org": (150.0, 230.0, 80.0), "ang": (0, -90, 0)}  # looking along -y at the wall y = 0
LAMP, WALL = (150.0, 200.0, 80.0), (150.0, 0.0, 80.0)  # 200 units from the wall, clear of the pillar


@scene(
    "picture",
    "marked",
    same=[(5, 7, BELOW_CAPTION)],
    differ=[(2, 3, BELOW_CAPTION), (5, 6, BELOW_CAPTION)],
)
def lights_cookie(s: Scene) -> None:
    """gen_lights, a spot light with a cookie: a picture of a white arrow pointing to the top on black, made as a
    skin (RIMG_SKIN) so that a registration without it frees it. 1: the spot shines at the wall y = 0 with the world's
    up as its up: the arrow on the wall points up. 2: the same spot with its up along +x: the arrow is turned a
    quarter. 3: after a second registration that does not register the cookie again the handle is no longer a live
    image: the renderer leaves the light out (the hall unlit, the picture of 5). 4: the same spot with no cookie: a
    round spot. 5: no light. Shots 1 and 2 are frames 2 and 3 (frame 1 is the warm-up); shots 3 to 5 follow a second
    warm-up (frames 5 to 7)"""
    _, (cookie,) = enter(s, cookies=[arrow()], cookie_flags=RIMG_SKIN)
    lamp = spot(LAMP, WALL, WHITE, 600.0, (20.0, 20.0), cookie=cookie)
    show(s, "cookie: an arrow pointing up", [lamp], FACING)
    show(s, "the same cookie, up along x: turned", [{**lamp, "up": (1.0, 0.0, 0.0)}], FACING)
    enter(s)
    show(s, "the cookie is no longer live: no light", [lamp], FACING)
    show(s, "no cookie: a round spot", [{**lamp, "cookie": "0"}], FACING)
    show(s, "no light", (), FACING)
