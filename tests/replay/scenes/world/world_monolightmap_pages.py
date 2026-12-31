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
# a cool light in front of the dynamic panel: blue is its brightest part, so a one-channel page shows it differently
# from a colour page
LIGHT = glassroom.light_in_front("dynamic", (0.4, 0.6, 1.0), 100.0)
# a format's frames in order, each with the end of its caption; the warm-up is not saved
SHOTS = {
    "warm-up": ": warm-up",
    "plain": "",
    "dlight": ": a light",
    "style": ": style 32 off",
    "lightmap": ": gl_lightmap 1, no box",
    "saturate": ": gl_saturatelighting 1, no box",
    "lightmap_box": ": gl_lightmap 1, the box",
    "saturate_box": ": gl_saturatelighting 1, the box",
}
BOX_SHOTS = {"lightmap_box": "A", "saturate_box": "I"}  # the shots with the box that only one format takes
# the scene's frames in order, as (format, shot)
PLAN = [(fmt, shot) for fmt in FORMATS for shot in SHOTS if BOX_SHOTS.get(shot, fmt) == fmt]


def shot_number(fmt: str, shot: str) -> int:
    """a frame's number, counted over every frame of the scene, warm-ups included"""
    return PLAN.index((fmt, shot)) + 1


def assertions() -> list[DifferPair]:
    """every format but A (its pages are black whatever the light) must change with the dynamic light, with the style,
    with gl_lightmap 1 and with gl_saturatelighting 1; the warm wall panel must look different on L's pages and on
    format 0's"""
    out: list[DifferPair] = []
    for fmt in FORMATS:
        if fmt != "A":
            out.append((shot_number(fmt, "plain"), shot_number(fmt, "dlight"), glassroom.screen_rect("dynamic")))
            out.append((shot_number(fmt, "plain"), shot_number(fmt, "style"), glassroom.screen_rect("switched")))
            out.append((shot_number(fmt, "plain"), shot_number(fmt, "lightmap"), BELOW_CAPTION))
            out.append((shot_number(fmt, "plain"), shot_number(fmt, "saturate"), BELOW_CAPTION))
    out.append((shot_number("0", "plain"), shot_number("L", "plain"), glassroom.screen_rect("wall")))
    return out


@scene("picture", "marked", differ=assertions())
def world_monolightmap_pages(s: Scene) -> None:
    """gen_glass (gen/glassroom.py) with each gl_monolightmap format: 0 (three channels), L (one, read as luminance), I
    (one, read as intensity), A and C (four), the renderer restarted after each change, because the pages take their
    format when the map loads. The opaque panels are lit by a warm light: four of them each with a texture of its own,
    one with a dynamic light in front of it (the dynamic page) and one with light style 32 (its own page); above them
    the lit panes; and the plain box *2 (RF_TRANSLUCENT) in front of the sky window. Each format: a warm-up, then as it
    is, the dynamic light, light style 32 off, gl_lightmap 1 and gl_saturatelighting 1 (the page added to the texture,
    whose alpha an intensity page adds to the face's), each without the box; format A also gl_lightmap 1 with the box,
    and format I gl_saturatelighting 1 with the box. Format A's pages are black (its texels hold the light in alpha
    only, for a blend this renderer does not do), so no pair of its frames is compared: their hashes alone hold them"""
    ents: list[Entity] = []
    for fmt, shot in PLAN:
        lightmap = "1" if shot.startswith("lightmap") else "0"
        if s.cvars.get("gl_lightmap", "0") != lightmap:
            s.cvar("gl_lightmap", lightmap)
        saturate = "1" if shot.startswith("saturate") else "0"
        if s.cvars.get("gl_saturatelighting", "0") != saturate:
            s.cvar("gl_saturatelighting", saturate)
        if shot == "warm-up":
            if fmt != "0":
                s.cvar("gl_monolightmap", fmt)
                s.restart()
            (box,), _ = room(s, glassroom.MAP, models=["*2"], sky=REFLECTION_SKY)
            ents = [{"model": box, "origin": glassroom.point_at(480, 336), "flags": RF_TRANSLUCENT}]
        s.frame(
            VIEW,
            [] if shot in ("lightmap", "saturate") else ents,
            dlights=[LIGHT] if shot == "dlight" else [],
            styles={glassroom.SWITCHED_STYLE: (0.0, 0.0, 0.0)} if shot == "style" else {},
            twod=caption(f"gl_monolightmap {fmt}{SHOTS[shot]}"),
            shot=shot != "warm-up",
        )
