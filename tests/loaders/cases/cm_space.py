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

from gen import bsp as gen_bsp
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


CHAIN = 1500  # the cuts of the deep chain the walks are pinned on: deep enough for a walk's stack to matter
WALLS = 6  # deep_chain's walls are nodes 0 to 5 (the floor first); cut i is node WALLS + i, its back slab leaf 1 + i
INSIDE = ((120, 120, 56), (136, 136, 72))  # the y and z of a box well inside the room


def chain(depth: int = CHAIN) -> bsp.Bsp:
    """deep_chain (tests/replay/gen/bsp.py): a room 256 units wide cut along x by `depth` planes, each cut's front child
    the next cut and its back child a slab, the last cut's front child the last slab, leaf 1 + depth; leaf 0 is the
    solid leaf outside the room, which holds the floor's brush"""
    return bsp.parse(gen_bsp.deep_chain(depth))


def chain_leafs(b: bsp.Bsp, lo: float, hi: float, n: int, *, floor: bool = False) -> dict[str, str]:
    """the answer of the leaves of a box from x lo to hi inside the deep chain's room (floor: also across the floor). At
    a cut the box is wholly in front of the walk goes on to the next cut, at one it is wholly behind it ends in that
    cut's slab, and at one it spans it lists the front first: so the slab the path ends in comes first, then the slabs
    of the spanned cuts from the last to the first, then (floor) leaf 0, which the floor's node left; at most n"""
    cuts = [b.planes[node.planenum].dist for node in b.nodes[WALLS:]]
    pending: list[int] = [0] if floor else []
    top = 0 if floor else -1
    end = 1 + len(cuts)
    for i, cut in enumerate(cuts):
        if cut <= lo:
            continue
        if cut >= hi:
            end = 1 + i
            break
        if top == -1:
            top = WALLS + i
        pending.append(1 + i)
    listed = [end, *reversed(pending)][:n]
    return {"n": str(len(listed)), "top": str(top), "list": ",".join(map(str, listed)) or "-"}


def chain_box(lo: float, hi: float, *, floor: bool = False) -> tuple[tuple[float, ...], tuple[float, ...]]:
    """a box from x lo to hi, inside the room in y and z (floor: from below the floor)"""
    return (lo, INSIDE[0][1], -8 if floor else INSIDE[0][2]), (hi, INSIDE[1][1], INSIDE[1][2])


def chain_cases() -> Iterator[Case]:
    b = chain()
    last = WALLS + CHAIN - 1
    boxes = [
        (0.25, 2.5, 16, False),  # a few slabs at the near end
        (253.5, 255.75, 16, False),  # a few at the far end, past every cut but the last ones
        (0.25, 40.0, 1100, False),  # many slabs from the near end
        (216.0, 255.75, 1100, False),  # many from the far end
        (0.25, 255.75, 1100, False),  # every slab: the list is full before the walk ends
        (0.25, 255.75, 0, False),  # no room at all
        (100.0, 140.0, 1100, True),  # across the floor too: leaf 0 last
        (0.25, 255.75, 1100, True),  # every slab and the floor: leaf 0 does not fit
    ]
    yield ctrace(
        "cm.bl.deep_chain",
        "CM-BL-2",
        f"the leaves of boxes in a room cut by {CHAIN} parallel planes, each node's back child a slab and its front "
        "child the next node: from the near end, the far end, across many slabs (the walk keeps a cut's slab for "
        "later at every cut it spans) and across all of them (the list is full first), and across the floor",
        b,
        [
            Query(q.leafs(*chain_box(lo, hi, floor=fl), n=n), chain_leafs(b, lo, hi, n, floor=fl))
            for lo, hi, n, fl in boxes
        ],
    )
    yield ctrace(
        "cm.hv.deep_chain",
        "CM-HV-2",
        f"the head node test on the room cut by {CHAIN} planes, where every slab is in cluster 0 and leaf 0 in none: "
        "from the root and from the first and the last cut, with cluster 0 clear (every leaf is looked at) and set "
        "(the first leaf the walk reaches is the last slab)",
        b,
        [
            Query(f"hvis {head} {row}", {"vis": vis})
            for head in (0, WALLS, last)
            for row, vis in (("00", "0"), ("01", "1"))
        ],
    )


def cases() -> Iterator[Case]:
    yield from leaf_cases()
    yield from box_cases()
    yield from edge_cases()
    yield from chain_cases()
