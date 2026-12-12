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
"""the synthetic scenes: one file per scene, scenes/GROUP/NAME.py, with one @scene function NAME (common.py).

This is the runner's side: the scene list, load() and build(). load() imports every file under the group folders, so a
new scene is a new file; a file it cannot load as a scene is an error, not a scene left out.
"""

import importlib
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Literal

from gen.scene import Scene

Expect = str | tuple[str, str]
Shots = Sequence[int] | Literal["marked"]
Build = Callable[[Scene], None]


@dataclass(frozen=True)
class SceneSpec:
    name: str
    group: str
    expect: Expect
    shots: Shots
    caps: int
    build: Build
    doc: str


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


def build(spec: SceneSpec) -> Scene:
    s = Scene(spec.name, caps=spec.caps)
    s.start()
    spec.build(s)
    return s
