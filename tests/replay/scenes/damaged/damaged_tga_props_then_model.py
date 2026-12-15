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
from scenes.common import EYE, caption, scene


@scene("picture", [3])
def damaged_tga_props_then_model(s: Scene) -> None:
    """a TGA that ends before its pixels and has a .props (texture scale raw, texture max size 16): the renderer drops,
    and the next image to load, the skin of a model, has neither the raw scale nor the 16 pixel limit (a cube in its own
    skin, scaled by intensity, at its full size)"""
    s.begin("gen_rooms")
    s.drop('RegisterPic "/textures/gen/damaged_props.tga"', "Corrupt tga file")
    cube = s.model("models/gen/cube.md2")
    s.sky("gen")
    s.end()
    e: list[Entity] = [{"model": cube, "origin": (180, 60, 0)}]
    for _ in range(3):
        s.frame(EYE, e, twod=caption("the cube at its full size and brightness"))
