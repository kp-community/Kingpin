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
from scenes.common import EYE, RF2_PASSALPHA, RF2_SURF_ALPHA, caption, room, scene


@scene("picture", [2])
def ent_surf_alpha(s: Scene) -> None:
    """an alpha-skinned model of two boxes, one behind the other (the near box first in the file), turned a little and
    drawn three times. Plain: the reflection shows where the skin is transparent. With RF2_SURF_ALPHA: blended by the
    skin's alpha, and the near box hides the far one where its skin is at least half opaque. With RF2_SURF_ALPHA and
    RF2_PASSALPHA at alpha 0.5: faded, so both boxes show through"""
    (pair,), _ = room(s, models=["models/gen/alphapair.md2"])
    e: list[Entity] = [
        {"model": pair},
        {"model": pair, "renderfx2": RF2_SURF_ALPHA},
        {"model": pair, "renderfx2": RF2_SURF_ALPHA | RF2_PASSALPHA, "alpha": 0.5},
    ]
    for k, ent in enumerate(e):
        ent["origin"] = (110, 172 - 44 * k, 16)
        ent["angles"] = (0, 25, 0)
    for _ in range(2):
        s.frame(EYE, e, twod=caption("plain | surf alpha | surf alpha, faded"))
