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
"""cm_api.py: one query of each kind of the collision map's interface (qcommon/cmodel.c) on the smallest map, each
answer worked out by hand: the first answers of the collision golden test (tests/README.md, "The collision answers").
On minimal() the world is the plane z = 0: node 0 has the empty leaf 1 above it and the solid leaf 0 below, which lists
one brush that has no sides (a brush with no sides is never clipped against), and there is one area and no inline
model."""

import hashlib
from collections.abc import Iterator

from loaders.cases import Case, Query, ctrace
from loaders.formats import bsp
from loaders.formats import cmquery as q


def base() -> bsp.Bsp:
    return bsp.minimal()


def clustered() -> bsp.Bsp:
    """minimal() with its empty leaf in cluster 0 and no visibility lump: one cluster, whose row is all ones"""
    b = base()
    b.leafs[1].cluster = 0
    return b


def contents_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.api.point_floor",
        "CM-PC-1",
        "the contents of a point above the floor (the empty leaf) and below it (the solid leaf)",
        base(),
        [Query(q.point((0, 0, 32)), {"ct": "0"}), Query(q.point((0, 0, -32)), {"ct": "1"})],
    )
    yield ctrace(
        "cm.api.leaf_floor",
        "CM-PL-1",
        "the leaf of a point above the floor (leaf 1) and below it (leaf 0)",
        base(),
        [Query(q.leaf((0, 0, 32)), {"n": "1"}), Query(q.leaf((0, 0, -32)), {"n": "0"})],
    )


def trace_cases() -> Iterator[Case]:
    still = (0, 0, 32)
    yield ctrace(
        "cm.api.trace_position_test",
        "CM-TR-A1",
        "start == end: a point and a box in the empty leaf, a point in the solid leaf (its brush has no sides): the "
        "answer is no hit at the start point",
        base(),
        [
            Query(q.trace(still, still), q.nohit(still)),
            Query(q.trace((0, 0, 64), (0, 0, 64), (-16, -16, -16), (16, 16, 16)), q.nohit((0, 0, 64))),
            Query(q.trace((0, 0, -32), (0, 0, -32)), q.nohit((0, 0, -32))),
        ],
    )
    yield ctrace(
        "cm.api.trace_point_sweep",
        "CM-TR-A2",
        "a point swept up, and along a diagonal, through the empty leaf",
        base(),
        [
            Query(q.trace(still, (0, 0, 64)), q.nohit((0, 0, 64))),
            Query(q.trace(still, (64, 64, 64)), q.nohit((64, 64, 64))),
        ],
    )
    yield ctrace(
        "cm.api.trace_empty",
        "CM-TR-B1",
        "start and end in empty space, and a sweep through the floor into the solid leaf: no brush has a side, so "
        "nothing is hit",
        base(),
        [
            Query(q.trace(still, (64, 0, 32)), q.nohit((64, 0, 32))),
            Query(q.trace(still, (0, 0, -32)), q.nohit((0, 0, -32))),
        ],
    )


def space_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.api.leafs_box",
        "CM-BL-1",
        "the leaves a box touches: the empty leaf above the floor, the solid leaf below it, both across it (the empty "
        "leaf first, and the node that splits the box), and with no topnode asked for",
        base(),
        [
            Query(q.leafs((0, 0, 4), (8, 8, 8), n=8), {"n": "1", "top": "-1", "list": "1"}),
            Query(q.leafs((0, 0, -8), (8, 8, -4), n=8), {"n": "1", "top": "-1", "list": "0"}),
            Query(q.leafs((-8, -8, -8), (8, 8, 8), n=8), {"n": "2", "top": "0", "list": "1,0"}),
            Query(q.leafs((-8, -8, -8), (8, 8, 8), n=8, top=False), {"n": "2", "top": "0", "list": "1,0"}),
        ],
    )
    yield ctrace(
        "cm.api.pvs_no_lump",
        "CM-VIS-2",
        "a map with a cluster and no visibility lump: every cluster sees every cluster; a cluster that does not exist "
        "sees none",
        clustered(),
        [
            Query(q.row("pvs", 0), {"row": "ff"}),
            Query(q.row("phs", 0), {"row": "ff"}),
            Query(q.row("pvs", -1), {"row": "00"}),
        ],
    )
    yield ctrace(
        "cm.api.leaf_cluster_area",
        "CM-LC-1",
        "the cluster and the area of each leaf: the solid leaf has no cluster, the empty leaf is cluster 0, both are "
        "in area 0",
        clustered(),
        [
            Query("cluster 0", {"n": "-1"}),
            Query("cluster 1", {"n": "0"}),
            Query("area 0", {"n": "0"}),
            Query("area 1", {"n": "0"}),
        ],
    )


def model_cases() -> Iterator[Case]:
    msg = "CM_InlineModel: bad number: {}, map 'MAP' has 1 brush models"
    yield ctrace(
        "cm.api.inline_refused",
        "CM-IM-2",
        "the inline models a map with only its world does not have: NULL, a name with no star, *0, *1 and a "
        "negative number",
        base(),
        [
            Query("inline -", {"drop": "1", "msg": "CM_InlineModel: bad name"}),
            Query("inline 1", {"drop": "1", "msg": "CM_InlineModel: bad name"}),
            Query("inline *0", {"drop": "1", "msg": msg.format("*0")}),
            Query("inline *1", {"drop": "1", "msg": msg.format("*1")}),
            Query("inline *-1", {"drop": "1", "msg": msg.format("*-1")}),
        ],
    )
    b = base()
    fields = b.cm_fields(b.build())
    yield ctrace(
        "cm.api.counts",
        "CM-CNT-1",
        "the counts of the map: no cluster, one model, its entity string, one texinfo",
        b,
        [
            Query(
                "counts",
                {
                    "clusters": fields["numclusters"],
                    "models": fields["numcmodels"],
                    "entlen": fields["entlen"],
                    "entsha": fields["entsha"],
                    "texinfo": fields["numtexinfo"],
                },
            )
        ],
    )


def area_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.api.area_connected",
        "CM-AR-1",
        "the one area is connected to itself",
        base(),
        [Query("conn 0 0", {"c": "1"})],
    )
    yield ctrace(
        "cm.api.areabits_area0",
        "CM-AB-1",
        "the bit row of area 0, which has every area's bit: one byte, bit 0, and nothing written after it",
        base(),
        [Query("areabits 0", {"n": "1", "bits": "01", "guard": "ok"})],
    )
    zeros = hashlib.sha256(bytes(4096)).hexdigest()[:16]
    yield ctrace(
        "cm.api.portal_state_closed",
        "CM-PS-1",
        "the portal state written after a load: 1,024 words, all zero",
        base(),
        [Query("wportal", {"sha": zeros, "nz": "-"})],
    )


def box_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.api.box_head_node",
        "CM-HB-1",
        "the head node of a box is the map's node count (the box hull's nodes follow the map's); here one node",
        base(),
        [Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": "1"})],
    )


def cases() -> Iterator[Case]:
    yield from contents_cases()
    yield from trace_cases()
    yield from space_cases()
    yield from model_cases()
    yield from area_cases()
    yield from box_cases()
