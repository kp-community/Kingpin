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

from gen.scene import Scene
from scenes.common import BELOW_CAPTION, EYE, caption, room, scene

LETTERS = ("L", "l", "I", "i", "C", "c")  # gl_monolightmap's values, in the order played, one frame each


def frame(letter: str) -> int:
    """the frame drawn with gl_monolightmap letter"""
    return LETTERS.index(letter) + 1


@scene(
    "picture",
    "marked",
    same=[(frame(upper), frame(upper.lower()), BELOW_CAPTION) for upper in "LIC"],
    differ=[(frame("L"), frame("C"), BELOW_CAPTION)],
)
def world_monolightmap_case(s: Scene) -> None:
    """gen_rooms from room A with each gl_monolightmap letter in upper and lower case. The renderer restarts before
    each letter, because the lightmap pages take their format when the map loads. A lowercase letter must draw as its
    uppercase one; L's grey pages and C's coloured ones must differ"""
    for letter in LETTERS:
        s.cvar("gl_monolightmap", letter)
        s.restart()
        room(s)
        s.frame(EYE, twod=caption(f"gl_monolightmap {letter}"), shot=True)
