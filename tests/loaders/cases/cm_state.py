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
"""cm_state.py: what the collision map's answers depend on besides the map: the one box hull everyone shares, the two
row buffers, the map loaded again (cached, kept for a client, flushed, replaced by another), a query that ends in an
error, and no map at all: the answers that depend on what the calls before them left, in one group."""

from collections.abc import Iterator

from loaders.cases import Case, Query, cm_vis, ctrace
from loaders.cases.cm_areas import bits, block, chain, conn, drops, portal
from loaders.cases.cm_trace import BOX, SHOT, S, fr, hit, inside, room_case, trace
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w


def hull_cases() -> Iterator[Case]:
    nodes = len(w.room().nodes)
    yield room_case(
        "cm.hb.shared",
        "CM-HB-3",
        "there is one box hull: the head node of a second box is the first's, and a trace through the first's head "
        "node meets the second box (32 each way, not 16)",
        [
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(nodes)}),
            Query(q.box((-32, -32, -32), (32, 32, 32)), {"head": str(nodes)}),
            Query(
                trace((-64, 0, 0), (64, 0, 0), mask=SHOT, head=str(nodes)),
                hit(fr(1023, 4096), (-32.03125, 0, 0), ("nx", 32), None, 0x2000000, plane=(3, 0)),
            ),
        ],
    )
    yield room_case(
        "cm.hb.after_empty",
        "CM-HB-4",
        "the box hull after the map was replaced by the empty one: the hull is still the earlier map's, at the node "
        "number the earlier map's count gave (pinned as it is)",
        [
            Query("load -", golden="the empty map", setup=True),
            Query(q.box((-16, -16, -16), (16, 16, 16)), golden="the hull of the map that was replaced"),
        ],
    )
    nine = cm_vis.nine()
    yield ctrace(
        "cm.vis.buffers",
        "CM-VIS-9",
        "the rows are in two buffers, one for PVS and one for PHS: two PVS rows asked for in a row are the same memory "
        "(the first is overwritten by the second), a PVS row and a PHS row are not",
        nine,
        [
            Query("rows pvs 0 pvs 1", {"same": "1", "first": "ccdd", "second": "ccdd"}),
            Query("rows pvs 0 phs 3", {"same": "0", "first": "aaff", "second": "3344"}),
            Query("rows phs 0 phs 3", {"same": "1", "first": "3344", "second": "3344"}),
        ],
    )


def empty_cases() -> Iterator[Case]:
    yield room_case(
        "cm.nm.empty_map",
        "CM-NM-1",
        "the empty map (the name '') loaded after a map: a trace has fraction 1 and the end point ZERO (the early "
        "return does not set it), a transformed trace the end point (it is worked out again), a point is in leaf 0 and "
        "has no contents, the one cluster has an all-ones row, area 0 is connected to itself and has one bit, and "
        "no model",
        [
            Query("load -", golden="the empty map", setup=True),
            Query(trace((0, 0, 0), (100, 0, 0)), q.nohit((0, 0, 0))),
            Query(trace((0, 0, 0), (100, 0, 0), org=(0, 0, 0)), q.nohit((100, 0, 0))),
            Query(q.leaf((320, 0, 0)), {"n": "0"}),
            Query(q.point((320, 0, 0)), {"ct": "0"}),
            Query("pvs 0", {"row": "ff"}),
            conn(0, 0, want=True),
            bits(0, 1, "01"),
            Query("inline *1", {"drop": "1", "msg": "CM_InlineModel: bad number: *1, map '' has 0 brush models"}),
            Query("counts", {"clusters": "1", "models": "0", "entlen": "0"}),
        ],
    )


def null_name_cases() -> Iterator[Case]:
    yield room_case(
        "cm.nm.null_name",
        "CM-NM-1",
        "a NULL name loaded after a map (the cinematic servers' call): the same empty map as the name '', whatever "
        "map and cache the call finds, with checksum 0",
        [
            Query("load NULL", golden="the empty map", setup=True),
            Query(trace((0, 0, 0), (100, 0, 0)), q.nohit((0, 0, 0))),
            Query("pvs 0", {"row": "ff"}),
            Query("inline *1", {"drop": "1", "msg": "CM_InlineModel: bad number: *1, map '' has 0 brush models"}),
            Query("counts", {"clusters": "1", "models": "0", "entlen": "0"}),
        ],
    )


def order_cases() -> Iterator[Case]:
    hit_nx = hit(fr(2047, 8192), (255.96875, 0, 0), ("nx", -256), S["nx"], 1)
    hit_box = hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), S["nx"], 1)
    sweep = Query(trace((192, 0, 0), (448, 0, 0)), hit_nx)
    box = Query(trace((192, 0, 0), (448, 0, 0), BOX), hit_box)
    again = Query(trace((320, 0, 0), (320, 0, 0)), inside((320, 0, 0), 1))
    yield room_case(
        "cm.st.twice",
        "CM-ST-1",
        "the same query twice gives the same answer (a trace, a box trace, a position test)",
        [sweep, sweep, box, box, again, again],
    )
    yield room_case(
        "cm.st.interleaved",
        "CM-ST-2",
        "a box sweep, a point sweep, a position test and a box list in turn, then the first again: nothing one leaves "
        "behind changes the next",
        [
            box,
            sweep,
            again,
            Query(q.leafs((240, -8, -8), (300, 8, 8), n=8), {"n": "2", "list": "14,1"}),
            box,
            sweep,
        ],
    )
    yield room_case(
        "cm.st.many_traces",
        "CM-ST-3",
        "a thousand traces and then one: the hit is the same (the count the engine keeps to look at a brush once only "
        "goes on growing)",
        [
            Query("repeat 1000 " + trace((192, 0, 0), (448, 0, 0)), hit_nx),
            sweep,
        ],
    )


def map_cases() -> Iterator[Case]:
    base = chain()
    other = w.areas(9)
    chain_nodes = len(base.nodes)
    other_nodes = len(other.nodes)
    yield ctrace(
        "cm.st.portals_between",
        "CM-ST-6",
        "door state between queries: each step changes the answers of the connection test and the area row, and "
        "only those",
        base,
        [
            bits(1, 1, "02"),
            portal(0),
            bits(1, 1, "06"),
            conn(1, 2, want=True),
            portal(1),
            bits(2, 1, "0e"),
            portal(0, 0),
            bits(1, 1, "02"),
            bits(2, 1, "0c"),
            conn(1, 2, want=False),
        ],
    )
    yield ctrace(
        "cm.st.cached_map",
        "CM-ST-7",
        "a map loaded again: with flushmap 0 for the server the cached map answers and the doors are closed; for a "
        "client the map is kept as it is, doors and all, even with flushmap 1; for the server with flushmap 1 it is "
        "read again, closed",
        base,
        [
            portal(0),
            conn(1, 2, want=True),
            Query("load . cl=0 flush=0", golden="the same map, from the cache", setup=True),
            conn(1, 2, want=False),
            portal(0),
            Query("load . cl=1 flush=0", golden="the cached map for a client", setup=True),
            conn(1, 2, want=True),
            Query("load . cl=1 flush=1", golden="the cached map for a client, though flushed", setup=True),
            conn(1, 2, want=True),
            Query("load . cl=0 flush=1", golden="read again", setup=True),
            conn(1, 2, want=False),
        ],
    )
    yield ctrace(
        "cm.st.map_replaced",
        "CM-ST-8",
        "map A with a door open, then map B (9 areas), then map A again: A is closed again, and the box hull's head "
        "node is the node count of the map loaded",
        base,
        [
            Query("load . cl=0 flush=1", golden="the map", setup=True),
            portal(0),
            conn(1, 2, want=True),
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(chain_nodes)}),
            Query("load maps/cm_st8_b.bsp cl=0 flush=1", golden="the other map", setup=True),
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(other_nodes)}),
            conn(1, 2, want=False),
            Query("load . cl=0 flush=1", golden="map A again", setup=True),
            conn(1, 2, want=False),
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(chain_nodes)}),
        ],
        files={"maps/cm_st8_b.bsp": other.build()},
    )
    yield ctrace(
        "cm.st.after_error",
        "CM-ST-9",
        "after an error in a query (a one-way portal that refloods): the portal stays open, the flood is as far as it "
        "got, and the next queries run on that",
        w.areas(3, {2: [(0, 1)]}),
        [
            drops("portal 0 1", "FloodArea_r: reflooded"),
            conn(1, 2, want=False),
            bits(2, 1, "04"),
            Query("wportal", block({0: 1})),
        ],
    )


def extra_cases() -> Iterator[Case]:
    nodes = len(w.room().nodes)
    yield room_case(
        "cm.st.box_reused",
        "CM-ST-4",
        "the box hull is shared by every box: three boxes in a row (16, 48, 8 each way) and a sweep by the head node "
        "they all return meets only the last",
        [
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(nodes)}),
            Query(q.box((-48, -48, -48), (48, 48, 48)), {"head": str(nodes)}),
            Query(q.box((-8, -8, -8), (8, 8, 8)), {"head": str(nodes)}),
            Query(
                trace((-96, 0, 0), (160, 0, 0), mask=SHOT, head=str(nodes)),
                hit(fr(2815, 8192), (-8.03125, 0, 0), ("nx", 8), None, 0x2000000, plane=(3, 0)),
            ),
        ],
    )
    yield ctrace(
        "cm.st.row_buffers",
        "CM-ST-5",
        "a PHS row asked for between two PVS rows does not disturb the first: the PVS buffer is the first row's until "
        "the second PVS row is asked for",
        cm_vis.nine(),
        [
            Query("rows pvs 2 phs 1", {"same": "0", "first": "00ee", "second": "3344"}),
            Query("rows pvs 2 pvs 3", {"same": "1", "first": "0000", "second": "0000"}),
        ],
    )
    yield room_case(
        "cm.pc.no_map",
        "CM-PC-5",
        "the contents of a point with no map loaded (the empty map after a map): none, in any head node",
        [
            Query("load -", golden="the empty map", setup=True),
            Query(q.point((320, 0, 0)), {"ct": "0"}),
            Query(q.point((320, 0, 0), head="1"), {"ct": "0"}),
        ],
    )
    yield room_case(
        "cm.pl.no_map",
        "CM-PL-4",
        "the leaf of a point with no map loaded: leaf 0",
        [
            Query("load -", golden="the empty map", setup=True),
            Query(q.leaf((320, 0, 0)), {"n": "0"}),
            Query(q.leaf((-320, 0, 0)), {"n": "0"}),
        ],
    )
    yield room_case(
        "cm.cnt.empty_map",
        "CM-CNT-2",
        "the counts of the empty map: one cluster, no models, an empty entity string",
        [
            Query("load -", golden="the empty map", setup=True),
            Query("counts", {"clusters": "1", "models": "0", "entlen": "0"}),
        ],
    )


def cases() -> Iterator[Case]:
    yield from hull_cases()
    yield from empty_cases()
    yield from null_name_cases()
    yield from order_cases()
    yield from map_cases()
    yield from extra_cases()
