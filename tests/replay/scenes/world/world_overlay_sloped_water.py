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

from gen import ovlslope
from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, fov_y, room, scene

VIEW_A: View = {"org": ovlslope.EYE_A, "ang": (18, 12, 0), "fov_x": 70, "fov_y": fov_y(70)}
VIEW_B: View = {"org": ovlslope.EYE_B, "ang": (21, 156, 0), "fov_x": 60, "fov_y": fov_y(60)}


@scene("picture", "marked", logs=[f"map overlay: maps/{ovlslope.MAP}.overlay.glb: 3 pieces, 1206 surfaces"])
def world_overlay_sloped_water(s: Scene) -> None:
    """a translucent slab under sloped overlay water whose triangles get slightly different planes (gen/ovlslope.py).
    Blended overlay surfaces within 1/64 unit of one plane are one layer, so the whole slab shows under the water, with
    no line across it where triangles meet. 1 sheet A, four triangles, one corner raised 1/256 unit; the upper layer
    1/8 unit over the sheet's right corner is drawn over the water. 2 sheet B, 1,200 small triangles, one corner raised
    1/512 unit: it is one layer, though its largest triangle's plane is more than 1/64 unit off its far end"""
    (slab,), _ = room(s, ovlslope.MAP, models=["*1"])
    under_a: list[Entity] = [{"model": slab, "origin": ovlslope.SLAB_A, "flags": RF_TRANSLUCENT}]
    s.frame(VIEW_A, under_a, twod=caption("a slab under sloped water, a thin layer over the water"), shot=True)
    under_b: list[Entity] = [{"model": slab, "origin": ovlslope.SLAB_B, "flags": RF_TRANSLUCENT}]
    s.frame(VIEW_B, under_b, twod=caption("a slab under a sheet of small triangles"), shot=True)
