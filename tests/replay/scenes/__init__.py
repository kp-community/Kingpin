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
"""the scenes, one file each (scenes/GROUP/NAME.py, with one @scene function NAME), and the runner's side: the scene
list, load() and build()."""

import importlib
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path
from typing import Literal

from gen.scene import Scene

Expect = str | tuple[str, str]
Shots = Sequence[int] | Literal["marked"]
Build = Callable[[Scene], None]
Game = Literal["generated", "retail", "effects"]
Api = Literal["ex", "retail"]
# per world frame (counted from 1 after each BeginRegistration), the renderer's frame-trace counters it must show
Counts = Mapping[int, Mapping[str, int]]
TILE = 32  # the side of a shot's hashed tiles, in pixels
# a region of a shot in pixels from the top left: x0, y0, x1, y1 (the whole tiles inside it are compared)
Rect = tuple[int, int, int, int]
# two shots (and a region of them, else the whole frame) whose pictures must be equal
SamePair = tuple[int, int] | tuple[int, int, Rect]
# two shots (and a region, else the whole frame) whose pictures must differ; with a public issue ("#123"), a known
# failure: the pair is still equal, and the scene fails once it is not
DifferPair = tuple[int, int] | tuple[int, int, Rect] | tuple[int, int, Rect | None, str]

RETAIL_DATA = Path(__file__).parent / "retail" / "data.txt"  # the Kingpin 1.21 files the retail scenes read


@dataclass(frozen=True)
class SceneSpec:
    name: str
    group: str
    expect: Expect
    shots: Shots
    caps: int
    game: Game
    api: Api
    refuses: str
    build: Build
    doc: str
    counts: Counts = field(default_factory=dict)
    logs: Sequence[str] = ()
    same: Sequence[SamePair] = ()
    same_as: str = ""  # a scene whose frames this one's must equal
    differ: Sequence[DifferPair] = ()


def same_parts(pair: SamePair) -> tuple[int, int, Rect | None]:
    """a same= pair's shots and region (None: the whole frame)"""
    match pair:
        case (a, b):
            return a, b, None
        case (a, b, rect):
            return a, b, rect
    msg = f"not a same pair: {pair}"
    raise ValueError(msg)


def differ_parts(pair: DifferPair) -> tuple[int, int, Rect | None, str]:
    """a differ= pair's shots, region (None: the whole frame) and issue ("" unless it is a known failure)"""
    match pair:
        case (a, b):
            return a, b, None, ""
        case (a, b, rect):
            return a, b, rect, ""
        case (a, b, rect, issue):
            return a, b, rect, issue
    msg = f"not a differ pair: {pair}"
    raise ValueError(msg)


SCENES: list[SceneSpec] = []  # filled by the @scene decorator


def load() -> list[SceneSpec]:
    """every scene, by group, then by name"""
    root = Path(__file__).parent
    for path in sorted(root.rglob("*.py")):
        rel = path.relative_to(root)
        if "__pycache__" in rel.parts or rel.name == "__init__.py" or rel == Path("common.py"):
            continue
        if rel.parent == Path() or rel.parent.parent != Path():  # not scenes/GROUP/NAME.py
            msg = f"scenes/{rel.as_posix()}: a scene file goes in a group folder, as scenes/GROUP/NAME.py"
            raise ValueError(msg)
        group, name = rel.parts[0], rel.stem
        if not (root / group / "__init__.py").is_file():
            msg = f"scenes/{group} has no __init__.py: every group folder needs one (the licence header)"
            raise ValueError(msg)
        importlib.import_module(f"{__name__}.{group}.{name}")
        if not any(s.group == group and s.name == name for s in SCENES):
            msg = f"scenes/{rel.as_posix()} has no @scene function {name}"
            raise ValueError(msg)
    return sorted(SCENES, key=lambda s: (s.group, s.name))


def retail_data() -> list[tuple[str, str]]:
    """the (file, SHA-256) pairs of retail/data.txt (sha256sum's format: the hash, two spaces, the file)"""
    lines = RETAIL_DATA.read_text().splitlines()
    return [(name, sha256) for sha256, name in (line.split(maxsplit=1) for line in lines)]


def build(spec: SceneSpec) -> Scene:
    data = retail_data() if spec.game == "retail" else []
    s = Scene(spec.name, caps=spec.caps, retail=spec.api == "retail", data=data)
    s.start()
    spec.build(s)
    if spec.counts:
        s.trace()
    return s
