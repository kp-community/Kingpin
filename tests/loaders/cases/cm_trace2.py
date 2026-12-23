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
"""cm_trace2.py: the oddities of the collision map's traces, each on a map of its own (formats/cmworld.py): a wedge with
a slanted face, with and without the plane that keeps a box away from its corner; brushes that share a leaf, a brush
in two leaves, overlapping brushes; leaves whose contents and brushes disagree, a brush with no sides, node planes
whose type is not the axis of their normal; and a position test that finds at most 1,024 leaves. The answers that are
not exact in a float (the slanted plane's) state the real number they are near and how near; the rest are exact. The
oddities are pinned as the engine has them today."""

from collections.abc import Iterator, Sequence

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_space import CHAIN, WALLS, chain, chain_box, chain_leafs
from loaders.cases.cm_trace import BOX, SOLID_MASK, fr, hit, inside, lined, stuck, trace
from loaders.formats import cmoracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
F = 2.0**-12  # the tolerance of a fraction
POS = 2.0**-6  # of a position
UNIT = 2.0**-16  # of a normal or a distance


def wedge_hit(f: float, end: Vec, name: str) -> Query:
    """the answer of a trace that hits the slanted face of a wedge, whose plane is 0.6 x + 0.8 z = 76.8: its type is 5
    (z is the nearest axis), its sign bits 0; the numbers that are not exact in a float are near what they are worth"""
    exact = {"ss": "0", "as": "0", "pt": "5", "ps": "0", "pr": "0000:0:0:0000", "sn": name, "sf": "0", "sv": "0"}
    return Query(
        "",
        {**exact, "ct": "1", "ent": "0"},
        near={"fr": ((f,), F), "end": (tuple(end), POS), "pn": ((0.6, 0.0, 0.8), UNIT), "pd": ((76.8,), UNIT)},
    )


def wedge_case(name: str, part: str, doc: str, queries: list[tuple[str, Query]]) -> Case:
    return ctrace(name, part, doc, w.wedge(), lined(queries))


def wedge_cases() -> Iterator[Case]:
    # the wedge: 0.6 x + 0.8 z = 76.8; a point sweep along x at z = 48 meets it where x = 64: with
    # d = 0.6 x + 0.8 z - 76.8, d1 = 76.8 at x = 192 and d1 - d2 = 153.6, f = (76.8 - 1/32) / 153.6 = 0.49980, and the
    # engine stops 1/32 / 0.6 = 0.0521 short of the plane, at x = 64.0521
    point_f, point_x = 76.76875 / 153.6, 64.0520833
    # a box of -16..16: the plane moves out by 0.6 * 16 + 0.8 * 16 = 22.4, d1 = 54.4, f = (54.4 - 1/32) / 153.6
    # and x = 101.385
    box_f, box_x = 54.36875 / 153.6, 101.3854167
    yield wedge_case(
        "cm.trace.wedge_slanted",
        "CM-TR-C3",
        "the slanted face of a wedge (model *1), hit by a point and by a box of -16..16 along x at z = 48",
        [
            (trace((192, 0, 48), (-64, 0, 48), head="model:1"), wedge_hit(point_f, (point_x, 0, 48), "t2/wd_sl")),
            (
                trace((192, 0, 48), (-64, 0, 48), BOX, head="model:1"),
                wedge_hit(box_f, (box_x, 0, 48), "t2/wd_sl"),
            ),
        ],
    )
    # a box of -16..16 swept down at x = 150, wholly right of the wedge's corner at x = 128 (the box's left side is at
    # 134): with the plane that is moved out by 22.4 the box meets it at z = 11.54 though no part of the wedge is below
    # it; the extra plane x = 128 (model *2) keeps it away
    phantom_f = 41.96875 / 204.8
    phantom_z = 11.5390625
    yield wedge_case(
        "cm.trace.wedge_bevel",
        "CM-TR-C7",
        "a box swept down beside the wedge's corner: a hit on the slanted plane where the box has not reached the "
        "wedge without the plane x = 128 (*1), none with it (*2); and the same hit on both where the box is over "
        "the wedge",
        [
            (
                trace((150, 0, 64), (150, 0, -192), BOX, head="model:1"),
                wedge_hit(phantom_f, (150, 0, phantom_z), "t2/wd_sl"),
            ),
            (trace((150, 0, 64), (150, 0, -192), BOX, head="model:2"), Query("", q.nohit((150, 0, -192)))),
            (
                trace((100, 0, 64), (100, 0, -192), BOX, head="model:1"),
                wedge_hit(11.96875 / 204.8, (100, 0, 49.0390625), "t2/wd_sl"),
            ),
            (
                trace((100, 0, 64), (100, 0, -192), BOX, head="model:2"),
                wedge_hit(11.96875 / 204.8, (100, 0, 49.0390625), "t2/wb_sl"),
            ),
        ],
    )


def split_cases() -> Iterator[Case]:
    split = w.split()
    mask = {"all": -1, "playerclip": w.PLAYERCLIP, "solid": 1}

    def split_case(name: str, part: str, doc: str, queries: list[Query]) -> Case:
        return ctrace(name, part, doc, split, queries)

    yield split_case(
        "cm.trace.equal_fractions",
        "CM-TR-C8",
        "two brushes whose -x faces are the same plane and are met at the same fraction, in one leaf: the one the leaf "
        "lists first is the hit (b1 in g1, b4 in g2, which lists b4 first)",
        [
            # along y = 64, the line the two brushes share: d1 = 64, d1 - d2 = 256
            Query(
                trace((-64, 64, 0), (192, 64, 0)),
                hit(fr(2047, 8192), (-0.03125, 64, 0), ("nx", 0), ("t2/b1_nx", 0, 0), 1),
            ),
            Query(
                trace((136, 64, 0), (392, 64, 0)),
                hit(fr(2047, 8192), (199.96875, 64, 0), ("nx", -200), ("t2/b4_nx", 0, 0), w.PLAYERCLIP),
            ),
        ],
    )
    yield split_case(
        "cm.trace.brush_in_two_leaves",
        "CM-TR-C9",
        "a brush in two leaves (t, split by the plane x = -300) and a brush listed twice in one leaf (u): the hit is "
        "the same as for one listing; a sweep from inside t out through the second leaf is start solid only",
        [
            # t's -x face at -332: d1 = 364 - 332 = 32, d1 - d2 = 128
            Query(
                trace((-364, 0, 0), (-236, 0, 0)),
                hit(fr(1023, 4096), (-332.03125, 0, 0), ("nx", 332), ("t2/t_nx", 0, 0), 1),
            ),
            Query(trace((-310, 0, 0), (-250, 0, 0)), stuck((-250, 0, 0), all_solid=0)),
            # a position test 1/2 beside t, on the plane that splits it: both leaves are listed, t is looked at once
            Query(trace((-300, 32.5, 0), (-300, 32.5, 0)), q.nohit((-300, 32.5, 0))),
            # u's -x face at -532: d1 = 32
            Query(
                trace((-564, 0, 0), (-436, 0, 0)),
                hit(fr(1023, 4096), (-532.03125, 0, 0), ("nx", 532), ("t2/u_nx", 0, 0), 1),
            ),
        ],
    )
    yield split_case(
        "cm.trace.overlapping_brushes",
        "CM-TR-D7",
        "a point (start == end) inside two overlapping brushes of one leaf: the answer is the first the leaf lists "
        "that the mask lets through (o1 solid, o2 playerclip in g3; o4, o3 in g4)",
        [
            Query(trace((448, 32, 0), (448, 32, 0), mask=mask["all"]), inside((448, 32, 0), 1)),
            Query(trace((448, 32, 0), (448, 32, 0), mask=mask["playerclip"]), inside((448, 32, 0), w.PLAYERCLIP)),
            Query(trace((648, 32, 0), (648, 32, 0), mask=mask["all"]), inside((648, 32, 0), w.PLAYERCLIP)),
            Query(trace((648, 32, 0), (648, 32, 0), mask=mask["solid"]), inside((648, 32, 0), 1)),
        ],
    )


def quirk_cases() -> Iterator[Case]:
    quirk = w.quirk()

    def quirk_case(name: str, part: str, doc: str, queries: list[Query]) -> Case:
        return ctrace(name, part, doc, quirk, queries)

    yield quirk_case(
        "cm.trace.leaf_gates_brush",
        "CM-TR-D1",
        "a leaf of playerclip contents that lists a solid brush (model *1, x 0..64, y 0..64): the brush is met only "
        "with a mask that has both the leaf's and the brush's contents; a solid mask and a playerclip mask "
        "pass through",
        [
            Query(
                trace((-64, 32, 0), (192, 32, 0), head="model:1"),
                hit(fr(2047, 8192), (-0.03125, 32, 0), ("nx", 0), ("t2/q_nx", 0, 0), 1),
            ),
            Query(trace((-64, 32, 0), (192, 32, 0), mask=SOLID_MASK, head="model:1"), q.nohit((192, 32, 0))),
            Query(trace((-64, 32, 0), (192, 32, 0), mask=w.PLAYERCLIP, head="model:1"), q.nohit((192, 32, 0))),
        ],
    )
    yield quirk_case(
        "cm.pc.leaf_not_brush",
        "CM-PC-3",
        "the contents of a point are the leaf's, not its brush's: inside the solid brush of *1 they are playerclip",
        [Query(q.point((32, 32, 0), head="model:1"), {"ct": "10000"})],
    )
    yield quirk_case(
        "cm.trace.brush_without_sides",
        "CM-TR-C11",
        "a solid leaf (*2) whose brush has no sides: a sweep through it and a position test in it hit nothing, and a "
        "point in it has the leaf's contents",
        [
            Query(trace((-64, 32, 0), (192, 32, 0), head="model:2"), q.nohit((192, 32, 0))),
            Query(trace((32, 32, 0), (32, 32, 0), head="model:2"), q.nohit((32, 32, 0))),
            Query(q.point((32, 32, 0), head="model:2"), {"ct": "1"}),
        ],
    )
    yield quirk_case(
        "cm.trace.node_plane_type",
        "CM-TR-C12",
        "node planes whose type is not the axis of their normal: a plane x = 0 (y = 0, z = 0) of type 3 (4, 5) is read "
        "with its normal, as the engine does for a plane that is not axial; a plane with the normal 0 1 0 whose type "
        "says x is read by the x coordinate, whatever its normal says",
        [
            Query(q.point((10, 0, 0), head="model:3"), {"ct": "10000"}),
            Query(q.point((-10, 0, 0), head="model:3"), {"ct": "0"}),
            Query(q.point((0, 10, 0), head="model:4"), {"ct": "10000"}),
            Query(q.point((0, -10, 0), head="model:4"), {"ct": "0"}),
            Query(q.point((0, 0, 10), head="model:5"), {"ct": "10000"}),
            Query(q.point((0, 0, -10), head="model:5"), {"ct": "0"}),
            Query(q.point((10, -10, 0), head="model:6"), {"ct": "10000"}),
            Query(q.point((-10, 10, 0), head="model:6"), {"ct": "20"}),
        ],
    )


def many_cases() -> Iterator[Case]:
    # a box wide enough to touch every leaf of the map: x 0 to 8800 around its start
    wide = ((-4400, -8, -8), (4400, 8, 8))
    start = (4400, 0, 0)
    for slot, found in ((1023, True), (1024, False)):
        yield ctrace(
            f"cm.trace.many_leaves_{slot}",
            "CM-TR-F1",
            f"a position test over 1,100 leaves in a row, the brush in leaf {slot} (the {slot + 1}th the walk lists): "
            "the position test lists at most 1,024 leaves, so it finds the brush in the 1,024th and misses it in "
            "the 1,025th",
            w.many(slot),
            [Query(trace(start, start, wide), inside(start, 1) if found else q.nohit(start))],
        )


def chain_cases() -> Iterator[Case]:
    stand = ((-16, -16, -24), (16, 16, 32))
    near, far = (0.5, 128, 64), (255.5, 128, 64)
    near_low, far_low = (0.5, 128, -64), (255.5, 128, -64)
    floor_hit = {"ss": "0", "as": "0", "pt": "2", "ct": "1"}  # the floor's brush, its top face on the plane z = 0
    yield ctrace(
        "cm.trace.deep_chain",
        "CM-TR-B1",
        f"sweeps through a room cut along x by {CHAIN} planes, with no brush but the floor: along the cuts from either "
        "end (nothing hit; from the far end every cut leaves its slab for later), and down across them to the floor "
        "from either end (the floor's leaf is the last the walk reaches): a point at 2047/4096 of the way, a standing "
        "box at 1279/4096 (its bottom 24 below the point)",
        chain(),
        [
            Query(trace(near, far), q.nohit(far)),
            Query(trace(far, near), q.nohit(near)),
            Query(trace(near, far, stand), q.nohit(far)),
            Query(trace(far, near, stand), q.nohit(near)),
            Query(trace(near, far_low), {**floor_hit, "fr": fr(2047, 4096)}),
            Query(trace(far, near_low), {**floor_hit, "fr": fr(2047, 4096)}),
            Query(trace(near, far_low, stand), {**floor_hit, "fr": fr(1279, 4096)}),
            Query(trace(far, near_low, stand), {**floor_hit, "fr": fr(1279, 4096)}),
            Query(trace((128, 128, 64), (128, 128, 64), ((-120, -16, -16), (120, 16, 16))), q.nohit((128, 128, 64))),
            # across most of the slabs and into the floor: the floor's leaf comes after every slab the box spans,
            # past the 1,024 leaves the position test lists, so the box is not found in the floor
            Query(trace((128, 128, 8), (128, 128, 8), ((-120, -16, -16), (120, 16, 16))), q.nohit((128, 128, 8))),
            Query(trace((128, 128, 8), (128, 128, 8), ((-8, -16, -16), (8, 16, 16))), inside((128, 128, 8), 1)),
        ],
    )


DEEP = 131072  # the cuts of gen_deep: a tree whose walks need a stack far deeper than a call stack holds


def deep_cases() -> Iterator[Case]:
    b = chain(DEEP)
    world = cmoracle.brushes(b)
    stand = ((-16, -16, -24), (16, 16, 32))
    near, far = (0.5, 128, 64), (255.5, 128, 64)
    near_low, far_low = (0.5, 128, -64), (255.5, 128, -64)

    def floor_hit(start: Vec, end: Vec, box: tuple[Vec, Vec] = ((0, 0, 0), (0, 0, 0))) -> Query:
        """a sweep down to the floor's brush, the one brush of the map, at the fraction the clip of the brush alone
        gives (its leaf, the solid one, has no bounds the oracle's trace could cull it by)"""
        (floor,) = world
        fraction = cmoracle.clip(floor, start, end, box)[0]
        return Query(trace(start, end, box), {"ss": "0", "ct": "1"}, near={"fr": ((fraction,), F)})

    yield ctrace(
        "cm.trace.deep_tree",
        "CM-TR-B1",
        f"the room cut by {DEEP} planes (gen_deep): sweeps along the cuts and down to the floor from either end (from "
        "the far end every cut leaves its slab for later), across them at the far end (one path, nothing left for "
        "later) and across them with a box that spans a thousand slabs; position tests; the leaves of boxes across "
        "many slabs, across all of them and across the floor; the head node test of the whole tree",
        b,
        [
            Query(trace(near, far), q.nohit(far)),
            Query(trace(far, near), q.nohit(near)),
            Query(trace(near, far, stand), q.nohit(far)),
            Query(trace(far, near, stand), q.nohit(near)),
            floor_hit(near, far_low),
            floor_hit(far, near_low),
            floor_hit(near, far_low, stand),
            floor_hit(far, near_low, stand),
            Query(trace((255.5, 8, 64), (255.5, 248, 64)), q.nohit((255.5, 248, 64))),
            Query(trace((128, 8, 64), (128, 248, 64), ((-1, -1, -1), (1, 1, 1))), q.nohit((128, 248, 64))),
            Query(trace((128, 128, 64), (128, 128, 64), ((-120, -16, -16), (120, 16, 16))), q.nohit((128, 128, 64))),
            # into the floor, but the 1,024 leaves the position test lists are slabs (a unit holds 512, and the test
            # widens the box by a unit each way): the floor's leaf comes after them, so the box is not found in it
            Query(trace((250, 128, 8), (250, 128, 8), ((-1, -16, -16), (1, 16, 16))), q.nohit((250, 128, 8))),
            Query(q.leafs(*chain_box(254.0, 255.0), n=1100), chain_leafs(b, 254.0, 255.0, 1100)),
            Query(q.leafs(*chain_box(0.25, 255.75), n=1100), chain_leafs(b, 0.25, 255.75, 1100)),
            Query(
                q.leafs(*chain_box(255.0, 255.5, floor=True), n=1100), chain_leafs(b, 255.0, 255.5, 1100, floor=True)
            ),
            Query("hvis 0 00", {"vis": "0"}),
            Query("hvis 0 01", {"vis": "1"}),
            Query(f"hvis {WALLS + DEEP - 1} 00", {"vis": "0"}),
        ],
    )


def cases() -> Iterator[Case]:
    yield from wedge_cases()
    yield from split_cases()
    yield from quirk_cases()
    yield from many_cases()
    yield from chain_cases()
    yield from deep_cases()
