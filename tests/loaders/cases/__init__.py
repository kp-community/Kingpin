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
from loaders.formats.common import block_checksum
from loaders.formats.sp2 import Sprite

ERR_FATAL, ERR_DROP = 0, 1  # the engine's levels of an error

# a key of Case.files that starts with this is in the folder of the case's own file (whose name has the case's number)
BESIDE = "{dir}/"

# the partition ids of the formats' tables (loader.coverage fails when one has no case)
DECLARED_PARTS = (
    "BSP-HDR-01",
    "BSP-HDR-02",
    "BSP-HDR-03",
    "BSP-LUMP-01",
    "BSP-LUMP-02",
    "BSP-LUMP-03",
    "BSP-LUMP-04",
    "BSP-LUMP-05",
    "BSP-LUMP-06",
    "BSP-LUMP-07",
    "BSP-BSPX-01",
    "BSP-BSPX-02",
    "BSP-CM-08",
    "BSP-CM-09",
    "BSP-CM-10",
    "BSP-CM-11",
    "BSP-OVL-01",
    "BSP-DRAW-01",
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
    "BSP-NODE-04",
    "BSP-WARP-01",
    "BSP-WARP-02",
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
    "PROPS-01",
    "PROPS-02",
    "PROPS-03",
    "PROPS-04",
    "PROPS-05",
    "PROPS-06",
    "PROPS-08",
    "PROPS-09",
    "PROPS-10",
    "PROPS-11",
    "PROPS-12",
    "PROPS-13",
    "PROPS-14",
    "PROPS-15",
    "PROPS-16",
    "PROPS-17",
    "PROPS-18",
    "PROPS-19",
    "PROPS-20",
    "PROPS-21",
    "PROPS-22",
    "PROPS-23",
    "PROPS-24",
    "PROPS-25",
    "PROPS-26",
    "PROPS-27",
    "PROPS-28",
    "PROPS-29",
    "PROPS-30",
    "PROPS-32",
    "PROPS-33",
    "PROPS-34",
    "PROPS-35",
    "PROPS-36",
    "PROPS-37",
    "PROPS-38",
    "PROPS-39",
    "PROPS-40",
    "PROPS-41",
    "FRAMES-01",
    "FRAMES-02",
    "FRAMES-03",
    "FRAMES-04",
    "FRAMES-05",
    "FRAMES-06",
    "FRAMES-07",
    "FRAMES-08",
    "FRAMES-09",
    "FRAMES-10",
    "FRAMES-11",
    "FRAMES-12",
    "FRAMES-13",
    "FRAMES-14",
    "FRAMES-15",
    "FRAMES-16",
    "FRAMES-17",
    "FRAMES-18",
    "FRAMES-19",
    "FRAMES-20",
    "FRAMES-21",
    "FRAMES-22",
    "FRAMES-23",
    "FRAMES-24",
    "FRAMES-25",
    "FRAMES-26",
    "FRAMES-27",
    "FRAMES-28",
    "EJECT-01",
    "EJECT-02",
    "EJECT-03",
    "EJECT-04",
    "EJECT-05",
    "EJECT-06",
    "EJECT-07",
    "EJECT-08",
    "EJECT-09",
    "EJECT-10",
    "EJECT-11",
    "EJECT-12",
    "EJECT-13",
    "EJECT-14",
    "EJECT-15",
    "EJECT-16",
    "EJECT-17",
    "EJECT-18",
    "EJECT-19",
    "EJECT-20",
    "EJECT-21",
    "EJECT-23",
    "SSET-01",
    "SSET-02",
    "SSET-03",
    "SSET-04",
    "SSET-05",
    "SSET-06",
    "SSET-07",
    "SSET-08",
    "SSET-09",
    "SSET-10",
    "SSET-11",
    "SSET-12",
    "SSET-13",
    "SSET-14",
    "SSET-15",
    "SSET-16",
    "SSET-17",
    "SSET-18",
    "SSET-19",
    "SSET-20",
    "SSET-23",
    "GLTF-C27",
    "GLTF-C47",
    "GLTF-C51",
    "GLTF-C02",
    "GLTF-C03",
    "GLTF-C04",
    "GLTF-C05",
    "GLTF-C06",
    "GLTF-C07",
    "GLTF-C08",
    "GLTF-C10",
    "GLTF-C11",
    "GLTF-C12",
    "GLTF-C13",
    "GLTF-C14",
    "GLTF-C15",
    "GLTF-C16",
    "GLTF-C17",
    "GLTF-C18",
    "GLTF-C20",
    "GLTF-C21",
    "GLTF-C22",
    "GLTF-C23",
    "GLTF-C24",
    "GLTF-C25",
    "GLTF-C28",
    "GLTF-C29",
    "GLTF-C30",
    "GLTF-C31",
    "GLTF-C32",
    "GLTF-C33",
    "GLTF-C34",
    "GLTF-C35",
    "GLTF-C36",
    "GLTF-C37",
    "GLTF-C38",
    "GLTF-C39",
    "GLTF-C40",
    "GLTF-C41",
    "GLTF-C42",
    "GLTF-C43",
    "GLTF-C44",
    "GLTF-C45",
    "GLTF-C46",
    "GLTF-C48",
    "GLTF-C49",
    "GLTF-C50",
    "GLTF-K01",
    "GLTF-K02",
    "GLTF-K03",
    "GLTF-K04",
    "GLTF-K05",
    "GLTF-K06",
    "GLTF-K07",
    "GLTF-K08",
    "GLTF-K09",
    "GLTF-K10",
    "GLTF-K11",
    "GLTF-K12",
    "GLTF-K13",
    "GLTF-K14",
    "GLTF-K15",
    "GLTF-K16",
    "GLTF-K18",
    "GLTF-K19",
    "GLTF-K20",
    "GLTF-K21",
    "GLTF-K22",
    "GLTF-K23",
    "GLTF-K24",
    "GLTF-K25",
    "GLTF-K26",
    "GLTF-K27",
    "GLTF-K28",
    "GLTF-K29",
    "GLTF-K30",
    "GLTF-K31",
    "GLTF-K32",
    "GLTF-K33",
    "GLTF-K34",
    "GLTF-K36",
    "GLTF-S01",
    "GLTF-S02",
    "GLTF-S03",
    "GLTF-S04",
    "GLTF-S05",
    "GLTF-S06",
    "GLTF-S07",
    "GLTF-S08",
    "GLTF-S09",
    "GLTF-S11",
    "GLTF-S12",
    "GLTF-S13",
    "GLTF-S14",
    "GLTF-S16",
    "GLTF-S17",
    "GLTF-S19",
    "GLTF-S20",
    "GLTF-S21",
    "GLTF-S22",
    "GLTF-S23",
    "GLTF-S25",
    "GLTF-S26",
    "GLTF-S27",
    "GLTF-S28",
    "GLTF-S29",
    "GLTF-S31",
    "GLTF-S33",
    "GLTF-S34",
    "GLTF-S35",
    "GLTF-S36",
    "GLTF-S37",
    "GLTF-S38",
    "GLTF-S40",
    "PAK-01",
    "PAK-02",
    "PAK-03",
    "PAK-04",
    "PAK-05",
    "NAME-01",
    "NAME-02",
    "NAME-03",
    "CFG-01",
    "CFG-02",
    "CFG-03",
    "CFG-04",
    "CFG-05",
    "CFG-06",
    "VFS-01",
    "VFS-02",
    "SRC-01",
    "SRC-02",
    "SRC-03",
    "SRC-04",
    "SRC-05",
    "SRC-06",
    "SRC-07",
    "SRC-08",
    "CM-TR-A1",
    "CM-TR-A2",
    "CM-TR-B1",
    "CM-PC-1",
    "CM-PL-1",
    "CM-BL-1",
    "CM-VIS-2",
    "CM-LC-1",
    "CM-IM-2",
    "CM-CNT-1",
    "CM-AR-1",
    "CM-AB-1",
    "CM-PS-1",
    "CM-HB-1",
    "CM-TR-A3",
    "CM-TR-A4",
    "CM-TR-A5",
    "CM-TR-A7",
    "CM-TR-B2",
    "CM-TR-B3",
    "CM-TR-B4",
    "CM-TR-B5",
    "CM-TR-B8",
    "CM-TR-C1",
    "CM-TR-C2",
    "CM-TR-D2",
    "CM-TR-D3",
    "CM-TR-D4",
    "CM-TR-D5",
    "CM-TR-D6",
    "CM-TR-E1",
    "CM-TR-E2",
    "CM-PC-2",
    "CM-TR-A6",
    "CM-TR-B6",
    "CM-TR-B7",
    "CM-TR-C4",
    "CM-TR-C5",
    "CM-TR-C6",
    "CM-TR-C10",
    "CM-TR-C13",
    "CM-TR-E3",
    "CM-PC-4",
    "CM-HB-2",
    "CM-BL-6",
    "CM-TR-C3",
    "CM-TR-C7",
    "CM-TR-C8",
    "CM-TR-C9",
    "CM-TR-C11",
    "CM-TR-C12",
    "CM-TR-D1",
    "CM-TR-D7",
    "CM-TR-F1",
    "CM-PC-3",
    "CM-TT-1",
    "CM-TT-2",
    "CM-TT-3",
    "CM-TT-4",
    "CM-TT-6",
    "CM-TT-7",
    "CM-TT-8",
    "CM-TP-1",
    "CM-TP-2",
    "CM-PL-2",
    "CM-PL-3",
    "CM-BL-2",
    "CM-BL-3",
    "CM-BL-4",
    "CM-BL-5",
    "CM-BL-7",
    "CM-VIS-1",
    "CM-VIS-3",
    "CM-VIS-4",
    "CM-VIS-5",
    "CM-VIS-6",
    "CM-VIS-7",
    "CM-VIS-8",
    "CM-HV-1",
    "CM-HV-2",
    "CM-HV-3",
    "CM-LC-2",
    "CM-IM-1",
    "CM-IM-3",
    "CM-SF-1",
    "CM-AR-2",
    "CM-AR-3",
    "CM-AR-4",
    "CM-AR-5",
    "CM-AR-6",
    "CM-AR-7",
    "CM-AR-8",
    "CM-AB-2",
    "CM-AB-3",
    "CM-AB-4",
    "CM-PS-2",
    "CM-PS-3",
    "CM-HB-3",
    "CM-HB-4",
    "CM-VIS-9",
    "CM-NM-1",
    "CM-ST-1",
    "CM-ST-2",
    "CM-ST-3",
    "CM-ST-6",
    "CM-ST-7",
    "CM-ST-8",
    "CM-ST-9",
    "CM-NM-2",
    "CM-LM-1",
    "CM-HB-5",
    "CM-AR-9",
    "CM-CNT-2",
    "CM-PC-5",
    "CM-PL-4",
    "CM-ST-4",
    "CM-ST-5",
    "CM-TR-E4",
    "CM-TT-5",
    "CM-OT-1",
    "CM-OT-2",
    "CM-OT-3",
    "CM-OT-4",
    "CM-OT-5",
    "CM-OT-6",
    "CM-OT-7",
    "CM-OT-8",
    "CM-OT-9",
    "CM-OT-10",
    "CM-OT-11",
    "CM-OT-12",
    "CM-OT-13",
    "CM-OT-14",
    "CM-OT-15",
    "CM-SPH-1",
    "CM-SPH-2",
    "CM-SPH-3",
    "CM-SPH-4",
    "CM-SPH-5",
    "CM-SPH-6",
    "CM-SPH-7",
    "CM-SPH-8",
    "CM-SPH-9",
    "CM-SPH-10",
    "CM-SPH-11",
    "CM-SPH-12",
    "CM-SPH-13",
    "CM-SPH-14",
    "CM-SPH-15",
    "CM-ET-1",
    "CM-ET-2",
    "CM-ET-3",
    "CM-ET-4",
    "CM-ET-5",
)


@dataclass(frozen=True)
class Ok:
    """the loader takes the file. fields: the values it must report (a case built from a map or a model names the
    container's own derived values besides, unless derive is False: then only the fields named here are compared)"""

    fields: Mapping[str, str] = field(default_factory=dict)
    derive: bool = True


@dataclass(frozen=True)
class Drop:
    """the loader refuses the file with an error whose text matches msg: one that leaves the load (ERR_DROP), or one
    that ends the program (ERR_FATAL: the loader program stops after writing the case's line, so the case runs alone)"""

    msg: str
    level: int = ERR_DROP


@dataclass(frozen=True)
class Refuse:
    """the loader gives nothing back and says why, in a line that matches msg (a name the engine will not look up)"""

    msg: str
    fields: Mapping[str, str] = field(default_factory=dict)  # other values the result must have


@dataclass(frozen=True)
class Query:
    """one query of a collision case (loaders/cmquery.c): its line, the fields of its answer a person worked out (hand:
    an answer's key and the value it must have; near: an answer's key, the real numbers its floats are near and how
    near), or the reason it has no such value (golden). The whole answer line is also pinned in the group's answers
    file (tests/README.md)"""

    line: str
    hand: Mapping[str, str] = field(default_factory=dict)
    golden: str = ""
    near: Mapping[str, tuple[tuple[float, ...], float]] = field(default_factory=dict)
    setup: bool = False  # an action (opening a portal, loading a map): its effect is what the later queries show

    def __post_init__(self) -> None:
        if not self.hand and not self.golden and not self.near:
            msg = f"{self.line}: a query has a hand value or says why it has none (golden=)"
            raise ValueError(msg)


@dataclass(frozen=True)
class Answers:
    """the collision queries of the case's queries file run in order on its map, each answered as its Query says"""

    queries: tuple[Query, ...]


Expect = Ok | Drop | Refuse | Answers


@dataclass
class Case:
    """one generated file and what the renderer's loader (ref) must do with it. name: format.area.what; part: the id of
    the partition it is a case of; was: what Kingpin 1.21 does with the file ("accept", "accept-unsafe", "hang", "drop",
    "fatal" (ends the game), "n/a", "?"). why: for a file 1.21 accepts and this loader refuses on purpose, the reason.
    open: the id of a known difference the loader is to lose (the case expects 1.21's behaviour until then). known: the
    id of a known difference that is expected as it is today. cvars: renderer variables the case sets while it loads.
    model: the model or sprite the file is made from (its values are what an Ok result must have); leaf: the file's name
    in a folder of its own, for a loader that looks at the name (the folder is then the one the name must contain).
    itype: the image type an image lookup is made with (skin, wall, pic, sky, sprite);
    args: the arguments of a loader that needs them (name: value; written %XX where a byte is not a letter, a
    digit or one of _ . / -); files: files written below main beside the folders' (a sound a text names, a file it
    uses; a path below main, or BESIDE and a name for a file in the folder of the case's own file);
    path: the file's whole name below main, for a loader that needs to know it (the glTF loader's model
    names); ask: the extension of the name the loader is given when it is not the file's (a replacement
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
    path: str = ""
    args: Mapping[str, str] = field(default_factory=dict)
    files: Mapping[str, bytes] = field(default_factory=dict)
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


def ctrace(
    name: str,
    part: str,
    doc: str,
    b: Bsp,
    queries: list[Query],
    *,
    files: Mapping[str, bytes] | None = None,
    load: bool = True,
) -> Case:
    """a collision case: the map b, then its queries after the load of the map (whose checksum is the file's);
    load=False: the queries only (a case that runs on the engine before any map was loaded)"""
    data = b.build()
    first = Query("load . cl=0 flush=1", {"checksum": str(block_checksum(data))})
    every = (first, *queries) if load else tuple(queries)
    text = "\n".join(q.line for q in every) + "\n"
    return Case(
        name,
        part,
        doc,
        data,
        None,
        "n/a",
        engine=Answers(every),
        bsp=b,
        engine_loader="ctrace",
        extras={"queries": text.encode()},
        files=files or {},
    )


_loaded: dict[str, list[Case]] = {}  # a group is made once (some cases are big)


# the files at the limits (worst.py) are not a group of the unit tests: each is made, loaded and checked by its own test
WORST = "worst"


def worst_cases(name: str) -> list[Case]:
    """the cases of the worst-case file NAME (only that file is made)"""
    out = list(importlib.import_module(f"loaders.cases.{WORST}").FILES[name]())
    for c in out:
        c.group = WORST
    return out


def worst_names() -> list[str]:
    """the names of the worst-case files"""
    return list(importlib.import_module(f"loaders.cases.{WORST}").FILES)


def groups() -> list[str]:
    """the group names: one for each cases/GROUP.py"""
    return sorted(p.stem for p in Path(__file__).parent.glob("*.py") if p.stem not in ("__init__", WORST))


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
        c.name: c.path or (f"{c.folder}/c{i:04d}/{c.leaf}" if c.leaf else f"{c.folder}/c{i:04d}.{c.ext}")
        for i, c in enumerate(cases)
    }
