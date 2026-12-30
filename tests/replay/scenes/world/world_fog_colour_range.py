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

from gen.scene import Light, Scene
from scenes.common import EYE, caption, room, scene

TEXT = "fog colour 1.6, -0.4, 0.5 or 1, 0, 0.5"
LIGHT: Light = ((140, 128, 16), (0.4, 1.0, 0.4), 100.0)  # green, on the floor of room A in front of the view


@scene(
    "picture",
    [2, 3, 4, 5, 6],
    logs=["R_SetMapEnvironment: fog density -0.004 is negative or not finite: the level is drawn without fog"],
    same=[(2, 3), (4, 5)],
)
def world_fog_colour_range(s: Scene) -> None:
    """the map's fog with a colour past 1 and below 0 is drawn with the colour clamped to 0..1, as GL clamps it: on
    gen_dry (nothing in view moves with the time), pink fog of density 0.004. Frame 1 is not kept: a map's first frame
    draws every face one at a time, a level apart in some pixels from the later frames. Frame 2: the colour 1.6, -0.4,
    0.5; frame 3: 1, 0, 0.5, the same picture. Frames 4 and 5: the same with the world shader (r_worldshader 1) and a
    green light on the floor, which the shader draws. Frame 6: a density of -0.004, which the renderer refuses with one
    line in its log: the level is drawn without fog"""
    room(s, "gen_dry")
    s.frame(EYE)
    for shader, lights in (("0", []), ("1", [LIGHT])):
        s.cvar("r_worldshader", shader)
        for colour in ("1.6,-0.4,0.5", "1,0,0.5"):
            s.x(f"SetEnvironmentMap 0.004 {colour} 0 0,0,0")
            s.frame(EYE, dlights=lights, twod=caption(f"{TEXT}; world shader {shader}"))
    s.x("SetEnvironmentMap -0.004 0.5,0.4,0.3 0 0,0,0")
    s.frame(EYE, dlights=[LIGHT], twod=caption("fog density -0.004: refused, no fog; world shader"))
