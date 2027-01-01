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
from scenes.common import EYE, RF2_SURF_ALPHA, caption, room, scene

MODELS = (128, 256, 544, 448)  # the tiles the four boxes are drawn on; the water in the doorway above them moves


@scene("picture", [2, 4], same=[(2, 4, MODELS)])
def ent_surf_alpha_own_skin(s: Scene) -> None:
    """the two boxes of ent_surf_alpha as two sub-objects, drawn plain and with RF2_SURF_ALPHA. The far box has an
    image of its own (skin = PATH). The near box has the model's alpha skin: alphamix (frame 2) leaves it to the model,
    alphaown (frame 4) names it as a path, so the boxes must look the same in both frames"""
    models, _ = room(s, models=["models/gen/alphamix.mdx", "models/gen/alphaown.mdx"])
    for model in models:
        e: list[Entity] = [{"model": model}, {"model": model, "renderfx2": RF2_SURF_ALPHA}]
        for k, ent in enumerate(e):
            ent["origin"] = (110, 150 - 44 * k, 16)
            ent["angles"] = (0, 25, 0)
        for _ in range(2):
            s.frame(EYE, e, twod=caption("near box alpha skin, far box own image: plain | surf alpha"))
