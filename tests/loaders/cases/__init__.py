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
"""the cases, one file each (cases/GROUP.py, with a cases() function that yields them), and the runner's side: the
expectations a case states, the group list, and the case files' names. A case is one generated file and what a loader
must make of it (tests/README.md, "The loader tests")."""

import importlib
import re
from collections.abc import Mapping
from dataclasses import dataclass, field
from pathlib import Path

from loaders.formats.alias import Alias
from loaders.formats.bsp import Bsp
from loaders.formats.sp2 import Sprite

ERR_DROP = 1  # the engine's levels of an error

# the partition ids the cases cover so far (loader.coverage fails when one has no case); a stage adds its own
DECLARED_PARTS = (
    "BSP-HDR-01",
    "BSP-HDR-02",
    "BSP-HDR-03",
    "BSP-LUMP-01",
    "BSP-LUMP-02",
    "BSP-LUMP-03",
    "BSP-LUMP-05",
    "BSP-LUMP-06",
    "BSP-LUMP-07",
    "BSP-CM-08",
    "BSP-VERT-01",
    "BSP-EDGE-01",
    "BSP-EDGE-02",
    "BSP-SE-01",
    "BSP-SE-02",
    "BSP-LIT-01",
    "BSP-LIT-02",
    "BSP-PLANE-01",
    "BSP-PLANE-02",
    "BSP-TI-01",
    "BSP-TI-02",
    "BSP-TI-03",
    "BSP-TI-04",
    "BSP-FACE-01",
    "BSP-FACE-02",
    "BSP-FACE-03",
    "BSP-FACE-04",
    "BSP-FACE-05",
    "BSP-FACE-06",
    "BSP-LF-01",
    "BSP-VIS-01",
    "BSP-LEAF-01",
    "BSP-LEAF-02",
    "BSP-LEAF-03",
    "BSP-NODE-01",
    "BSP-NODE-02",
    "BSP-NODE-03",
    "BSP-MOD-01",
    "BSP-MOD-02",
    "BSP-CM-01",
    "BSP-CM-02",
    "BSP-CM-03",
    "BSP-CM-04",
    "BSP-CM-05",
    "BSP-CM-06",
    "BSP-CM-07",
    "ENT-01",
    "ENT-02",
    "ENT-03",
    "SKY-01",
    "ALIAS-01",
    "ALIAS-02",
    "ALIAS-03",
    "ALIAS-04",
    "ALIAS-05",
    "ALIAS-06",
    "ALIAS-07",
    "ALIAS-08",
    "ALIAS-09",
    "ALIAS-10",
    "ALIAS-11",
    "ALIAS-12",
    "ALIAS-13",
    "ALIAS-14",
    "MDX-01",
    "MDX-02",
    "MDX-03",
    "MDX-04",
    "SP2-01",
    "SP2-02",
    "SP2-03",
    "PCX-01",
    "PCX-02",
    "PCX-03",
    "PCX-04",
    "PCX-05",
    "TGA-01",
    "TGA-02",
    "TGA-03",
    "TGA-04",
    "TGA-05",
    "TGA-06",
    "WAL-01",
    "WAL-02",
    "IMG-01",
    "IMG-02",
    "IMG-03",
    "IMG-REP",
    "WAV-01",
    "WAV-02",
    "WAV-03",
    "WAV-04",
    "WAV-05",
    "WAV-06",
    "WAV-07",
    "WAV-08",
    "WAV-09",
    "WAV-10",
    "WAV-11",
)


@dataclass(frozen=True)
class Ok:
    """the loader takes the file. fields: the values it must report (a case built from a map or a model names the
    container's own derived values besides, unless derive is False: then only the fields named here are compared)"""

    fields: Mapping[str, str] = field(default_factory=dict)
    derive: bool = True


@dataclass(frozen=True)
class Drop:
    """the loader refuses the file with an error that leaves the load (ERR_DROP) whose text matches msg"""

    msg: str
    level: int = ERR_DROP


@dataclass(frozen=True)
class Refuse:
    """the loader gives nothing back and says why, in a line that matches msg (a name the engine will not look up)"""

    msg: str
    fields: Mapping[str, str] = field(default_factory=dict)  # other values the result must have


Expect = Ok | Drop | Refuse


@dataclass
class Case:
    """one generated file and what the renderer's loader (ref) must do with it. name: format.area.what; part: the id of
    the partition it is a case of (tables of the design); was: what Kingpin 1.21 does with the file ("accept",
    "accept-unsafe", "hang", "n/a", "?"). why: for a file 1.21 accepts and this loader refuses on purpose, the reason.
    open: the id of a known difference the loader is to lose (the case expects 1.21's behaviour until then). known: the
    id of a known difference that is expected as it is today. cvars: renderer variables the case sets while it loads.
    model: the model or sprite the file is made from (its values are what an Ok result must have); leaf: the file's name
    in a folder of its own, for a loader that looks at the name (the folder is then the one the name must contain).
    itype: the image type an image lookup is made with (skin, wall, pic, sky, sprite);
    ask: the extension of the name the loader is given when it is not the file's (a replacement
    with no original); extras: files written beside the
    case's, with the same name and the extension given (a PNG beside the original it may replace)"""

    name: str
    part: str
    doc: str
    data: bytes
    ref: Expect | None
    was: str
    engine: Expect | None = None
    was_engine: str = ""
    bsp: Bsp | None = None
    model: Alias | Sprite | None = None
    leaf: str = ""
    itype: str = ""
    ask: str = ""
    extras: Mapping[str, bytes] = field(default_factory=dict)
    loader: str = "map"
    engine_loader: str = "cmap"
    folder: str = "maps"
    ext: str = "bsp"
    why: str = ""
    open: str = ""
    known: str = ""
    group: str = ""
    cvars: Mapping[str, str] = field(default_factory=dict)

    def expect(self, side: str) -> Expect | None:
        """what the loader of a side ("ref": the renderer's, "engine": the collision map's) must do; None: not run"""
        return self.ref if side == "ref" else self.engine

    def fields(self, side: str, file: str = "") -> dict[str, str]:
        """the values an Ok result of a side must have: the map's derived values, then the ones the case names ({file}
        in a value is the case's file)"""
        want = self.expect(side)
        if not isinstance(want, Ok):
            return {}
        derived = {}
        if self.bsp:
            derived = self.bsp.render_fields(self.cvars) if side == "ref" else self.bsp.cm_fields(self.data)
        elif self.model and side == "ref" and want.derive:
            derived = self.model.render_fields()
        return {**derived, **{k: v.replace("{file}", file) for k, v in want.fields.items()}}


_loaded: dict[str, list[Case]] = {}  # a group is made once (some cases are big)


def groups() -> list[str]:
    """the group names: one for each cases/GROUP.py"""
    return sorted(p.stem for p in Path(__file__).parent.glob("*.py") if p.stem != "__init__")


def load(group: str) -> list[Case]:
    """the cases of a group, each with its group set"""
    if group not in _loaded:
        _loaded[group] = list(importlib.import_module(f"loaders.cases.{group}").cases())
    out = _loaded[group]
    for c in out:
        c.group = group
    return out


def all_cases() -> list[Case]:
    """every case, in group order, with unique names and a reason for each refusal of a file 1.21 accepts"""
    out: list[Case] = []
    for g in groups():
        out += load(g)
    names = [c.name for c in out]
    for n in sorted({n for n in names if names.count(n) > 1}):
        msg = f"two cases are named {n}"
        raise ValueError(msg)
    for c in out:
        if not re.fullmatch(r"[a-z0-9_]+(\.[a-z0-9_]+){2,}", c.name):
            msg = f"{c.name}: a case's name is format.area.what in lower case"
            raise ValueError(msg)
        for side, was in (("ref", c.was), ("engine", c.was_engine or c.was)):
            if was == "accept" and isinstance(c.expect(side), Drop | Refuse) and not (c.why or c.open or c.known):
                msg = f"{c.name}: 1.21 accepts the file and the loader refuses it: say why, or the id of the difference"
                raise ValueError(msg)
    return out


def asked_names(cases: list[Case]) -> dict[str, str]:
    """the name each case's loader is given: its file's, or with the extension the case asks for"""
    names = file_names(cases)
    return {c.name: names[c.name].rsplit(".", 1)[0] + "." + c.ask if c.ask else names[c.name] for c in cases}


def file_names(cases: list[Case]) -> dict[str, str]:
    """the file of each case, in its folder of the game: the folder, c<number>, the extension (or, for a case with a
    leaf, a folder of its own c<number> and the leaf)"""
    return {
        c.name: f"{c.folder}/c{i:04d}/{c.leaf}" if c.leaf else f"{c.folder}/c{i:04d}.{c.ext}"
        for i, c in enumerate(cases)
    }
