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

from gen import drawpaths, kindwall_scene
from gen.scene import Scene
from scenes.common import scene

SETTING = "defaults"
PLAN = drawpaths.plan(SETTING)
DIFFER, SAME = drawpaths.assertions(PLAN)
COUNTS, LOGS = drawpaths.proof(SETTING, PLAN)


@scene("picture", "marked", differ=DIFFER, same=SAME, counts=COUNTS, logs=LOGS)
def drawpaths_defaults(s: Scene) -> None:
    """the draw-path map at the defaults (gen_kinds, tests/README.md "The draw-path map"): the world's panels, the board
    (inline model *1) plain, translucent and with RF2_SURF_ALPHA, and the alias models; each drawer's shots change one
    thing at a time (the animation's frame, the time, light style 1, a dynamic light per panel), and each panel must
    change or stay the same as drawpaths.assertions() says"""
    setting = drawpaths.SETTINGS[SETTING]
    kindwall_scene.play(s, PLAN, setting.map, setting.fog)
