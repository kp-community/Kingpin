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

from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2], order=5)
def limits_lists_full(s: Scene) -> None:
    """weather particles at 6000, light flares at 64, lightpaints at 32 (the engine's caps of the Kingpin lists): a
    frame with every light style at 2 (bright), then one with every style at 0 (the room unlit). The lightpaints are
    coloured spots in rows on the floor (painted into its lightmap, so dark in the unlit frame); the flares stand in a
    block in front of the far wall (the renderer does not draw the flare list)"""
    room(s)
    wp = [
        ((40 + (k % 60) * 7, 8 + ((k // 60) % 100) * 2.4, 10 + (k * 37) % 110), 15 + (k % 4) * 16, 0.6)
        for k in range(6000)
    ]
    fl = [((230, 30 + (k % 16) * 13, 60 + (k // 16) * 12), (1, 1, 1), 64.0) for k in range(64)]
    tints = ((1, 0.2, 0.2), (0.2, 1, 0.2), (0.2, 0.2, 1), (1, 1, 0.2))
    # spots on the floor's lightmap samples (16 units apart), 32 units apart in 4 rows of 8, neighbours differing
    lp = [((112 + (k // 8) * 32, 16 + (k % 8) * 32, 4), 12.0, (1.0, *tints[(k + k // 8) % 4])) for k in range(32)]
    for value, text in (
        (2.0, "styles 2, bright: 32 lightpaints, 4 rows of 8 on the floor"),
        (0.0, "styles 0: the room unlit"),
    ):
        styles = dict.fromkeys(range(256), (value, value, value))
        s.frame(EYE, weather=wp, flare_dlights=fl, lightpaints=lp, styles=styles, twod=caption(text))
