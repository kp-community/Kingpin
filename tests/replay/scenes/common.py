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
"""common.py: what the scenes share: the @scene decorator, the room, the view, captions, flags.

Expectations:
  picture            the saved frames (SHOTS, world frame numbers) are compared with the scene's hash file
  survive            the scene plays to the end with exit 0; the picture is not compared
  refuse TEXT        TEXT appears in the renderer's console output (a documented refusal) and the scene goes on
  drop TEXT          the renderer stops a call with ERR_DROP whose text holds TEXT (recorded, so the host follows it)

The maps, models and pictures are the generated ones (gen/content.py), or for a scene with game="retail" the
Kingpin 1.21 data, which the scene names: its recording lists the files of that data (retail/data.txt), and it is
played only on them (run.py play --retail-game). A scene with api="retail" stands for the original engine: it
connects through GetRefAPI, with no extension.
"""

import math
from collections.abc import Callable, Sequence

from gen.formats import Vec
from gen.scene import Entity, Scene, View
from scenes import SCENES, Api, Build, Expect, Game, SceneSpec, Shots

RF_MINLIGHT, RF_WEAPONMODEL, RF_FULLBRIGHT, RF_DEPTHHACK, RF_TRANSLUCENT, RF_BEAM, RF_GLOW = 1, 4, 8, 16, 32, 128, 512
RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE = 1024, 2048, 4096
RF2_DIR_LIGHTS = 1024

EYE: View = {"org": (40, 128, 56), "ang": (10, 0, 0)}  # room A, looking at the shared wall (doorway, window, room B)
# seen from EYE, +y is to the left: a row of entities reads left to right as y falls


def scene(
    expect: Expect, shots: Shots = (), caps: int = 1, *, game: Game = "generated", api: Api = "ex"
) -> Callable[[Build], Build]:
    """shots: world frame numbers (counted from 1 after each BeginRegistration), or "marked": the frames
    the scene marks (shot=True), counted over every EndFrame (kpreplay --count-all). The scene's group is the folder
    its file is in, and its name is the file's. game: the data the scene draws (generated, or the Kingpin 1.21 data);
    api: the entry point the engine connects through (GetRefAPIEx, or GetRefAPI as the original engine)"""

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
        SCENES.append(SceneSpec(name, group, expect, marked, caps, game, api, fn, (fn.__doc__ or "").strip()))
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


def caption(text: str, *, bottom: bool = False) -> list[str]:
    """what to look for in the picture: the console font's characters centred on a dark band at the top of the screen
    (or at the bottom, for the 2D scenes), drawn after the view"""
    y = 466 if bottom else 2
    return [f"DrawFillRGBAlpha 0 {y - 2} 640 12 0 0 0 0.6", *chars((640 - 8 * len(text)) // 2, y, text)]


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


def map_end(s: Scene, sky: str) -> None:
    """the end of a map's registration as the engine does it: the sky, the fog (none) and EndRegistration"""
    s.sky(sky)
    s.x("SetEnvironmentMap 0 0,0,0 0 0,0,0")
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
