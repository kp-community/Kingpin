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
"""lightsroom.py: gen_lights, the map of the scene lights' scenes, and what those scenes share. One dim hall (its baked
light is low, so that a scene light is what shows) with a pillar, a fence, a glass pane, a floor patch with a second
light style and a shiny panel; two brush entities (*1 glass, *2 opaque)."""

import math
from collections.abc import Mapping, Sequence
from typing import cast

from gen import formats
from gen.bsp import SURF_ALPHA, SURF_TRANS33, Box, Plate, hall, plate_map
from gen.formats import RGB, Vec
from gen.scene import RLIGHT_SPOT, Colour, Entity, Light, LightRecord, Scene, View
from scenes import Rect
from scenes.common import NO_FOG, caption

MAP = "gen_lights"
SIZE: Vec = (512, 512, 192)  # the hall: x, y from 0 to 512, z from 0 to 192
DIM: RGB = (44, 44, 48)  # every face's baked light
EYE: Vec = (40, 256, 80)
# looking along +x: the pillar ahead, the fence to the left, the glass pane to the right
VIEW: View = {"org": EYE, "ang": (10, 0, 0)}
PILLAR = (240, 240, 272, 272, 128)  # x0, y0, x1, y1 and the height of the pillar in the middle of the hall
PANE_X = 300  # the plane of the fence (y 330..470) and the glass pane (y 40..180), both 96 high
FENCE_Y, GLASS_Y, PANE_TOP = (330, 470), (40, 180), 96
PATCH_OFF: Mapping[int, Colour] = {1: (0.0, 0.0, 0.0)}  # the floor patch's second style, off
PATCH = (330.0, 394.0, 330.0, 394.0)  # the floor patch with a second light style: x0, x1, y0, y1
SHINY_X, SHINY_Y, SHINY_Z = 500, (330, 450), (32, 128)  # the shiny panel, on the plane x = 500 facing -x
SHINY = "lights/shiny"  # its texture: a .props asks for a specular highlight
BOX_HALF: Vec = (24, 32, 32)  # the brush entities' boxes: half their size in x and y, and half their height
LightMember = float | str | Vec  # a light member named by keyword: flags, nearclip, beam, flare, cookie, ...
ARROW = 64  # the cookie picture's side in pixels
STRAIGHT = 0.99  # a spot whose forward is this close to straight up or down takes +x for its up


def _free() -> list[Plate]:
    """what stands in the hall: the pillar's five faces, the fence and the glass pane (faces both ways), the floor
    patch with a second light style and the shiny panel"""
    x0, y0, x1, y1, top = PILLAR
    out = [
        Plate(0, x0, 1, (y0, y1, 0, top), "gen/door"),
        Plate(0, x1, 0, (y0, y1, 0, top), "gen/door"),
        Plate(1, y0, 1, (x0, x1, 0, top), "gen/door"),
        Plate(1, y1, 0, (x0, x1, 0, top), "gen/door"),
        Plate(2, top, 0, (x0, x1, y0, y1), "gen/door"),
    ]
    for side in (0, 1):
        out.append(Plate(0, PANE_X, side, (*FENCE_Y, 0, PANE_TOP), "gen/fence", SURF_ALPHA))
        out.append(Plate(0, PANE_X, side, (*GLASS_Y, 0, PANE_TOP), "gen/glass", SURF_TRANS33))
    return [
        *out,
        Plate(2, 1, 0, PATCH, "gen/floor", styles=(0, 1, 255, 255)),
        Plate(0, SHINY_X, 1, (*SHINY_Y, *SHINY_Z), SHINY),
    ]


def lights_map(*, qbsp: bool = False) -> bytes:
    """gen_lights: the hall in one cluster, its free faces on nodes of their own; inline model *1 is a translucent box,
    *2 an opaque one, both standing on their origins"""
    wall = ("gen/wall", 0)
    surfaces = {"floor": ("gen/floor", 0), "ceil": ("gen/ceil", 0), "x0": wall, "x1": wall, "y0": wall, "y1": wall}
    box_mins, box_maxs = (-BOX_HALF[0], -BOX_HALF[1], 0), (BOX_HALF[0], BOX_HALF[1], 2 * BOX_HALF[2])
    boxes: list[Box] = [(box_mins, box_maxs, [kind] * 6) for kind in (("gen/glass", SURF_TRANS33), ("gen/door", 0))]
    plates = [*hall((0, 0, 0), SIZE, surfaces), *_free()]
    start = (EYE[0], EYE[1], 24)
    return plate_map((0, 0, 0), SIZE, plates, boxes=boxes, light=DIM, start=start, qbsp=qbsp)


EMITTER_MODEL = "models/gen/lights_emit.mdx"
SPEC_MODEL = "models/gen/lights_spec.mdx"


def files() -> dict[str, bytes]:
    """the map's own files by path under the game folder's main: the shiny texture and its .props, a model that emits
    sprites from one of its corners, and a box whose .props asks for a specular highlight"""
    texture = formats.tga(64, 64, formats.checker(64, 64, (200, 200, 205), (150, 150, 160), cell=16))
    skin = formats.tga(64, 64, formats.checker(64, 64, (210, 200, 120), (150, 140, 90), cell=8))
    frames = [[(0, 0, 0)] for _ in range(8)]
    box = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 24))], frames)
    spec_box = formats.AliasMesh.boxes([(0, (-14, -14, 0), (14, 14, 28))], frames)
    return {
        f"textures/{SHINY}.tga": texture,
        f"textures/{SHINY}.tga.props": b"# generated\nspecular = 1\nroughness = 0.25\n",
        "models/gen/lights_emit.tga": skin,
        EMITTER_MODEL: formats.mdx_emitting(box, ["models/gen/lights_emit.tga"], vertex=0),
        "models/gen/lights_spec.tga": skin,
        SPEC_MODEL: formats.mdx(spec_box, ["models/gen/lights_spec.tga"]),
        f"{SPEC_MODEL}.props": b"# generated\nspecular = 1\nroughness = 0.3\n",
    }


# ---- what the scenes share ----


def enter(
    s: Scene, models: Sequence[str] = (), fog: str = NO_FOG, cookies: Sequence[bytes] = (), cookie_flags: int = 0
) -> tuple[list[str], list[str]]:
    """the registration of the scenes: the map, the models, the cookie pictures (ARROW x ARROW RGBA, one each, made
    with cookie_flags: without RIMG_SKIN a picture stays through later registrations, as a 2D picture does), the sky
    and the fog (SetEnvironmentMap's arguments), then one frame that is not saved: a map's first frame draws every face
    one at a time, a level apart in some pixels from the later ones, so no `same` pair may use it. The warm-up is
    frame 1, so the pairs' and counts' frame numbers are one past the numbers in the scenes' docstrings. Returns the
    models' handles and the cookies'"""
    s.begin(MAP)
    handles = [s.model(m) for m in models]
    pictures = [s.image_rgba(f"lights/cookie{k}", ARROW, ARROW, rgba, cookie_flags) for k, rgba in enumerate(cookies)]
    s.sky("gen")
    s.x(f"SetEnvironmentMap {fog}")
    s.end()
    s.frame(VIEW, twod=caption("warm-up"))
    return handles, pictures


def unit(v: Sequence[float]) -> Vec:
    """v at unit length"""
    n = math.sqrt(sum(c * c for c in v))
    return tuple(c / n for c in v)


def point(origin: Vec, colour: Vec, reach: float, **more: LightMember) -> LightRecord:
    """a point light; more: any other member by name (flags, nearclip, beam, flare, ...)"""
    return {"origin": origin, "color": colour, "range": reach, **cast("LightRecord", more)}


def spot(
    origin: Vec, aim: Vec, colour: Vec, reach: float, cone: float | tuple[float, float], **more: LightMember
) -> LightRecord:
    """a spot light at origin shining at the point aim, its up as near the world's as it can be; cone is the full
    angle, or the full angle and the inner one (60 percent of it when alone)"""
    full, inner = cone if isinstance(cone, tuple) else (cone, 0.6 * cone)
    forward = unit([a - o for a, o in zip(aim, origin, strict=True)])
    ref = (1.0, 0.0, 0.0) if abs(forward[2]) > STRAIGHT else (0.0, 0.0, 1.0)
    dot = sum(a * b for a, b in zip(forward, ref, strict=True))
    up = unit([r - dot * a for r, a in zip(ref, forward, strict=True)])
    return {
        "kind": RLIGHT_SPOT,
        "origin": origin,
        "forward": forward,
        "up": up,
        "color": colour,
        "range": reach,
        "cone": full,
        "cone_inner": inner,
        **cast("LightRecord", more),
    }


def view_direction(view: View) -> Vec:
    """the unit vector a view looks along"""
    pitch, yaw, _ = (math.radians(a) for a in view["ang"])
    return (math.cos(pitch) * math.cos(yaw), math.cos(pitch) * math.sin(yaw), -math.sin(pitch))


def screen(view: View, at: Vec) -> tuple[float, float]:
    """where a point is in a 640 x 480 view of 90 degrees across (pixels from the top left)"""
    fwd = view_direction(view)
    yaw = math.radians(view["ang"][1])
    right = (math.sin(yaw), -math.cos(yaw), 0.0)
    up = (
        right[1] * fwd[2] - right[2] * fwd[1],
        right[2] * fwd[0] - right[0] * fwd[2],
        right[0] * fwd[1] - right[1] * fwd[0],
    )
    d = [a - o for a, o in zip(at, view["org"], strict=True)]
    depth = sum(a * b for a, b in zip(d, fwd, strict=True))
    x = sum(a * b for a, b in zip(d, right, strict=True))
    y = sum(a * b for a, b in zip(d, up, strict=True))
    return 320 + 320 * x / depth, 240 - 320 * y / depth


def around(view: View, at: Vec, half: int) -> Rect:
    """the square of 2 x half pixels about where a point is on the screen, kept inside the picture"""
    x, y = screen(view, at)
    x0, y0 = max(0, int(x) - half), max(0, int(y) - half)
    return (x0, y0, min(640, x0 + 2 * half), min(480, y0 + 2 * half))


def hand(view: View) -> Vec:
    """where a flashlight is held: 6 units ahead of the eye, 4 to its right and 6 below"""
    org, fwd = view["org"], view_direction(view)
    yaw = math.radians(view["ang"][1])
    right = (math.sin(yaw), -math.cos(yaw), 0.0)
    return (
        org[0] + 6 * fwd[0] + 4 * right[0],
        org[1] + 6 * fwd[1] + 4 * right[1],
        org[2] + 6 * fwd[2] - 6,
    )


def arrow(tint: RGB = (255, 255, 255)) -> bytes:
    """a cookie picture of ARROW x ARROW pixels, RGBA: an arrow of the colour tint pointing to the top on black, so that
    the light shows as an arrow and a turned light shows it turned"""
    half, neck, end, width = ARROW // 2, ARROW * 7 // 16, ARROW * 7 // 8, ARROW // 12
    out = bytearray()
    for y in range(ARROW):
        for x in range(ARROW):
            head = y < neck and abs(x - half) < y - width
            stem = neck <= y < end and abs(x - half) < width
            out += bytes(tint if head or stem else (0, 0, 0)) + b"\xff"
    return bytes(out)


def show(
    s: Scene,
    text: str,
    lights: Sequence[LightRecord] = (),
    view: View | None = None,
    ents: Sequence[Entity] = (),
    *,
    keys: Sequence[int] = (),
    dlights: Sequence[Light] = (),
    styles: Mapping[int, Colour] | None = None,
    rdflags: int = 0,
    worldmodel: bool = True,
    under: Sequence[str] = (),
) -> None:
    """one shot of the scene: the frame with its caption, sending SetLights inside it when there are lights; under:
    2D calls drawn before the view, for a view that does not draw the whole screen"""
    s.frame(
        view or VIEW,
        ents,
        twod=caption(text),
        shot=True,
        lights=(lights, keys) if lights else None,
        dlights=dlights,
        styles=PATCH_OFF if styles is None else styles,
        rdflags=rdflags,
        worldmodel=worldmodel,
        extra_calls=under,
    )
