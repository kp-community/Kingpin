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

SETTING = "overlay"
PLAN = drawpaths.plan(SETTING)
DIFFER, SAME = drawpaths.assertions(PLAN)
COUNTS, LOGS = drawpaths.proof(SETTING, PLAN)


@scene("picture", "marked", differ=DIFFER, same=SAME, counts=COUNTS, logs=LOGS)
def drawpaths_overlay(s: Scene) -> None:
    """the draw-path map's world shots without the dynamic-light shot, on gen_kinds_ovl, whose overlay adds a relief
    rectangle below the panels (an overlay makes the world draw through the world shader); after the last shot, the
    same with r_overlay_relief 0, which must change the rectangle"""
    setting = drawpaths.SETTINGS[SETTING]
    kindwall_scene.play(s, PLAN, setting.map, setting.fog)
