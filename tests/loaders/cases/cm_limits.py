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
"""cm_limits.py: CM_LoadMap's own refusals, and the box hull at the limits of a map's arrays. A map is refused when its
file is missing, shorter than the header, of another version, or has a lump that is not inside the file (a refused
load leaves the file read until the next load frees it); the box hull is built after the map's arrays, so a map with
one array full cannot have it. The loaders' own cases (bsp_header, bsp_collision) say more of the first; here they
are the collision queries' view."""

from collections.abc import Iterator

from loaders.cases import Case, Query, ctrace
from loaders.formats import bsp
from loaders.formats import cmworld as w
from loaders.formats.common import block_checksum

ROOM = "maps/cm_room.bsp"


def refusal_cases() -> Iterator[Case]:
    small = w.areas(1)
    short = b"IBSP"
    old = w.areas(1)
    old.version = 37
    damaged = w.areas(1).build(filelen={bsp.LUMP_PLANES: 7})
    yield ctrace(
        "cm.lm.refusals",
        "CM-LM-1",
        "a map that is not there, one shorter than the header, one of version 37, and one with a lump that is not a "
        "whole "
        "number of records (the file stays read until the next load, which frees it); the load that follows is as if "
        "nothing had happened",
        small,
        [
            Query("load maps/cm_nothere.bsp", {"drop": "1", "msg": "Couldn't load maps/cm_nothere.bsp"}),
            Query(
                "load maps/cm_short.bsp",
                {"drop": "1", "msg": "CMod_LoadBrushModel: maps/cm_short.bsp is shorter than a map's header"},
            ),
            Query(
                "load maps/cm_old.bsp",
                {
                    "drop": "1",
                    "msg": "CMod_LoadBrushModel: maps/cm_old.bsp has wrong version number (37 should be 38)",
                },
            ),
            Query("load maps/cm_damaged.bsp", {"drop": "1", "msg": "MOD_LoadBmodel: funny lump size"}),
            Query("load . cl=0 flush=1", {"checksum": str(block_checksum(small.build()))}),
        ],
        files={"maps/cm_short.bsp": short, "maps/cm_old.bsp": old.build(), "maps/cm_damaged.bsp": damaged},
    )


def full(kind: str) -> bsp.Bsp:
    """a map with one array at the size the box hull cannot be added to"""
    b = w.areas(1)
    if kind == "nodes":
        w2 = w.World()
        w2.filler()
        root = w.balanced(w2, [w.EMPTY] * 65532)
        w2.model(root, (0, 0, 0), (1, 1, 1))
        w2.renumber(root)
        w2.b.areas = [bsp.Area(0, 0)]
        return w2.b
    if kind == "brushes":
        b.brushes += [bsp.Brush(0, 0, 1)] * (8192 - len(b.brushes))
    elif kind == "leafbrushes":
        b.leafbrushes += [0] * (65536 - len(b.leafbrushes))
    elif kind == "brushsides":
        b.brushsides += [bsp.Brushside(0, 0)] * (65531 - len(b.brushsides))
    elif kind == "planes":
        b.planes += [bsp.Plane([0.0, 0.0, 1.0], float(i), 2) for i in range(65525 - len(b.planes))]
    else:
        b.leafs += [bsp.leaf(0)] * (65536 - len(b.leafs))
    return b


def limit_cases() -> Iterator[Case]:
    for kind in ("nodes", "brushes", "leafbrushes", "brushsides", "planes", "leafs"):
        yield ctrace(
            f"cm.hb.full_{kind}",
            "CM-HB-5",
            f"a map whose {kind} are at the limit: the box hull does not fit after them, and the load that builds "
            f"it is "
            "refused",
            full(kind),
            [Query("load . cl=0 flush=1", {"drop": "1", "msg": "Not enough room for box tree"})],
            load=False,
        )


def cases() -> Iterator[Case]:
    yield from refusal_cases()
    yield from limit_cases()
