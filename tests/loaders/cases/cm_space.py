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
"""cm_space.py: where a point or a box is (CM_PointLeafnum, CM_BoxLeafnums), the clusters' visibility rows
(CM_ClusterPVS, CM_ClusterPHS, CM_HeadnodeVisible), the leaves' clusters and areas, the inline models, the counts
and the surfaces. The answers are worked out from the maps' descriptions (formats/cmworld.py); the numbers of the
leaves are the order the builder made them in (leaf 0 is the solid leaf outside, leaf 1 the empty leaf)."""

import random
from collections.abc import Iterator
from fractions import Fraction

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_trace import room_case
from loaders.formats import bsp
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

# the room's leaves, in the order cmworld.room() makes them: the shell's six brushes, the seven along the lane, n, the
# pair of q1 and q2, the door and the cube
LEAF = {"fl": 2, "ce": 3, "wnx": 4, "wpx": 5, "wny": 6, "wpy": 7, "w": 8, "l": 9, "p": 10, "m": 11, "x": 12, "a": 13}
LEAF.update({"s": 14, "n": 15, "pair": 16, "door": 17, "cube": 18, "empty": 1, "void": 0})


def leaf_cases() -> Iterator[Case]:
    points = {
        "empty": (0, 0, 0),
        "void": (0, 0, -700),
        "fl": (0, 0, -540),
        "ce": (0, 0, 540),
        "wnx": (-540, 0, 0),
        "wpx": (540, 0, 0),
        "wny": (0, -540, 0),
        "wpy": (0, 540, 0),
        "w": (-320, 0, 0),
        "l": (-216, 0, 0),
        "p": (-120, 0, 0),
        "m": (-56, 0, 0),
        "x": (40, 0, 0),
        "a": (136, 0, 0),
        "s": (320, 0, 0),
        "n": (0, 160, 0),
        "pair": (32, 288, 0),
    }
    yield room_case(
        "cm.pl.room",
        "CM-PL-1",
        "the leaf of a point in each of the room's leaves (from leaf 0, the void, to the shared leaf of q1 and q2)",
        [Query(q.leaf(p), {"n": str(LEAF[name])}) for name, p in points.items()],
    )
    yield room_case(
        "cm.pl.axial_plane",
        "CM-PL-2",
        "a point on an axial node plane is in front of it: on s's -x face (the plane x = 256, with s in front) it is "
        "in s; 1/1024 before it, in the empty leaf",
        [
            Query(q.leaf((256, 0, 0)), {"n": "14"}),
            Query(q.leaf((255.9990234375, 0, 0)), {"n": "1"}),
            Query(q.leaf((384, 0, 0)), {"n": "1"}),
        ],
    )
    oct_map = w.octants()
    on = [(1000 * k + 500, 0, 0) for k in range(8)]
    yield ctrace(
        "cm.pl.slanted_plane",
        "CM-PL-2",
        "a point on a slanted node plane (the dot product is exactly the plane's distance) is in front of it: the "
        "regions' centres are in leaf 2 + 2 k; a point moved 1/2 in x against the sign of the normal's x (its dot "
        "product 1/4 less) is behind",
        oct_map,
        [Query(q.leaf(p), {"n": str(2 + 2 * k)}) for k, p in enumerate(on)]
        + [Query(q.leaf((on[k][0] - (0.5 if not k & 1 else -0.5), 0, 0)), {"n": str(3 + 2 * k)}) for k in range(8)],
    )
    yield ctrace(
        "cm.pl.type_disagrees",
        "CM-PL-3",
        "a node whose plane has the normal 0 1 0 and a type that says x: the engine reads the x coordinate, so a point "
        "with x >= 0 is in front (leaf 2) whatever its y",
        w.quirk(),
        [
            Query(q.leaf((10, -10, 0)), {"n": "2"}),
            Query(q.leaf((-10, 10, 0)), {"n": "3"}),
        ],
    )


def box_cases() -> Iterator[Case]:
    room = w.room()
    split = next(i for i, n in enumerate(room.nodes) if _is_plane(room, n, (1, 0, 0), 200.0))
    touch = next(i for i, n in enumerate(room.nodes) if _is_plane(room, n, (1, 0, 0), 256.0))

    def leafs(
        mins: tuple[float, ...], maxs: tuple[float, ...], listed: str, top: int, count: int, *, n: int = 16
    ) -> Query:
        return Query(q.leafs(mins, maxs, n=n), {"n": str(count), "top": str(top), "list": listed})

    yield room_case(
        "cm.bl.room",
        "CM-BL-1",
        "the leaves a box touches, in the order of the tree walk (the front child first): inside s one leaf and no "
        "splitting node; across the plane x = 256, s then the empty leaf; from a to s across x = 200, s's leaves, "
        "then a's",
        [
            leafs((300, -8, -8), (340, 8, 8), "14", -1, 1),
            leafs((240, -8, -8), (300, 8, 8), "14,1", touch, 2),
            leafs((130, -8, -8), (300, 8, 8), "14,1,1,13", split, 4),
        ],
    )
    box = ((130, -8, -8), (300, 8, 8))
    yield room_case(
        "cm.bl.list_size",
        "CM-BL-2",
        "the room for the list: 0 gives none, 1 the first, 3 the first three (what does not fit is left out, and the "
        "count is what was listed), 4 and 64 all four",
        [
            leafs(*box, "-", split, 0, n=0),
            leafs(*box, "14", split, 1, n=1),
            leafs(*box, "14,1,1", split, 3, n=3),
            leafs(*box, "14,1,1,13", split, 4, n=4),
            leafs(*box, "14,1,1,13", split, 4, n=64),
        ],
    )
    yield room_case(
        "cm.bl.top_node",
        "CM-BL-3",
        "the node that first splits the box: none for a box in one leaf (-1), the splitting node otherwise; with no "
        "place for it (top=0) the answer's top is 0",
        [
            leafs((300, -8, -8), (340, 8, 8), "14", -1, 1),
            leafs(*box, "14,1,1,13", split, 4),
            Query(q.leafs(*box, n=16, top=False), {"n": "4", "top": "0", "list": "14,1,1,13"}),
        ],
    )
    yield room_case(
        "cm.bl.touching_plane",
        "CM-BL-4",
        "a box that only touches the node plane x = 256 (s is in front of it, the empty leaf behind): with its mins on "
        "the plane it is in front only (s), with its maxs on it behind only (the empty leaf), with no thickness on it "
        "in front",
        [
            leafs((256, -8, -8), (272, 8, 8), "14", -1, 1),
            leafs((240, -8, -8), (256, 8, 8), "1", -1, 1),
            leafs((256, -8, -8), (256, 8, 8), "14", -1, 1),
        ],
    )
    oct_map = w.octants()
    queries = []
    for k in range(8):
        sx, sy, sz = (-1 if k & 1 else 1), (-1 if k & 2 else 1), (-1 if k & 4 else 1)
        centre = (1000 * k + 500, 0, 0)
        node = next(
            i for i, n in enumerate(oct_map.nodes) if _is_plane(oct_map, n, (0.5 * sx, 0.25 * sy, 0.125 * sz), None)
        )

        def box_at(c: tuple[float, ...]) -> tuple[tuple[float, ...], tuple[float, ...]]:
            return tuple(v - 8 for v in c), tuple(v + 8 for v in c)

        shift = (16 * sx, 16 * sy, 16 * sz)
        front = tuple(c + s for c, s in zip(centre, shift, strict=True))
        back = tuple(c - s for c, s in zip(centre, shift, strict=True))
        queries += [
            Query(q.leafs(*box_at(centre), n=4), {"n": "2", "top": str(node), "list": f"{2 + 2 * k},{3 + 2 * k}"}),
            Query(q.leafs(*box_at(front), n=4), {"n": "1", "top": "-1", "list": str(2 + 2 * k)}),
            Query(q.leafs(*box_at(back), n=4), {"n": "1", "top": "-1", "list": str(3 + 2 * k)}),
        ]
    yield ctrace(
        "cm.bl.sign_bits",
        "CM-BL-5",
        "a box of -8..8 on each of eight slanted planes, one for each of the sign bits 0 to 7 of its normal (0.5, "
        "0.25, 0.125 with the signs): across the plane (its centre on it) both leaves, front first; 16 units along the "
        "normal's signs wholly in front; the other way wholly behind (every number is exact in a float)",
        oct_map,
        queries,
    )


def _is_plane(b: bsp.Bsp, node: bsp.Node | bsp.QNode, normal: tuple[float, ...], dist: float | None) -> bool:
    """whether the node is on the plane with this normal (and distance, unless None)"""
    plane = b.planes[node.planenum]
    return tuple(plane.normal) == tuple(float(v) for v in normal) and (dist is None or plane.dist == dist)


def edge_cases() -> Iterator[Case]:
    """boxes a rounding step from a slanted plane, found by a search: with each product and sum rounded to a float (as
    the C version of the side test does) the maxs corner is on the plane's front side, with the sum made exactly (as the
    assembly version of the MSVC x86 build, which keeps the sum in a wider register, nearly does) it is behind"""
    rng = random.Random(7)  # noqa: S311 (a fixed seed: the same boxes each run)
    normal = (q.f32(0.36), q.f32(0.48), q.f32(0.8))
    planes = []
    boxes = []
    for k in range(6):
        while True:
            centre = (
                q.f32(1000 * k + rng.uniform(100, 200)),
                q.f32(rng.uniform(100, 200)),
                q.f32(rng.uniform(100, 200)),
            )
            maxs = tuple(q.f32(c + 4) for c in centre)
            rounded = q.f32(q.f32(q.f32(normal[0] * maxs[0]) + q.f32(normal[1] * maxs[1])) + q.f32(normal[2] * maxs[2]))
            exact = sum(Fraction(n) * Fraction(m) for n, m in zip(normal, maxs, strict=True))
            if Fraction(rounded) > exact:
                break
        planes.append((normal, rounded))
        boxes.append((tuple(q.f32(c - 4) for c in centre), maxs))
    yield ctrace(
        "cm.bl.near_plane",
        "CM-BL-7",
        "boxes whose maxs corner is within a rounding step of a slanted plane (found by a search, seed 7): the side "
        "depends on how the sum of the three products is rounded, which the C version of the side test and the "
        "assembly version of MSVC x86 do differently; the answer is pinned for each platform",
        w.edge_planes(planes),
        [
            Query(
                q.leafs(mins, maxs, n=4),
                golden="the plane's distance is the rounded sum of the maxs corner's products: in front by the "
                "rounded arithmetic, behind by the exact one; platforms may differ (CM-BL-7)",
            )
            for mins, maxs in boxes
        ],
    )


def cases() -> Iterator[Case]:
    yield from leaf_cases()
    yield from box_cases()
    yield from edge_cases()
