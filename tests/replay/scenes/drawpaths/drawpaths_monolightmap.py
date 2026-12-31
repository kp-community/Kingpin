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

SETTING = "monolightmap"
PLAN = drawpaths.plan(SETTING)
DIFFER, SAME = drawpaths.assertions(PLAN)
COUNTS, LOGS = drawpaths.proof(SETTING, PLAN)


@scene("picture", "marked", differ=DIFFER, same=SAME, counts=COUNTS, logs=LOGS)
def drawpaths_monolightmap(s: Scene) -> None:
    """the draw-path map with lightmap pages of one channel (gl_monolightmap L, set before the renderer restarts and
    loads the map, because the pages take their format when the map loads): every drawer's shots, and each lit panel
    must still change with light style 1 and with its dynamic light; after the world's last shot, the same with
    gl_monolightmap A, which must differ"""
    setting = drawpaths.SETTINGS[SETTING]
    kindwall_scene.play(s, PLAN, setting.map, setting.fog)
