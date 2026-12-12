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


@scene("picture", "marked", order=2)
def state_vid_restart(s: Scene) -> None:
    """a video restart in the middle: Shutdown, the library loaded again, Init, the map registered again"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], twod=caption("before the video restart"), shot=True)
    s.restart()
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], twod=caption("after it: the same picture"), shot=True)
