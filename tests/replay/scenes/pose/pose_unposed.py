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
from scenes.pose.pose_refused import CAPTION, CONTROL, POSES, entities


@scene("picture", [2], same_as="pose_refused")
def pose_unposed(s: Scene) -> None:
    """the models of pose_refused with no poses but the control's: the picture pose_refused must give (run.py checks
    that the two hash files' frames are the same)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    for _ in range(2):
        s.frame(EYE, entities(two, refused=False), poses=([POSES[CONTROL]], [(0, 0)]), twod=caption(CAPTION))
