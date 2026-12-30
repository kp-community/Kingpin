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
"""common.py: what the scenes share: the @scene decorator, the room, the view, captions, flags."""

import math
from collections.abc import Callable, Sequence

from gen.formats import Vec
from gen.scene import Entity, Scene, View, q, vec
from scenes import SCENES, Api, Build, Counts, DifferPair, Expect, Game, Rect, SamePair, SceneSpec, Shots

RF_MINLIGHT, RF_WEAPONMODEL, RF_FULLBRIGHT, RF_DEPTHHACK, RF_TRANSLUCENT, RF_BEAM, RF_GLOW = 1, 4, 8, 16, 32, 128, 512
RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE, RF_DIMLIGHT = 1024, 2048, 4096, 1 << 16
RF2_MODULUS_FRAME, RF2_SURF_ALPHA, RF2_DIR_LIGHTS, RF2_PASSALPHA, RF2_PASSLIGHT = 4, 512, 1024, 4096, 32768

EYE: View = {"org": (40, 128, 56), "ang": (10, 0, 0)}  # room A, looking at the shared wall (doorway, window, room B)
BELOW_CAPTION: Rect = (0, 32, 640, 480)  # the whole frame but the tile row the caption is in
# seen from EYE, +y is to the left: a row of entities reads left to right as y falls


def scene(
    expect: Expect,
    shots: Shots = (),
    caps: int = 1,
    *,
    game: Game = "generated",
    api: Api = "ex",
    refuses: str = "",
    counts: Counts | None = None,
    logs: Sequence[str] = (),
    same: Sequence[SamePair] = (),
    same_as: str = "",
    differ: Sequence[DifferPair] = (),
) -> Callable[[Build], Build]:
    """shots: world frame numbers (counted from 1 after each BeginRegistration), or "marked": the frames the scene marks
    (shot=True), counted over every EndFrame (kpreplay --count-all). The scene's group is the folder its file is in, and
    its name is the file's. game: the data the scene draws (generated, or the Kingpin 1.21 data); api: the entry point
    the engine connects through (GetRefAPIEx, or GetRefAPI as the original engine); refuses: the refusal a picture scene
    expects, as its log says it (a picture scene whose log has a refusal it does not name fails). counts: per world
    frame, the frame-trace counters the renderer must show (run.py's COUNTERS names them); logs: lines the renderer's
    log must hold, in this order; same: pairs of shots whose pictures must be equal, in the whole frame or in a region
    (x0, y0, x1, y1 in pixels from the top left); differ: pairs of shots whose pictures must differ in the whole frame
    or in a region, or, with a public issue number as a fourth item, pairs known to be equal until that issue is
    fixed; same_as: another picture scene, played before this one (by group, then name), whose frames this one's must
    equal, size and picture (a play or bless whose frames differ from it fails)"""

    def wrap(fn: Build) -> Build:
        match fn.__module__.split("."):
            case ["scenes", group, name]:
                pass
            case _:
                msg = f"scene {fn.__name__} is in {fn.__module__}: a scene's file is scenes/GROUP/NAME.py"
                raise ValueError(msg)
        if fn.__name__ != name:
            msg = f"scene {fn.__name__} is in {name}.py: a scene's file is named after it"
            raise ValueError(msg)
        if any(s.name == name for s in SCENES):
            msg = f"scenes/{group}/{name}.py: there is already a scene named {name}, and scene names are unique"
            raise ValueError(msg)
        marked = shots if isinstance(shots, str) else list(shots)
        doc = (fn.__doc__ or "").strip()
        SCENES.append(
            SceneSpec(
                name,
                group,
                expect,
                marked,
                caps,
                game,
                api,
                refuses,
                fn,
                doc,
                counts or {},
                logs,
                same,
                same_as,
                differ,
            )
        )
        return fn

    return wrap


def room(
    s: Scene, mapname: str = "gen_rooms", models: Sequence[str] = (), pics: Sequence[str] = (), sky: str = "gen"
) -> tuple[list[str], list[str]]:
    s.begin(mapname)
    h = [s.model(m) for m in models]
    p = [s.pic(n) for n in pics]
    s.sky(sky)
    s.end()
    return h, p


def fov_y(fov_x: float) -> float:
    """the vertical field of view of a 640x480 view"""
    return math.degrees(2 * math.atan(math.tan(math.radians(fov_x) / 2) * 480 / 640))


def chars(x: int, y: int, text: str, call: str = "DrawChar") -> list[str]:
    """a line of text, one character call each (8 pixels apart; spaces are not drawn)"""
    return [f"{call} {x + 8 * k} {y} {ord(c)}" for k, c in enumerate(text) if c != " "]


Rgba = tuple[float, float, float, float]
Vert2D = tuple[float, float, float, float, Rgba]  # a Draw2DQuads vertex: x, y, s, t, colour
WHITE: Rgba = (1, 1, 1, 1)
R2D_ADDITIVE = 1
R2D_REPEAT = 2


def rect(
    x: float,
    y: float,
    w: float,
    h: float,
    colours: Sequence[Rgba] = (WHITE,),
    *,
    st: tuple[float, float, float, float] = (0, 0, 1, 1),
) -> list[Vert2D]:
    """a quad's four vertices clockwise from the top left: colours is one colour or one for each corner in that order,
    st the picture's s, t at the top left and at the bottom right"""
    c = list(colours) * 4 if len(colours) == 1 else list(colours)
    s0, t0, s1, t1 = st
    at = ((x, y, s0, t0), (x + w, y, s1, t0), (x + w, y + h, s1, t1), (x, y + h, s0, t1))
    return [(*p, k) for p, k in zip(at, c, strict=True)]


def quads(name: str | None, verts: Sequence[Vert2D], flags: int = 0) -> list[str]:
    """a Draw2DQuads call: its q2d vertex lines, then the call (name None: the colours alone)"""
    lines = [f"q2d {k} {vec((x, y))} {vec((s, t))} {vec(c)}" for k, (x, y, s, t, c) in enumerate(verts)]
    return [*lines, f"Draw2DQuads {q(name) if name else 'null'} {len(verts) // 4} {flags}"]


def caption(text: str, *, bottom: bool = False) -> list[str]:
    """what to look for in the picture: the console font's characters centred on a dark band at the top of the screen
    (or at the bottom, for the 2D scenes), drawn after the view"""
    y = 466 if bottom else 2
    return [f"DrawFillRGBAlpha 0 {y - 2} 640 12 0 0 0 0.6", *chars((640 - 8 * len(text)) // 2, y, text)]


def view_weapon(model: str) -> Entity:
    """the model held as the view weapon is (weapon model, depth hack, minimum light), in front of EYE"""
    return {
        "model": model,
        "origin": (EYE["org"][0] + 30, 120, 40),
        "angles": (0, 200, 0),
        "flags": RF_WEAPONMODEL | RF_DEPTHHACK | RF_MINLIGHT,
    }


def grid(
    model: str, n: int, *, x0: int = 120, y0: int = 24, step: int = 14, cols: int = 16, z: int = 0, scale: float = 0.0
) -> list[Entity]:
    return [
        {
            "model": model,
            "origin": (x0 + (k // cols) * step, y0 + (k % cols) * step, z),
            "angles": (0, (k * 23) % 360, 0),
            "frame": k % 4,
            "scale": scale,
        }
        for k in range(n)
    ]


# ---- the Kingpin 1.21 data (the retail scenes) ----

KPDM1_STREET: View = {"org": (-328, 1384, 302), "ang": (5, 0, 0)}  # kpdm1's player start: the street, looking east


def map_end(s: Scene, sky: str, fog: str = "0 0,0,0 0 0,0,0") -> None:
    """the end of a map's registration as the engine does it: the sky, the fog (SetEnvironmentMap's arguments; by
    default none) and EndRegistration"""
    s.sky(sky)
    s.x(f"SetEnvironmentMap {fog}")
    s.end()


def actor(s: Scene, who: str, skins: Sequence[str] = ("001",)) -> list[str]:
    """the head, body and legs of models/actors/WHO, each with its skins and their two pain skins registered as the
    engine does (RegisterModelSkin SKIN, SKINp1, SKINp2 for each: skin set k is skins 3k, 3k + 1, 3k + 2 of the part)"""
    parts = []
    for part in ("head", "body", "legs"):
        h = s.model(f"models/actors/{who}/{part}.mdx")
        for skin in skins:
            for name in (skin, f"{skin}p1", f"{skin}p2"):
                s.model_skin(h, name)
        parts.append(h)
    return parts


def person(parts: Sequence[str], origin: Vec, *, yaw: float = 180, more: Entity | None = None) -> list[Entity]:
    """one entity per part, as the engine sends a character: the same place and fields (more), has_parts set"""
    return [{"model": h, "origin": origin, "angles": (0, yaw, 0), "has_parts": 1, **(more or {})} for h in parts]
