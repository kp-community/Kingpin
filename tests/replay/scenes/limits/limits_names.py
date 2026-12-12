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

from gen.content import LONG_MODEL, LONG_PIC
from gen.scene import Entity, Scene, q
from scenes.common import EYE, caption, room, scene


@scene("picture", [2])
def limits_names(s: Scene) -> None:
    """model and picture names of 63 characters, in mixed case, with backslashes, and without an extension"""
    models = [LONG_MODEL, "Models/Gen/Box.MD2", "models\\gen\\twobox.mdx"]
    pics = ["/" + LONG_PIC, "/PICS/GEN_PANEL.TGA", "\\pics\\gen_icon.tga"]
    handles, _ = room(s, models=models, pics=pics)
    missing = s.missing_model("models/gen/box")
    ents: list[Entity] = [{"model": h, "origin": (180, 180 - 50 * k, 0)} for k, h in enumerate([*handles, missing])]
    twod = [f"DrawPic {200 + 80 * k} 400 {q(p)}" for k, p in enumerate([*pics, "/pics/gen_panel"])]
    for _ in range(2):
        s.frame(
            EYE, ents, twod=[*twod, *caption("63 chars, mixed case, backslashes | no extension: null marker, no pic")]
        )
