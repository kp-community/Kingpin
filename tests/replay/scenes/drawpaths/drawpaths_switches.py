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

from gen import drawcvars, drawpaths, kindwall_scene
from gen.scene import Scene
from scenes.common import scene

PLAN = drawpaths.switch_plan(drawcvars.switch_rows())
DIFFER, SAME = drawpaths.assertions(PLAN)


@scene("picture", "marked", differ=DIFFER, same=SAME)
def drawpaths_switches(s: Scene) -> None:
    """the draw-path map's bases (the wall, the wall with bloom, the models, the lit models, the wall with a blend
    and a 2D picture), each at the defaults and then with one cvar changed, which must differ from it"""
    kindwall_scene.play(s, PLAN, drawpaths.MAP)
