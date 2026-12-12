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

from gen.scene import Entity, Scene
from scenes.common import KPDM1_STREET, caption, map_end, scene


@scene("picture", [2], game="retail")
def retail_props(s: Scene) -> None:
    """props of the original game in kpdm1's street, in both of its model formats: crates and barrels (MDX, the
    barrels in two parts), a hydrant and a car (MD2)"""
    s.begin("kpdm1")
    crate = s.model("models/props/crate/stillCrate48_1.mdx")
    barrels = s.model("models/props/barl1/barrels.mdx")
    tops = s.model("models/props/barl1/tops.mdx")
    hydrant = s.model("models/props/hydrant/tris.md2")
    car = s.model("models/props/car/car_td.md2")
    map_end(s, "st")
    ents: list[Entity] = [
        {"model": crate, "origin": (-180, 1470, 268), "angles": (0, 20, 0)},
        {"model": barrels, "origin": (-170, 1410, 256)},
        {"model": tops, "origin": (-170, 1410, 256)},
        {"model": hydrant, "origin": (-200, 1350, 256)},
        {"model": car, "origin": (-90, 1300, 256)},
    ]
    for _ in range(2):
        s.frame(KPDM1_STREET, ents, twod=caption("crate, barrels, hydrant, car"))
