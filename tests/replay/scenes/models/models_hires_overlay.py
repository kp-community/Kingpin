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


@scene("picture", "marked", differ=[(1, 2, (224, 256, 416, 352))])
def models_hires_overlay(s: Scene) -> None:
    """a hires/ model drawn in place of its original with r_hires 1, then the original after r_hires 0 and a video
    restart; each value is set before the library loads, as the renderer reads r_hires when it starts"""
    for hires, text in (
        ("1", "r_hires 1: the hires/ model, a wide flat box"),
        ("0", "r_hires 0: the original, a cube"),
    ):
        s.cvar("r_hires", hires)
        s.restart()
        (m,), _ = room(s, models=["models/gen/hiresok.mdx"])
        s.frame(EYE, [{"model": m, "origin": (180, 128, 0), "angles": (0, 30, 0)}], twod=caption(text), shot=True)
