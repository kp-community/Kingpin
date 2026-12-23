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
from gen.tiles import VIEW
from scenes.common import EYE, RF_FULLBRIGHT, caption, room, scene

ICON = 'DrawStretchPic 16 400 64 64 "/pics/gen_icon.tga"'


@scene("picture", "marked")
def world_pages_300(s: Scene) -> None:
    """a map of 9,600 tiles of 30 x 16 luxels on 300 lightmap pages, on the world shader, whose four style textures a
    page has are 1,200 in all: a model (at full light, to show its skin) and a picture registered after the map are
    drawn over it; then the next map (gen_rooms) and the same model and picture. Every texture keeps a name of its
    own: the style textures' names never meet an image's, so neither the model's skin nor the picture is overwritten
    or deleted with the first map's"""
    s.cvar("r_worldshader", "1")
    (box,), _ = room(s, "gen_t3_pages300", models=["models/gen/box.md2"], pics=["/pics/gen_icon.tga"])
    model: Entity = {"model": box, "origin": (100, 0, -20), "angles": (0, 30, 0), "flags": RF_FULLBRIGHT}
    s.frame(VIEW, [model], twod=[*caption("300 pages: the model and the picture over the tiles"), ICON], shot=True)
    (box,), _ = room(s, models=["models/gen/box.md2"], pics=["/pics/gen_icon.tga"])
    model = {"model": box, "origin": (180, 120, 0), "angles": (0, 30, 0), "flags": RF_FULLBRIGHT}
    s.frame(EYE, [model], twod=[*caption("the next map: the same model and picture"), ICON], shot=True)
