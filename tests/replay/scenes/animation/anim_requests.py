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

from gen.scene import AnimRequest, Entity, Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", [2, 4], order=1)
def anim_requests(s: Scene) -> None:
    """the animation layer: ModelAnimDef gives anim.frames' declaration; each frame a two-sample request (the idle pose,
    frame 1, and the walk pose, frame 5, whose top stands 6 units forward, blended 75:25, then 25:75) on
    entity_t.anim = 1, between the two poses drawn as plain entities. The models are turned side on, so the top's
    step shows"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    side: Entity = {"model": am, "angles": (0, 90, 0)}
    walk: Entity = {**side, "origin": (140, 178, 0), "frame": 5}
    idle: Entity = {**side, "origin": (140, 78, 0), "frame": 1}
    for w in (0.75, 0.75, 0.25, 0.25):
        req: AnimRequest = {"samples": [(1.0, 0, 4, 1, w), (5.0, 4, 4, 1, 1 - w)]}
        blend: Entity = {**side, "origin": (140, 128, 0), "frame": 5, "oldframe": 1, "anim": 1}
        text = f"walk | idle {round(100 * w)}% + walk {round(100 * (1 - w))}% | idle"
        s.frame(EYE, [walk, blend, idle], anims=[req], twod=caption(text))
