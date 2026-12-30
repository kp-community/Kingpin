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

from gen.scene import Scene, View
from scenes.common import BELOW_CAPTION, EYE, caption, room, scene


@scene("picture", [1, 2], differ=[(1, 2, BELOW_CAPTION)])
def state_sky_fog(s: Scene) -> None:
    """SetSky to the second sky between frames, and the fog of SetEnvironmentMap"""
    room(s)
    view: View = {**EYE, "org": (300, 128, 64), "ang": (-40, 0, 0)}
    s.frame(view, twod=caption("sky gen"))
    s.sky("gen2")
    s.x("SetEnvironmentMap 0.004 0.5,0.4,0.3 0.002 0.3,0.3,0.4")
    s.frame(view, twod=caption("sky gen2, with fog"))
