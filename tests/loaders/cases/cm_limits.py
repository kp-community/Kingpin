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
"""cm_limits.py: CM_LoadMap's own refusals, and the box hull at the limits of Kingpin 1.21's arrays. A map is refused
when its file is missing, shorter than the header, of another version, or has a lump that is not inside the file (a
refused load frees the file before it refuses, and leaves the collision map as it was); the box hull is built after the
map's arrays, which are sized from the file with room for it, so a map with one array at the old limit has it too. The
loaders' own cases (bsp_header, bsp_collision) say more of the first; here they are the collision queries' view."""

from collections.abc import Iterator

from loaders.cases import Case, Query, ctrace
from loaders.formats import bsp
from loaders.formats import cmquery as q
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
        "whole number of records; the load that follows is "
        "as if nothing had happened",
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


def state_cases() -> Iterator[Case]:
    first = w.visibility([0, 1, 2])
    first.areas = [bsp.Area(1, 0), bsp.Area(2, 1), bsp.Area(1, 3)]
    first.areaportals = [bsp.Areaportal(1, 1), bsp.Areaportal(1, 0), bsp.Areaportal(2, 2), bsp.Areaportal(2, 1)]
    first.leafs[1].cluster = 0  # the empty leaf, which a box made after a refusal of the header has outside it
    short = b"IBSP"
    old = w.areas(1)
    old.version = 37
    bad_plane = w.areas(1)
    bad_plane.nodes[0].planenum = -1
    no_models = w.areas(1)
    no_models.models = []
    yield ctrace(
        "cm.lm.after_refusal",
        "CM-LM-1",
        "a map with three clusters and three areas joined by two area portals loaded, then one shorter than the "
        "header, one of version 37, one refused at its nodes (a bad plane) and one refused at its models (none), each "
        "of one area and no cluster: the checksum the empty name answers with after each refusal of the header (a file "
        "shorter than the header has none), and the counts the collision map holds after each refusal: a refused map "
        "leaves the map before it, its counts cleared by the load (the first map's areas, area portals, clusters and "
        "empty leaf too)",
        first,
        [
            Query(
                "load maps/cm_after_short.bsp",
                {"drop": "1", "msg": "CMod_LoadBrushModel: maps/cm_after_short.bsp is shorter than a map's header"},
            ),
            Query("load - cl=1", {"checksum": str(block_checksum(first.build()))}),
            Query("counts", golden="the counts after a refusal of the header"),
            Query("areabits 0", {"n": "1", "bits": "07"}),
            Query("portal 2 0", golden="the first map's portal 2, closed, as it was: the area portals are still there"),
            Query("box -8,-8,-8 8,8,8", {"head": "0"}),
            Query("hvis 0 01", {"vis": "1"}),
            Query(
                "load maps/cm_after_old.bsp",
                {
                    "drop": "1",
                    "msg": "CMod_LoadBrushModel: maps/cm_after_old.bsp has wrong version number (37 should be 38)",
                },
            ),
            Query("load - cl=1", {"checksum": str(block_checksum(old.build()))}),
            Query("load maps/cm_badplane.bsp", {"drop": "1", "msg": "Map node 0 has a bad plane"}),
            Query("counts", golden="the counts after a refusal at the nodes' planes"),
            Query("load maps/cm_nomodels.bsp", {"drop": "1", "msg": "Map with no models"}),
            Query("counts", golden="the counts after a refusal at the models"),
        ],
        files={
            "maps/cm_after_short.bsp": short,
            "maps/cm_after_old.bsp": old.build(),
            "maps/cm_badplane.bsp": bad_plane.build(),
            "maps/cm_nomodels.bsp": no_models.build(),
        },
    )


def full(kind: str) -> bsp.Bsp:
    """a map with one array at the size Kingpin 1.21 could not add the box hull to"""
    if kind == "nodes":
        world = w.World()
        world.filler()
        root = w.balanced(world, [w.EMPTY] * 65532)
        world.model(root, (0, 0, 0), (1, 1, 1))
        world.renumber(root)
        return world.b
    b = w.areas(1)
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
        b = full(kind)
        yield ctrace(
            f"cm.hb.full_{kind}",
            "CM-HB-5",
            f"a map whose {kind} are at Kingpin 1.21's limit, where its collision map had no room left for the box "
            "hull: the arrays are sized from the file with the hull's room after them, so the map loads and the hull's "
            "head node is the first after the map's nodes",
            b,
            [Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(len(b.nodes))})],
        )


def cases() -> Iterator[Case]:
    yield from refusal_cases()
    yield from state_cases()
    yield from limit_cases()
