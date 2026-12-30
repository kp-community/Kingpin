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


from gen.scene import Entity, Scene, View
from scenes.common import caption, room, scene

FENCES: View = {"org": (120, 176, 48), "ang": (0, 0, 0)}  # room A, facing the fence door and the shared wall's fences
DOOR = (352, 320, 544, 384)  # the door's lower part
WALL_FENCE = (128, 192, 224, 256)  # the wall's last fence, above the band the water moves in


@scene(
    "picture",
    [1, 2, 3],
    same=[(1, 3, DOOR), (1, 2, WALL_FENCE)],
    differ=[(1, 2, DOOR), (2, 3, DOOR), (2, 3, WALL_FENCE), (1, 3, WALL_FENCE)],
)
def view_fences_animated(s: Scene) -> None:
    """gen_fenceanim: the door (inline model *1) and the last fence of the shared wall have a transparent border, so
    they are drawn with the translucent faces. Their texture is an animation of two pictures: grey wire, then red wire.
    The door's picture follows its entity's frame (0, 1, 2); the wall fence's follows the world's frame, twice the
    time in seconds (2, 2, 3). Shot 1: both grey; shot 2: the door red; shot 3: the wall's fence red"""
    (door,), _ = room(s, "gen_fenceanim", models=["*1"])
    for frame, dt, text in (
        (0, 0.1, "fence door frame 0, world frame 2: both grey"),
        (1, 0.1, "fence door frame 1: red; the wall's fence grey"),
        (2, 0.4, "fence door frame 2: grey; world frame 3: the wall's fence red"),
    ):
        ents: list[Entity] = [{"model": door, "frame": frame}]
        s.frame(FENCES, ents, dt=dt, twod=caption(text))
