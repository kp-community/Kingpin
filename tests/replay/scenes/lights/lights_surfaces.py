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

from gen.lightsroom import PATCH, VIEW, LightMember, around, enter, point, show, spot
from gen.scene import RLIGHT_SHADOWS, Entity, LightRecord, Scene
from scenes.common import BELOW_CAPTION, RF_TRANSLUCENT, scene

WHITE = (1.0, 1.0, 1.0)
FENCE_SPOT = ((120.0, 400.0, 150.0), (500.0, 400.0, 30.0))  # from the eye's side through the fence at y 330..470
GLASS_SPOT = ((120.0, 110.0, 150.0), (500.0, 110.0, 30.0))  # the same through the glass pane at y 40..180
# the glass box, the opaque box, and where the opaque box moves to: all on the eye's side of the pillar
BOXES = ((200.0, 110.0, 0.0), (200.0, 190.0, 0.0), (200.0, 380.0, 0.0))
BOX_LAMP = (100.0, 200.0, 175.0)
ON_PATCH = (362.0, 362.0, 40.0)
AT_PANEL = (430.0, 390.0, 80.0)  # in front of the shiny panel (x = 500, y 330..450)
FOG = "0.004 0,0,0 0 0,0,0"
PATCH_AT = ((PATCH[0] + PATCH[1]) / 2, (PATCH[2] + PATCH[3]) / 2, 1.0)
PANEL = around(VIEW, (500.0, 390.0, 80.0), 48)
BOX_SHADOW = around(VIEW, (230.0, 190.0, 0.0), 48)


def patch_shots(s: Scene) -> None:
    """three shots: a point light on the floor patch with its second style off and on, and with a dynamic light"""
    patch = [point(ON_PATCH, WHITE, 120.0)]
    dynamic = ((362.0, 340.0, 30.0), (0.2, 0.4, 1.0), 120.0)
    show(s, "light style 1 off on the floor patch", patch)
    show(s, "style 1 on, red: the patch differs", patch, styles={1: (1.0, 0.1, 0.1)})
    show(s, "a dynamic light and a scene light on one face", patch, dlights=[dynamic])


def lamp(
    at: tuple[float, float, float],
    aim: tuple[float, float, float],
    cone: tuple[float, float] = (80.0, 50.0),
    **more: LightMember,
) -> LightRecord:
    """a white spot at `at` shining at `aim`"""
    return spot(at, aim, WHITE, 500.0, cone, **more)


@scene(
    "picture",
    "marked",
    same=[(5, 6, BELOW_CAPTION)],
    differ=[
        (2, 3, BELOW_CAPTION),
        (3, 4, BELOW_CAPTION),
        (7, 8, BELOW_CAPTION),
        (7, 9, BOX_SHADOW),
        (11, 12, around(VIEW, PATCH_AT, 48)),
        (15, 16, around(VIEW, PATCH_AT, 48)),
        (18, 19, PANEL),
    ],
)
def lights_surfaces(s: Scene) -> None:
    """gen_lights, what each kind of surface does with a scene light. Shots 1 to 12 draw the world with the page
    programs (r_worldshader 0), 13 to 18 with the style programs (r_worldshader 1). 1: no light. 2: a spot
    through the fence (the wire is lit, the holes let the light through). 3: the same with the shadow flag: the
    wire casts its mesh on the floor and the wall behind, the holes cast nothing. 4: a narrow spot through the
    glass pane with the flag: the pane is lit by its opacity and casts no shadow; nothing opaque stands in the
    cone behind the pane. 5: the same without the flag: the picture of 4. 6: a glass box (lit, casts none) and
    an opaque one (lit, casts a shadow) in a shadowed spot. 7: the opaque box moved (its shadow moves). 8: the
    opaque box drawn translucent (RF_TRANSLUCENT, alpha 0.5): lit times its alpha, and it casts no shadow. 9:
    gl_lightmap 1 with a scene light (the lit faces show the light on the lightmap alone). 10: a point light at
    the floor patch, whose second light style is off. 11: the patch's style 1 on, red. 12: a dynamic light and a
    scene light on one floor face (the face is in the dynamic page). 13 to 16: the spot through the fence with
    shadows, the patch with its style off and on, and the dynamic and scene lights on one face, on the style
    programs. 17: a point light at the shiny panel (a .props asks for a highlight, which only the style programs
    draw). 18: the same with r_lights 0. 19: after a registration with fog (density 0.004, black), a spot light
    in the fog: the light fades into black with distance. Shots 1 to 18 are one past in the frame numbers (frame 1 is
    the warm-up); shot 19 follows a second warm-up (frame 21)"""
    (glass_box, solid_box), _ = enter(s, models=["*1", "*2"])
    show(s, "no light")
    show(s, "spot through the fence: wire lit, holes open", [lamp(*FENCE_SPOT)])
    show(s, "with shadows: the wire casts its mesh", [lamp(*FENCE_SPOT, flags=RLIGHT_SHADOWS)])
    narrow = (40.0, 25.0)
    show(s, "spot through the glass, shadows flag: no shadow", [lamp(*GLASS_SPOT, narrow, flags=RLIGHT_SHADOWS)])
    show(s, "the same without the flag", [lamp(*GLASS_SPOT, narrow)])
    boxes: list[Entity] = [{"model": glass_box, "origin": BOXES[0]}, {"model": solid_box, "origin": BOXES[1]}]
    aimed = lamp(BOX_LAMP, BOXES[1], flags=RLIGHT_SHADOWS)
    show(s, "a glass box (no shadow) and an opaque one (shadow)", [aimed], VIEW, boxes)
    boxes[1] = {"model": solid_box, "origin": BOXES[2]}
    show(s, "the opaque box moved: its shadow moves", [aimed], VIEW, boxes)
    boxes[1] = {"model": solid_box, "origin": BOXES[1], "flags": RF_TRANSLUCENT, "alpha": 0.5}
    show(s, "the opaque box translucent: no shadow", [aimed], VIEW, boxes)
    s.cvar("gl_lightmap", "1")
    show(s, "gl_lightmap 1 with a scene light", [lamp(*FENCE_SPOT)])
    s.cvar("gl_lightmap", "0")
    patch_shots(s)
    s.cvar("r_worldshader", "1")
    show(s, "style programs: the wire's mesh", [lamp(*FENCE_SPOT, flags=RLIGHT_SHADOWS)])
    patch_shots(s)
    panel = [point(AT_PANEL, WHITE, 200.0)]
    show(s, "a point light at the shiny panel: the highlight", panel)
    s.cvar("r_lights", "0")
    show(s, "the same with r_lights 0", panel)
    s.cvar("r_lights", "1")
    s.cvar("r_worldshader", "0")
    enter(s, fog=FOG)
    show(s, "in black fog: the light fades with distance", [lamp((120.0, 256.0, 170.0), (420.0, 256.0, 20.0))])
