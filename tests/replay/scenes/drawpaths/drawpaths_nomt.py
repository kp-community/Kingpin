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

SETTING = "nomt"
PLAN = drawpaths.plan(SETTING)
DIFFER, SAME = drawpaths.assertions(PLAN)
COUNTS, LOGS = drawpaths.proof(SETTING, PLAN)


@scene("picture", "marked", differ=DIFFER, same=SAME, counts=COUNTS, logs=LOGS)
def drawpaths_nomt(s: Scene) -> None:
    """the draw-path map's shots on the single-texture path (gl_ext_multitexture 0, a restart before the map): the
    world's panels, the board plain and translucent; after the world's last shot the same with r_fullbright 1, with
    gl_saturatelighting 1, with gl_showtris 1 and with gl_reflections 0, and after the translucent board's last the
    same with r_alphalightmaps 0, each of which must differ"""
    setting = drawpaths.SETTINGS[SETTING]
    kindwall_scene.play(s, PLAN, setting.map, setting.fog)
