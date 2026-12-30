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

from gen.scene import Colour, Light, Scene, View
from scenes.common import caption, room, scene

# room A, looking at its north wall (y = 256), the overlay piece with a lightmap file of its own
VIEW: View = {"org": (128, 120, 64), "ang": (0, 90, 0)}
# the lights' x positions along the wall; they stand 30 units in front of it
LIGHT_X = (32, 80, 128, 176, 224)
COLOURS: tuple[Colour, ...] = ((1, 0.2, 0.2), (1, 0.8, 0.2), (0.2, 1, 0.2), (0.2, 0.6, 1), (0.8, 0.2, 1))
NO_LIGHTS_CAPTION = "north wall: its own lightmap"


def _lights(count: int) -> list[Light]:
    return [((x, 226, 64), c, 80.0) for x, c in zip(LIGHT_X[:count], COLOURS[:count], strict=True)]


@scene("picture", "marked", same=[(1, 4)])
def overlay_lightmap_dlights(s: Scene) -> None:
    """gen_ovl_lm's north wall, an overlay piece with a lightmap file of its own, under dynamic lights: none, five,
    four, none. Five is one more than the world shader takes, so the wall's lightmap is built on the CPU. The last frame
    must equal the first"""
    room(s, "gen_ovl_lm")
    s.frame(VIEW, twod=caption(NO_LIGHTS_CAPTION), shot=True)
    # dt 0: the frames differ only in their lights
    s.frame(VIEW, dlights=_lights(5), dt=0.0, twod=caption("five lights: added to the wall's own light"), shot=True)
    s.frame(VIEW, dlights=_lights(4), dt=0.0, twod=caption("four lights: drawn by the world shader"), shot=True)
    s.frame(VIEW, dt=0.0, twod=caption(NO_LIGHTS_CAPTION), shot=True)
