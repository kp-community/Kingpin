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
from scenes.common import EYE, room, scene


@scene(("refuse", "replacement for models/gen/md3bad.mdx rejected"))
def models_md3_refused(s: Scene) -> None:
    """an MD3 replacement with more frames than its original and no .frames file: refused, the original drawn"""
    (m,), _ = room(s, models=["models/gen/md3bad.mdx"])
    for _ in range(2):
        s.frame(EYE, [{"model": m, "origin": (180, 128, 0)}])
