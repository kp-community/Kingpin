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


@scene("picture", [1, 2], differ=[(1, 2, (256, 288, 384, 352))])
def state_register_after_end(s: Scene) -> None:
    """a model registered after EndRegistration and drawn in the next frame"""
    room(s)
    s.frame(EYE, twod=caption("before: no model"))
    two = s.model("models/gen/twobox.mdx")
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], twod=caption("registered after the end: the model"))
