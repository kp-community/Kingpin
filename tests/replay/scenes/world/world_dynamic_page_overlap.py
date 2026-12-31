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

from gen.limits import OVERLAP
from gen.scene import Colour, Light, Scene
from gen.tiles import VIEW, in_front
from scenes.common import caption, room, scene

# a light 4 units in front of the wall reaches 24 units along it: its tile and the eight around it are rebuilt, about
# half of each neighbour visibly lit
RADIUS = 28.0
RED, BLUE, GREEN, YELLOW, WHITE = (3, 0.4, 0.4), (0.4, 0.6, 3), (0.4, 3, 0.4), (3, 2.7, 0.3), (3, 3, 3)


def lights(first: Colour, second: Colour) -> list[Light]:
    return [
        (in_front(OVERLAP, 1, 1, 4), first, RADIUS),  # page 1, the second row of tiles
        (in_front(OVERLAP, 3, 1, 4), second, RADIUS),  # page 2, at the same place
        (in_front(OVERLAP, 1, 15, 4), GREEN, RADIUS),  # page 1's last tile, along its top edge
        (in_front(OVERLAP, 2, 0, 4), YELLOW, RADIUS),  # page 2's first tile, at its corner
        (in_front(OVERLAP, 4, 7.5, 4), WHITE, RADIUS),  # narrow tiles: page 2's column, then page 3's row
    ]


@scene(
    "picture",
    [1, 2, 3, 4],
    counts={
        2: {"uploads": 33, "rounds": 27},
        3: {"uploads": 33, "rounds": 27},
        4: {"uploads": 0, "rounds": 0},
    },
    same=[(1, 4)],
)
def world_dynamic_page_overlap(s: Scene) -> None:
    """dynamic lights on gen_t3_overlap (gen/limits.py page_overlap): a lit face is rebuilt with its lights into the
    dynamic page at its own place and drawn from there at the end of the walk, several uploads to a round where their
    places do not meet. Frame 1: no light, every tile from its own page. Frame 2: a red light on row 1 and a blue one on
    row 3, whose tiles have their lightmaps at the same places on pages 1 and 2 (row 2, lit by both, shares places with
    row 0, lit by the red one), so the dynamic page is written at one place twice in the frame, each tile showing its
    own light only; a green light on page 1's last tile, along the page's top edge; a yellow one on page 2's first tile,
    at its corner; a white one on the narrow tiles of rows 4 and 5, the 8 in page 2's column on the left and the next
    ones side by side on page 3. Frame 3: the red and the blue light swapped. Frame 4: no light again, the picture of
    frame 1. Frames 2 and 3 each upload 33 lightmaps into the dynamic page, in 27 rounds"""
    room(s, "gen_t3_overlap")
    s.frame(VIEW, twod=caption("no light"))
    s.frame(VIEW, dlights=lights(RED, BLUE), twod=caption("red on page 1, blue at the same place on page 2"))
    s.frame(VIEW, dlights=lights(BLUE, RED), twod=caption("blue on page 1, red at the same place on page 2"))
    s.frame(VIEW, twod=caption("no light"))
