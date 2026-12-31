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

import math

from gen.bsp import far
from gen.formats import Point
from gen.scene import Entity, Light, Scene, View
from scenes.common import RF2_SURF_ALPHA, RF_TRANSLUCENT, caption, room, scene

VIEW: View = {"org": far((8, 128, 60)), "ang": (8, 0, 0)}  # room A, from its back wall to the doorway
DOOR_MIDDLE = far((256, 128, 48))  # the middle of the map's door (inline model *1)


def turned(yaw: float, move: Point) -> Point:
    """the origin of an entity of the door turned by yaw about its own middle, then moved by move: the entity turns
    the model about the model's origin, so the turn about the middle is taken back"""
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    x, y, _ = DOOR_MIDDLE
    return (x - (c * x - s * y) + move[0], y - (s * x + c * y) + move[1], move[2])


def doors(door: str) -> list[Entity]:
    return [
        {"model": door},  # in place
        {"model": door, "origin": (-60, 80, 0)},  # on the left
        {"model": door, "origin": turned(20, (-60, -80, 0)), "angles": (0, 20, 0)},  # on the right, turned
        {"model": door, "origin": (-100, 0, 0), "flags": RF_TRANSLUCENT},  # in front of the one in place
        {"model": door, "origin": (-140, 40, -56), "renderfx2": RF2_SURF_ALPHA},  # low, before the left one
    ]


LIGHT: Light = (far((228, 128, 48)), (1.5, 0.4, 0.2), 120.0)  # red, 20 units in front of the door in place
PLAIN = "five doors far from the origin; no fog"


@scene("picture", [1, 2, 3, 4, 5], same=[(2, 5)])
def world_entity_buckets_order(s: Scene) -> None:
    """five entities of one inline model, the map's door (six faces of one texture on one lightmap page), in gen_far:
    the two rooms 24,576 units along x, 16,384 against y and 4,096 up from the origin, so every coordinate is large.
    The door in place; one on the left; one on the right turned 20 degrees about its middle; a translucent one
    (RF_TRANSLUCENT; its texture has no alpha channel, so it blends at a quarter) in front of the door in place; one
    with RF2_SURF_ALPHA, sunk 56 of its 96 units into the floor, in front of the one on the left. Frame 1: the map's
    first frame, every face rebuilt and drawn one at a time. Frame 2: the opaque doors' faces plain, in buckets: one
    model under three matrices. Frame 3: a red light on the door in place. Frame 4: real fog, grey-blue. Frame 5: no fog
    (gl_fog 0), the picture of frame 2, whose fog has density 0"""
    (door,), _ = room(s, "gen_far", models=["*1"])
    s.frame(VIEW, doors(door), twod=caption("five doors far from the origin; the map's first frame"))
    s.frame(VIEW, doors(door), twod=caption(PLAIN))
    s.frame(VIEW, doors(door), dlights=[LIGHT], twod=caption("five doors far from the origin; a red light"))
    s.x("SetEnvironmentMap 0.004 0.45,0.5,0.6 0 0,0,0")
    s.frame(VIEW, doors(door), twod=caption("five doors far from the origin; fog"))
    s.cvar("gl_fog", "0")
    s.frame(VIEW, doors(door), twod=caption(PLAIN))
