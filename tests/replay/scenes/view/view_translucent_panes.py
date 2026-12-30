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

from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2, 3], differ=[(1, 2, (0, 64, 256, 192)), (1, 3, (64, 128, 288, 192))])
def view_translucent_panes(s: Scene) -> None:
    """the shared wall's translucent panes, seen from room A: the window (right) and left of the doorway a plain pane,
    both lit from the texture's own brightness, and a pane with the map author's baked-light flag (lit from the map's
    own lightmap); no light, a dynamic light by each pane, and light painted on each"""
    room(s, "gen_panes")
    lights = [
        ((236, 40, 72), (1.0, 0.8, 0.2), 90.0),
        ((236, 184, 48), (0.2, 0.8, 1.0), 90.0),
        ((236, 232, 48), (0.3, 1.0, 0.3), 90.0),
    ]
    paint = [((255, y, z), 24.0, (1.0, 1.0, 0.1, 0.1)) for y, z in ((40, 72), (184, 48), (232, 48))]
    s.frame(EYE, twod=caption("window, pane, baked pane: no light"))
    s.frame(EYE, dlights=lights, twod=caption("a dynamic light by each pane"))
    s.frame(EYE, lightpaints=paint, twod=caption("light painted on each pane"))
