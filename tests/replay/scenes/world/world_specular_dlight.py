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

from gen import drawpaths, kindwall
from gen.drawpaths import DLIGHT_FRONT, DLIGHT_RADIUS, VIEWS
from gen.scene import Light, Scene, View
from scenes.common import caption, room, scene

WALL = VIEWS["world"]
VIEW: View = {"org": WALL.org, "ang": (0, WALL.yaw, 0)}
SPECULAR = next(p for p in drawpaths.panels() if p.surface == "wall" and p.kind == "specular")
FORWARD, _ = drawpaths.basis(WALL)
# a light in front of the specular panel, as the draw-path map places a panel's: with gl_specular on (the default) the
# face takes no dynamic light, so it stays in its bucket
LIGHT: Light = (
    (
        SPECULAR.centre[0] - DLIGHT_FRONT * FORWARD[0],
        SPECULAR.centre[1] - DLIGHT_FRONT * FORWARD[1],
        SPECULAR.centre[2] - DLIGHT_FRONT * FORWARD[2],
    ),
    (1.0, 0.9, 0.7),
    DLIGHT_RADIUS,
)


@scene(
    "picture",
    [2, 3],
    # with the light, one lit panel it reaches leaves its bucket and is rebuilt into the dynamic page; the specular face
    # stays in its bucket (if it left too, one fewer surface would be batched and one more drawn one at a time)
    counts={2: {"batched": 30, "immediate": 12, "uploads": 0}, 3: {"batched": 29, "immediate": 13, "uploads": 4}},
    same=[(2, 3, drawpaths.region("world", "specular"))],
)
def world_specular_dlight(s: Scene) -> None:
    """the draw-path map's wall (gen_kinds), then the same with a dynamic light in front of its specular panel: the
    face takes no dynamic light, so it is drawn in its bucket in both frames (its lightmap is not rebuilt into the
    dynamic page) and its picture does not change; the lit panels the light reaches are drawn one at a time"""
    room(s, drawpaths.MAP, sky=kindwall.SKY)
    s.frame(VIEW, twod=caption("warm-up"))
    s.frame(VIEW, twod=caption("no light"))
    s.frame(VIEW, dlights=[LIGHT], twod=caption("a light in front of the specular panel"))
