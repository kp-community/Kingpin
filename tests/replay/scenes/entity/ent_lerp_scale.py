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

from gen.scene import Entity, Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [1, 2, 3], order=4)
def ent_lerp_scale(s: Scene) -> None:
    """frame interpolation and entity scale: in each frame the model at frame 0, halfway between frames 0 and 4
    (backlerp 0.5) and at frame 4 (the top 16, 8 and 0 units above the base), at scale -0.5, then 0, then 0.5. The
    renderer draws a model scale + 1 times its size and raised by 24 * scale of those units (Kingpin 1.21): half, the
    same and one and a half times the size, the first lowered by 6 units (its origin is raised by as much, so it stands
    on the floor), the last raised by 18"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    poses = ((0, 0, 0.0), (4, 0, 0.5), (4, 4, 0.0))  # frame, oldframe, backlerp
    for scale in (-0.5, 0.0, 0.5):
        e: list[Entity] = [
            {
                "model": two,
                "origin": (180, 198 - 70 * k, max(0.0, -24 * scale * (scale + 1))),
                "frame": fr,
                "oldframe": old,
                "backlerp": bl,
                "scale": scale,
            }
            for k, (fr, old, bl) in enumerate(poses)
        ]
        s.frame(EYE, e, twod=caption(f"scale {scale:g} (x{scale + 1:g}): frame 0, halfway, frame 4"))
