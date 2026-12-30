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
"""drawcvars.py: every cvar the renderer registers, with its role in the draw-path map: picture (it changes what is
drawn, and a shot proves it), setting (a draw-path setting of drawpaths.SETTINGS), output (the window, screenshots,
files written after a frame), diagnostic (prints or logs only) or engine (the engine's own cvar, read by the
renderer)."""

from dataclasses import dataclass
from typing import Literal

Role = Literal["picture", "setting", "output", "diagnostic", "engine"]
# what proves a picture cvar acts: a shot of drawpaths_switches with the cvar at that value (on that drawer, which must
# differ from the drawer's shot at the defaults in the named region, or the whole frame; with a public issue number
# when it is known not to), or a scene whose differ holds it
ShotProof = tuple[Literal["shot"], str, str, str | None, str]
SceneProof = tuple[Literal["scene"], str]
Proof = ShotProof | SceneProof | None

UNFILED = "#?"  # an issue mark not filed yet: the draw-path check fails on it


@dataclass(frozen=True)
class CvarRow:
    role: Role
    default: str
    reason: str
    proof: Proof = None


CVARS: dict[str, CvarRow] = {
    "gl_ext_multitexture": CvarRow("setting", "1", "0: the single-texture path", ("scene", "drawpaths_nomt")),
    "r_worldshader": CvarRow("setting", "0", "1: the world lighting shader", ("scene", "drawpaths_worldshader")),
    "r_bloom": CvarRow("setting", "0", "1: bloom after the frame", ("scene", "drawpaths_bloom")),
    "gl_fog": CvarRow("picture", "1", "0: no fog", ("scene", "drawpaths_fog")),
    "r_overlay_relief": CvarRow("picture", "1", "0: the overlay's relief off", ("scene", "drawpaths_overlay")),
    "r_alphalightmaps": CvarRow(
        "picture",
        "1",
        "0: a translucent brush entity's lightmaps are not blended on the single-texture path",
        ("scene", "drawpaths_nomt"),
    ),
    "gl_reflections": CvarRow(
        "picture",
        "1",
        "0: no fake reflection on fake-reflection faces",
        ("shot", "0", "world", "reflect_fake", UNFILED),
    ),
    "gl_specular": CvarRow(
        "picture", "1", "0: a specular face takes dynamic light", ("shot", "0", "world", "specular", "")
    ),
    "gl_showtris": CvarRow(
        "picture", "0", "1: the triangles' outlines over the frame", ("shot", "1", "world", None, UNFILED)
    ),
}


def switch_rows() -> dict[str, tuple[str, str, str | None, str]]:
    """the cvars whose proof is a shot of drawpaths_switches: cvar -> (value, drawer, region or None, issue), in the
    order drawpaths.switch_plan() takes"""
    return {name: (p[1], p[2], p[3], p[4]) for name, row in CVARS.items() if (p := row.proof) and p[0] == "shot"}
