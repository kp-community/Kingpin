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
"""common.py: what the scenes share: the @scene decorator and the scene list, the room, the view, captions, flags.

Expectations:
  picture            the saved frames (SHOTS, world frame numbers) are compared with the scene's hash file
  survive            the scene plays to the end with exit 0; the picture is not compared
  refuse TEXT        TEXT appears in the renderer's console output (a documented refusal) and the scene goes on
  drop TEXT          the renderer stops a call with ERR_DROP whose text holds TEXT (recorded, so the host follows it)

The maps, models and pictures are the generated ones (gen/content.py).
"""

import math
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from typing import Literal

from gen.scene import Entity, Scene, View

RF_MINLIGHT, RF_WEAPONMODEL, RF_FULLBRIGHT, RF_DEPTHHACK, RF_TRANSLUCENT, RF_BEAM, RF_GLOW = 1, 4, 8, 16, 32, 128, 512
RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE = 1024, 2048, 4096
RF2_DIR_LIGHTS = 1024

EYE: View = {"org": (40, 128, 56), "ang": (10, 0, 0)}  # room A, looking at the shared wall (doorway, window, room B)
# seen from EYE, +y is to the left: a row of entities reads left to right as y falls

Expect = str | tuple[str, str]
Shots = Sequence[int] | Literal["marked"]
Build = Callable[[Scene], None]


@dataclass(frozen=True)
class SceneSpec:
    name: str
    group: str
    order: int
    expect: Expect
    shots: Shots
    caps: int
    build: Build
    doc: str


SCENES: list[SceneSpec] = []


def scene(expect: Expect, shots: Shots = (), caps: int = 1, *, order: int) -> Callable[[Build], Build]:
    """shots: world frame numbers (counted from 1 after each BeginRegistration), or "marked": the frames
    the scene marks (shot=True), counted over every EndFrame (kpreplay --count-all). The scene's group is the folder
    its file is in; order is its place in the group"""

    def wrap(fn: Build) -> Build:
        *_, group, name = fn.__module__.split(".")
        if fn.__name__ != name:
            msg = f"scene {fn.__name__} is in {name}.py: a scene's file is named after it"
            raise ValueError(msg)
        marked = shots if isinstance(shots, str) else list(shots)
        SCENES.append(SceneSpec(fn.__name__, group, order, expect, marked, caps, fn, (fn.__doc__ or "").strip()))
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


def caption(text: str, *, bottom: bool = False) -> list[str]:
    """what to look for in the picture: the console font's characters centred on a dark band at the top of the screen
    (or at the bottom, for the 2D scenes), drawn after the view"""
    y = 466 if bottom else 2
    x0 = (640 - 8 * len(text)) // 2
    chars = [f"DrawChar {x0 + 8 * k} {y} {ord(c)}" for k, c in enumerate(text) if c != " "]
    return [f"DrawFillRGBAlpha 0 {y - 2} 640 12 0 0 0 0.6", *chars]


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


def build(spec: SceneSpec) -> Scene:
    s = Scene(spec.name, caps=spec.caps)
    s.start()
    spec.build(s)
    return s
