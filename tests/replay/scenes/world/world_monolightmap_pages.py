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

from gen import glassroom
from gen.content import REFLECTION_SKY
from gen.scene import Entity, Scene, View
from scenes import DifferPair
from scenes.common import BELOW_CAPTION, RF_TRANSLUCENT, caption, room, scene

VIEW: View = {"org": glassroom.EYE, "ang": (0, 0, 0)}
FORMATS = ("0", "L", "I", "A", "C")  # gl_monolightmap's values, in the order played
# a cool light in front of the dynamic panel: blue is its brightest part, so a one-channel page reads it otherwise
LIGHT = glassroom.light_in_front("dynamic", (0.4, 0.6, 1.0), 100.0)
# what each format's frames show, in order; the warm-up is not saved
SHOTS = {
    "warm-up": "warm-up",
    "plain": "",
    "dlight": ": a light",
    "style": ": style 32 off",
    "lightmap": ": gl_lightmap 1, no box",
    "lightmap_box": ": gl_lightmap 1, the box",
}
PLAN = [(fmt, shot) for fmt in FORMATS for shot in SHOTS if shot != "lightmap_box" or fmt == "A"]


def number(fmt: str, shot: str) -> int:
    """a frame's number, counted over every frame of the scene, warm-ups included"""
    return PLAN.index((fmt, shot)) + 1


def assertions() -> list[DifferPair]:
    """each format but A (its pages read black whatever the light) must change with the dynamic light, the style and
    gl_lightmap 1, and L's pages must read the warm panels otherwise than format 0's"""
    out: list[DifferPair] = []
    for fmt in FORMATS:
        if fmt != "A":
            out.append((number(fmt, "plain"), number(fmt, "dlight"), glassroom.rect("dynamic")))
            out.append((number(fmt, "plain"), number(fmt, "style"), glassroom.rect("switched")))
            out.append((number(fmt, "plain"), number(fmt, "lightmap"), BELOW_CAPTION))
    out.append((number("0", "plain"), number("L", "plain"), glassroom.rect("wall")))
    return out


@scene("picture", "marked", differ=assertions())
def world_monolightmap_pages(s: Scene) -> None:
    """gen_glass (gen/glassroom.py) with each gl_monolightmap format: 0 (three channels), L (one, read as luminance),
    I (one, read as intensity), A and C (four), the renderer restarted after each change so that the map's pages are
    made in it. The opaque panels are lit by a warm light: four of them each in a bucket of its own, one with a dynamic
    light in front of it (the dynamic page) and one with light style 32 (its own page); above them the lit panes; and
    the plain box *2 (RF_TRANSLUCENT) in front of the sky window. Each format: a warm-up, then as it is, the dynamic
    light, light style 32 off and gl_lightmap 1 without the box; format A also gl_lightmap 1 with the box. Format A's
    pages read black (A's texels are made for a blend pass this renderer does not have), so its frames are pinned by
    their hashes alone"""
    ents: list[Entity] = []
    for fmt, shot in PLAN:
        lightmap = "1" if shot.startswith("lightmap") else "0"
        if s.cvars.get("gl_lightmap", "0") != lightmap:
            s.cvar("gl_lightmap", lightmap)
        if shot == "warm-up":
            if fmt != "0":
                s.cvar("gl_monolightmap", fmt)
                s.restart()
            (box,), _ = room(s, glassroom.MAP, models=["*2"], sky=REFLECTION_SKY)
            ents = [{"model": box, "origin": glassroom.at(480, 336), "flags": RF_TRANSLUCENT}]
        s.frame(
            VIEW,
            [] if shot == "lightmap" else ents,
            dlights=[LIGHT] if shot == "dlight" else [],
            styles={glassroom.SWITCHED: (0.0, 0.0, 0.0)} if shot == "style" else {},
            twod=caption(f"gl_monolightmap {fmt}{SHOTS[shot]}"),
            shot=shot != "warm-up",
        )
