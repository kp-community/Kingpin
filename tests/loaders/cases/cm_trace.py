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
"""cm_trace.py: CM_BoxTrace, CM_PointContents and the head nodes of the world and of two models, on the room of
formats/cmworld.py (read its description first), every answer worked out by hand.

How the answers are worked out. A brush side is a plane n.p = dist; a point is d = n.p - dist from it, and a box's
plane is moved out by the box's corner on that side (dist - n.ofs, ofs = maxs where the normal is negative, else
mins). A sweep from d1 to d2 enters at f = (d1 - 1/32) / (d1 - d2): the engine stops 1/32 unit before the face. Every
sweep here is axial, starts at a multiple of 1/32 and has d1 - d2 a power of two, so f is a ratio of whole numbers
over a power of two and every answer is exact in a float (fr(8191, 16384) is that ratio's float; the end point is
start + f * (end - start), written as the decimal it is). The comment of each case says which numbers they are. A
trace that hits nothing answers fraction 1 and the end point, with no plane, no contents and the null surface; a trace
that starts inside a brush answers start solid, and a sweep that starts and ends inside answers all solid with
fraction 1 (a position test, start == end, answers fraction 0 and the brush's contents)."""

from collections.abc import Iterator, Sequence
from dataclasses import replace

from loaders.cases import Case, Query, ctrace
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
ALL = -1
SOLID_MASK = 3  # MASK_SOLID: solid and window
PLAYER = 0x2010003  # MASK_PLAYERSOLID
MONSTER = 0x2020003  # MASK_MONSTERSOLID
SHOT = 0x6000003  # MASK_SHOT
WATER = 0x38  # MASK_WATER
OPAQUE = 0x19  # MASK_OPAQUE
BOX = ((-16, -16, -16), (16, 16, 16))
PLAYER_BOX = ((-16, -16, -24), (16, 16, 48))
POINT = ((0, 0, 0), (0, 0, 0))
# the sides of a box brush: the plane's normal, its type (the axis), and the sign bits of the normal
FACE = {
    "px": ((1, 0, 0), 0, 0),
    "nx": ((-1, 0, 0), 0, 1),
    "py": ((0, 1, 0), 1, 0),
    "ny": ((0, -1, 0), 1, 2),
    "pz": ((0, 0, 1), 2, 0),
    "nz": ((0, 0, -1), 2, 4),
}


def fr(num: int, den: int) -> str:
    """the float num/den (den a power of two), as the answer's word"""
    return q.bits(num / den)


def trace(
    start: Vec,
    end: Vec,
    box: tuple[Vec, Vec] = POINT,
    *,
    mask: int = ALL,
    head: str = "world",
    org: Vec | None = None,
    ang: Vec | None = None,
) -> str:
    """a trace of the box from start to end under a head node (a transformed trace when an origin or angles are
    given)"""
    return q.trace(start, end, box[0], box[1], head=head, mask=mask, org=org, ang=ang)


def hit(
    f: str,
    end: Vec,
    face: tuple[str, float],
    surface: tuple[str, int, int] | None,
    contents: int,
    *,
    ss: int = 0,
    plane: tuple[int, int] | None = None,
) -> dict[str, str]:
    """the answer of a trace that hits a brush's `face` (its side and its plane's distance): fraction f, the end point,
    the plane (plane: its type and sign bits where they are not those of an ordinary brush's plane), the surface
    (name, flags, value; None: the null surface) and the brush's contents"""
    side, dist = face
    normal, ptype, signbits = FACE[side]
    if plane is not None:
        ptype, signbits = plane
    name, flags, value = surface or ("", 0, 0)
    return {
        "ss": str(ss),
        "as": "0",
        "fr": f,
        "end": q.vbits(*end),
        "pn": q.vbits(*normal),
        "pd": q.bits(dist),
        "pt": str(ptype),
        "ps": str(signbits),
        "pr": "0000:0:0:0000",
        "sn": name[:15],  # the surface's name is cut at 15 characters
        "sf": f"{flags:x}",
        "sv": str(value),
        "ct": f"{contents:x}",
        "ent": "0",
    }


def inside(end: Vec, contents: int) -> dict[str, str]:
    """a position test that is in a brush: start solid and all solid, fraction 0, the brush's contents, no plane"""
    got = q.nohit(end)
    got.update({"ss": "1", "as": "1", "fr": q.bits(0.0), "ct": f"{contents:x}"})
    return got


def stuck(end: Vec, *, all_solid: int) -> dict[str, str]:
    """a sweep that starts inside a brush: start solid, fraction 1, the end point, nothing else (all_solid: it ends
    inside)"""
    got = q.nohit(end)
    got.update({"ss": "1", "as": str(all_solid)})
    return got


def surfaces(tag: str) -> dict[str, tuple[str, int, int]]:
    return {s: (f"t2/{tag}_{s}", 0, 0) for s in w.SIDES}


S = surfaces("s")
S["px"] = ("t2/s_px", w.SURF_METAL, 7)
S["nx"] = ("t2/s_nx", w.SURF_WOOD, 0)
S["py"] = ("t2/s_py", w.SURF_SPECULAR, 100)
S["pz"] = ("t2/s_pz", w.SURF_METAL | w.SURF_SPECULAR, 3)
S["nz"] = ("", 0, 0)  # texinfo -1


def lined(pairs: Sequence[tuple[str, Query]]) -> list[Query]:
    """the queries of (line, answer) pairs, where the answer is a Query made without its line"""
    return [replace(got, line=line) for line, got in pairs]


def room_case(name: str, part: str, doc: str, queries: list[Query]) -> Case:
    return ctrace(name, part, doc, w.room(), queries)


def position_cases() -> Iterator[Case]:
    yield room_case(
        "cm.trace.position_test",
        "CM-TR-A1",
        "start == end: inside s (a point, a box, a point on its -x face: touching counts as inside), 1/32 outside it "
        "(a point, and a box that touches it only if it were 1/32 closer), in water with a mask that has no water, in "
        "empty space, in the void (no brush there), in the floor slab",
        [
            Query(trace((320, 0, 0), (320, 0, 0)), inside((320, 0, 0), 1)),
            Query(trace((320, 0, 0), (320, 0, 0), BOX), inside((320, 0, 0), 1)),
            Query(trace((256, 0, 0), (256, 0, 0)), inside((256, 0, 0), 1)),
            Query(trace((255.96875, 0, 0), (255.96875, 0, 0)), q.nohit((255.96875, 0, 0))),
            Query(trace((240, 0, 0), (240, 0, 0), BOX), inside((240, 0, 0), 1)),
            Query(trace((239.96875, 0, 0), (239.96875, 0, 0), BOX), q.nohit((239.96875, 0, 0))),
            Query(trace((-320, 0, 0), (-320, 0, 0), mask=SOLID_MASK), q.nohit((-320, 0, 0))),
            Query(trace((-320, 0, 0), (-320, 0, 0)), inside((-320, 0, 0), 0x80020)),
            Query(trace((0, 0, 0), (0, 0, 0)), q.nohit((0, 0, 0))),
            Query(trace((0, 0, -700), (0, 0, -700)), q.nohit((0, 0, -700))),
            Query(trace((0, 0, -540), (0, 0, -540)), inside((0, 0, -540), 1)),
        ],
    )
    yield room_case(
        "cm.trace.point_sweep",
        "CM-TR-A2",
        "point sweeps (all of mins and maxs zero) in the lane y = 16: along x at s's -x face, and diagonally in x "
        "and y",
        [
            Query(
                trace((192, 16, 0), (448, 16, 0)),
                hit(fr(2047, 8192), (255.96875, 16, 0), ("nx", -256), S["nx"], 1),
            ),
            # from (192, -96) with a step of 256 in x and y: -x is entered at 1/4 - 1/8192 (d1 = 64, d1 - d2 = 256) and
            # the -y plane earlier, the +y plane left later, so -x is the hit; y there is -96 + 63.96875
            Query(
                trace((192, -96, 0), (448, 160, 0)),
                hit(fr(2047, 8192), (255.96875, -32.03125, 0), ("nx", -256), S["nx"], 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.symmetric_box",
        "CM-TR-A3",
        "a box of -16..16 on s's -x and +x faces: the box's corner moves the plane 16 units out",
        [
            # -x: dist -256 - (16 * -1) = -240, d1 = 240 - 192 = 48, d1 - d2 = 256
            Query(
                trace((192, 0, 0), (448, 0, 0), BOX),
                hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            # +x: dist 384 - (-16 * 1) = 400, d1 = 448 - 400 = 48
            Query(
                trace((448, 0, 0), (192, 0, 0), BOX),
                hit(fr(1535, 8192), (400.03125, 0, 0), ("px", 384), S["px"], 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.player_box",
        "CM-TR-A4",
        "the player's box, -16 -16 -24 to 16 16 48: each plane takes the corner on its side, so s's top plane moves up "
        "by 24 and its bottom plane down by 48",
        [
            Query(
                trace((192, 0, 0), (448, 0, 0), PLAYER_BOX),
                hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            # top: dist 64 - (-24 * 1) = 88, d1 = 192 - 88 = 104
            Query(
                trace((320, 0, 192), (320, 0, -64), PLAYER_BOX),
                hit(fr(3327, 8192), (320, 0, 88.03125), ("pz", 64), S["pz"], 1),
            ),
            # bottom (no surface): dist 64 - (48 * -1) = 112, d1 = 192 - 112 = 80
            Query(
                trace((320, 0, -192), (320, 0, 64), PLAYER_BOX),
                hit(fr(2559, 8192), (320, 0, -112.03125), ("nz", 64), S["nz"], 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.degenerate_box",
        "CM-TR-A5",
        "a box that is not a point but has no size: mins == maxs = 8 (a point 8 units off the path), and a flat box "
        "with no thickness in z",
        [
            # -x: dist -256 - (8 * -1) = -248, d1 = 248 - 192 = 56
            Query(
                trace((192, 0, 0), (448, 0, 0), ((8, 8, 8), (8, 8, 8))),
                hit(fr(1791, 8192), (247.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            Query(
                trace((192, 0, 0), (448, 0, 0), ((-16, -16, 0), (16, 16, 0))),
                hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
        ],
    )


def extent_cases() -> Iterator[Case]:
    lane = ((192, 0, 0), (448, 0, 0))
    nx = ("nx", -256)
    # the -x plane takes the box's maxs.x: with 8 it is d1 = 248 - 192 = 56, with 16 d1 = 48, with 0 d1 = 64
    near8 = hit(fr(1791, 8192), (247.96875, 0, 0), nx, S["nx"], 1)
    at0 = hit(fr(2047, 8192), (255.96875, 0, 0), nx, S["nx"], 1)
    at16 = hit(fr(1535, 8192), (239.96875, 0, 0), nx, S["nx"], 1)
    boxes = [
        (((-32, -32, -32), (8, 8, 8)), near8),
        (((-16, 0, 0), (0, 0, 0)), at0),
        (((0, -16, 0), (0, 0, 0)), at0),
        (((0, 0, -16), (0, 0, 0)), at0),
        (((0, 0, 0), (16, 0, 0)), at16),
        (((0, 0, 0), (0, 16, 0)), at0),
        (((0, 0, 0), (0, 0, 16)), at0),
    ]
    yield room_case(
        "cm.trace.box_extents",
        "CM-TR-A4",
        "boxes that are not symmetric: mins -32 and maxs 8 (the larger side, 32, is each axis's extent for the node "
        "planes), and boxes with one of the six numbers not zero and the rest zero (not a point); the -x plane takes "
        "the box's maxs.x",
        [Query(trace(*lane, box), got) for box, got in boxes],
    )


def sweep_cases() -> Iterator[Case]:
    yield room_case(
        "cm.trace.long_sweep",
        "CM-TR-A7",
        "sweeps of 1024 units across the room, through many nodes and leaves: the first brush they meet is hit (water, "
        "then the ladder brush with a solid mask), and one 100 units off the lane hits nothing",
        [
            # -x face of w at -384: d1 = 496 - 384 = 112, d1 - d2 = 1024
            Query(
                trace((-496, 0, 0), (528, 0, 0)),
                hit(fr(3583, 32768), (-384.03125, 0, 0), ("nx", 384), ("t2/w_nx", 0, 0), 0x80020),
            ),
            # solid and window only: l's -x face at -224: d1 = 496 - 224 = 272
            Query(
                trace((-496, 0, 0), (528, 0, 0), mask=SOLID_MASK),
                hit(fr(8703, 32768), (-224.03125, 0, 0), ("nx", 224), ("t2/l_nx", 0, 0), 0x20000001),
            ),
            Query(trace((-496, 100, 0), (16, 100, 0)), q.nohit((16, 100, 0))),
        ],
    )


def empty_cases() -> Iterator[Case]:
    yield room_case(
        "cm.trace.empty_space",
        "CM-TR-B1",
        "start and end in empty space: fraction 1, the end point, no plane, the null surface, no contents",
        [
            Query(trace((0, 0, 0), (16, 0, 0)), q.nohit((16, 0, 0))),
            Query(trace((0, 0, 0), (8, 0, 0), BOX), q.nohit((8, 0, 0))),
            Query(trace((-8, -8, 400), (-8, 8, 400)), q.nohit((-8, 8, 400))),
        ],
    )
    yield room_case(
        "cm.trace.into_brush",
        "CM-TR-B2",
        "start outside s and end inside it: the hit is on its -x face",
        [
            Query(
                trace((192, 0, 0), (320, 0, 0)),
                hit(fr(2047, 4096), (255.96875, 0, 0), ("nx", -256), S["nx"], 1),
            )
        ],
    )
    yield room_case(
        "cm.trace.out_of_brush",
        "CM-TR-B3",
        "start inside s and end outside: start solid, not all solid, fraction 1, the end point, no contents",
        [Query(trace((320, 0, 0), (448, 0, 0)), stuck((448, 0, 0), all_solid=0))],
    )
    yield room_case(
        "cm.trace.inside_brush",
        "CM-TR-B4",
        "start and end inside s: start solid and all solid, and fraction 1 with no contents (a position test has "
        "fraction 0 and the contents)",
        [Query(trace((300, 0, 0), (340, 0, 0)), stuck((340, 0, 0), all_solid=1))],
    )
    yield room_case(
        "cm.trace.start_inside_hit_other",
        "CM-TR-B5",
        "start inside x (solid, bit 31) and sweep out of it into a (alpha): start solid, and the hit is on a's -x face",
        [
            # a's -x face at 128: d1 = 128 - 40 = 88, d1 - d2 = 512
            Query(
                trace((40, 0, 0), (552, 0, 0)),
                hit(fr(2815, 16384), (127.96875, 0, 0), ("nx", -128), ("t2/a_nx", 0, 0), 0x80, ss=1),
            )
        ],
    )
    yield room_case(
        "cm.trace.void",
        "CM-TR-B8",
        "start in the void outside the shell (leaf 0 has no brushes): the sweep passes through the void and hits the "
        "floor slab's and the -x wall slab's outer faces",
        [
            # the floor slab's bottom face at z = -576: d1 = 704 - 576 = 128, d1 - d2 = 256
            Query(
                trace((0, 0, -704), (0, 0, -448)),
                hit(fr(4095, 8192), (0, 0, -576.03125), ("nz", 576), ("t2/fl_nz", 0, 0), 1),
            ),
            Query(
                trace((-704, 0, 0), (-448, 0, 0)),
                hit(fr(4095, 8192), (-576.03125, 0, 0), ("nx", 576), ("t2/wnx_nx", 0, 0), 1),
            ),
        ],
    )


def face_cases() -> Iterator[Case]:
    """each of s's six sides, a point and a box of -16..16; the lane is x = 320 (y and z) and y = z = 0 (x)"""
    lanes: dict[str, tuple[Vec, Vec, float]] = {
        # side: (start, end, the plane's distance)
        "nx": ((192, 0, 0), (448, 0, 0), -256),
        "px": ((448, 0, 0), (192, 0, 0), 384),
        "ny": ((320, -192, 0), (320, 64, 0), 64),
        "py": ((320, 192, 0), (320, -64, 0), 64),
        "nz": ((320, 0, -192), (320, 0, 64), 64),
        "pz": ((320, 0, 192), (320, 0, -64), 64),
    }
    # the end point of each: the plane, 1/32 short of it (a point), and 16 + 1/32 short of it (the box's corner first)
    stops = {
        "nx": ((255.96875, 0, 0), (239.96875, 0, 0)),
        "px": ((384.03125, 0, 0), (400.03125, 0, 0)),
        "ny": ((320, -64.03125, 0), (320, -80.03125, 0)),
        "py": ((320, 64.03125, 0), (320, 80.03125, 0)),
        "nz": ((320, 0, -64.03125), (320, 0, -80.03125)),
        "pz": ((320, 0, 64.03125), (320, 0, 80.03125)),
    }
    for side, (start, end, dist) in lanes.items():
        point_end, box_end = stops[side]
        # a point: d1 = 64 (x) or 128 (y, z) and d1 - d2 = 256; a box: 48 (x) or 112 (y, z)
        point_f = fr(2047, 8192) if side in ("nx", "px") else fr(4095, 8192)
        box_f = fr(1535, 8192) if side in ("nx", "px") else fr(3583, 8192)
        yield room_case(
            f"cm.trace.face_{side}",
            "CM-TR-C1",
            f"s's {side} face, a point and a box of -16..16, perpendicular to the face",
            [
                Query(trace(start, end), hit(point_f, point_end, (side, dist), S[side], 1)),
                Query(trace(start, end, BOX), hit(box_f, box_end, (side, dist), S[side], 1)),
            ],
        )
    yield room_case(
        "cm.trace.oblique",
        "CM-TR-C2",
        "an oblique sweep (256 in x and y) onto s's -x face: a point and a box of -16..16; the -y plane is entered "
        "earlier and the +y plane left later, so -x is the hit",
        [
            Query(
                trace((192, -96, 0), (448, 160, 0)),
                hit(fr(2047, 8192), (255.96875, -32.03125, 0), ("nx", -256), S["nx"], 1),
            ),
            Query(
                trace((192, -96, 0), (448, 160, 0), BOX),
                hit(fr(1535, 8192), (239.96875, -48.03125, 0), ("nx", -256), S["nx"], 1),
            ),
            # this one leaves through +x (at 0.75) before +y (at 0.8): the later of the two leaves does not replace the
            # first; the hit is at d1 = 64 on the -x face and y = -64 + 160 * 2047 / 8192
            Query(
                trace((192, -64, 0), (448, 96, 0)),
                hit(fr(2047, 8192), (255.96875, -24.01953125, 0), ("nx", -256), S["nx"], 1),
            ),
        ],
    )


def contents_cases() -> Iterator[Case]:
    start = (-192, 0, 0)
    end = (832, 0, 0)
    yield room_case(
        "cm.trace.leaf_matches_brush_does_not",
        "CM-TR-D2",
        "a leaf of contents solid + playerclip that lists q1 (solid) and q2 (playerclip): a sweep along q2 with the "
        "solid mask enters the leaf but skips q2; with the playerclip mask q2 is hit",
        [
            Query(trace((-64, 352, 0), (192, 352, 0), mask=w.SOLID), q.nohit((192, 352, 0))),
            # q2's -x face at 0: d1 = 64, d1 - d2 = 256
            Query(
                trace((-64, 352, 0), (192, 352, 0), mask=w.PLAYERCLIP),
                hit(fr(2047, 8192), (-0.03125, 352, 0), ("nx", 0), ("t2/q2_nx", 0, 0), w.PLAYERCLIP),
            ),
        ],
    )
    yield room_case(
        "cm.trace.contents_bits",
        "CM-TR-D3",
        "the hit's contents are all the brush's bits: solid + ladder, water + current, solid + bit 31",
        [
            # l's -x face at -224: d1 = 240 - 224 = 16
            Query(
                trace((-240, 0, 0), (16, 0, 0)),
                hit(fr(511, 8192), (-224.03125, 0, 0), ("nx", 224), ("t2/l_nx", 0, 0), 0x20000001),
            ),
            # w's -x face at -384: d1 = 448 - 384 = 64
            Query(
                trace((-448, 0, 0), (-192, 0, 0)),
                hit(fr(2047, 8192), (-384.03125, 0, 0), ("nx", 384), ("t2/w_nx", 0, 0), 0x80020),
            ),
            # x's -x face at 32: d1 = 32
            Query(
                trace((0, 0, 0), (256, 0, 0)),
                hit(fr(1023, 8192), (31.96875, 0, 0), ("nx", -32), ("t2/x_nx", 0, 0), 0x80000001),
            ),
        ],
    )
    # from x = -192 with a step of 1024, the face of the first brush each mask has (d1: the distance to it)
    p_hit = hit(fr(2047, 32768), (-128.03125, 0, 0), ("nx", 128), ("t2/p_nx", 0, 0), w.PLAYERCLIP)  # d1 = 64
    m_hit = hit(fr(4095, 32768), (-64.03125, 0, 0), ("nx", 64), ("t2/m_nx", 0, 0), w.MONSTERCLIP)  # d1 = 128
    x_hit = hit(fr(7167, 32768), (31.96875, 0, 0), ("nx", -32), ("t2/x_nx", 0, 0), 0x80000001)  # d1 = 224
    queries = [
        Query(trace(start, end, mask=PLAYER), p_hit),
        Query(trace(start, end, mask=MONSTER), m_hit),
        Query(trace(start, end, mask=SHOT), x_hit),
        Query(trace(start, end, mask=OPAQUE), x_hit),
        Query(trace(start, end, mask=SOLID_MASK), x_hit),
        Query(trace(start, end, mask=ALL), p_hit),
    ]
    # from x = -512 + 16 the first brush is w; the water mask sees only it
    queries.append(
        Query(
            trace((-496, 0, 0), (528, 0, 0), mask=WATER),
            hit(fr(3583, 32768), (-384.03125, 0, 0), ("nx", 384), ("t2/w_nx", 0, 0), 0x80020),
        )
    )
    queries.append(Query(trace(start, end, mask=0), q.nohit(end)))
    yield room_case(
        "cm.trace.masks",
        "CM-TR-D4",
        "the game's masks on one sweep along the lane from x = -192: each stops at the first brush whose contents it "
        "has (playerclip, monsterclip, a solid with bit 31), water from the wall, mask 0 hits nothing",
        queries,
    )
    yield room_case(
        "cm.trace.alpha",
        "CM-TR-D5",
        "Kingpin's alpha contents (a fence, a): the solid and shot masks pass through it, the all mask and its own bit "
        "stop at it",
        [
            # s's -x face: d1 = 256 - 100 = 156, d1 - d2 = 256
            Query(
                trace((100, 0, 0), (356, 0, 0), mask=SOLID_MASK),
                hit(fr(4991, 8192), (255.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            Query(
                trace((100, 0, 0), (356, 0, 0), mask=SHOT),
                hit(fr(4991, 8192), (255.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            # a's -x face at 128: d1 = 28
            Query(
                trace((100, 0, 0), (356, 0, 0), mask=ALL),
                hit(fr(895, 8192), (127.96875, 0, 0), ("nx", -128), ("t2/a_nx", 0, 0), 0x80),
            ),
            Query(
                trace((100, 0, 0), (356, 0, 0), mask=w.ALPHA),
                hit(fr(895, 8192), (127.96875, 0, 0), ("nx", -128), ("t2/a_nx", 0, 0), 0x80),
            ),
        ],
    )


def surface_cases() -> Iterator[Case]:
    n = {s: f"t2/n_{s}_" for s in ("px", "nx", "py", "ny")}
    names = {
        "px": n["px"] + "a" * 8,  # 16 characters
        "nx": n["nx"] + "a" * 7,  # 15
        "py": n["py"] + "a" * 24,  # 32
        "ny": n["ny"] + "a" * 23,  # 31
    }
    yield room_case(
        "cm.trace.surfaces",
        "CM-TR-D6",
        "the surface of a hit: s's flags and values (metal, wood, specular, metal + specular) in a lane off the "
        "centre, the null surface of a side with texinfo -1, and names of 15, 16, 31 and 32 characters cut to 15",
        [
            Query(
                trace((448, 32, 32), (192, 32, 32)),
                hit(fr(2047, 8192), (384.03125, 32, 32), ("px", 384), S["px"], 1),
            ),
            Query(
                trace((192, -32, 32), (448, -32, 32)),
                hit(fr(2047, 8192), (255.96875, -32, 32), ("nx", -256), S["nx"], 1),
            ),
            Query(
                trace((288, 192, -16), (288, -64, -16)),
                hit(fr(4095, 8192), (288, 64.03125, -16), ("py", 64), S["py"], 1),
            ),
            Query(
                trace((352, -16, 192), (352, -16, -64)),
                hit(fr(4095, 8192), (352, -16, 64.03125), ("pz", 64), S["pz"], 1),
            ),
            Query(
                trace((352, -16, -192), (352, -16, 64)),
                hit(fr(4095, 8192), (352, -16, -64.03125), ("nz", 64), S["nz"], 1),
            ),
            # n is x -32..32, y 128..192: its -x face (15 characters), +x (16), -y (31), +y (32)
            Query(
                trace((-96, 160, 0), (160, 160, 0)),
                hit(fr(2047, 8192), (-32.03125, 160, 0), ("nx", 32), (names["nx"], 0, 0), 1),
            ),
            Query(
                trace((160, 160, 0), (-96, 160, 0)),
                hit(fr(4095, 8192), (32.03125, 160, 0), ("px", 32), (names["px"], 0, 0), 1),
            ),
            Query(
                trace((-8, 64, 0), (-8, 320, 0)),
                hit(fr(2047, 8192), (-8, 127.96875, 0), ("ny", -128), (names["ny"], 0, 0), 1),
            ),
            Query(
                trace((-8, 320, 0), (-8, 64, 0)),
                hit(fr(4095, 8192), (-8, 192.03125, 0), ("py", 192), (names["py"], 0, 0), 1),
            ),
        ],
    )


def head_cases() -> Iterator[Case]:
    root = w.room().models[0].headnode
    yield room_case(
        "cm.trace.head_world",
        "CM-TR-E1",
        "the world's head node by its number: the same answer as head=world",
        [
            Query(
                trace((192, 0, 0), (448, 0, 0), head=str(root)),
                hit(fr(2047, 8192), (255.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            Query(trace((0, 0, 0), (16, 0, 0), head=str(root)), q.nohit((16, 0, 0))),
        ],
    )
    yield room_case(
        "cm.trace.head_model",
        "CM-TR-E2",
        "the head node of an inline model, untransformed: the door *1 (a node chain of its own, in its own frame) and "
        "*2 (a leaf, whose brush is a cube of 32)",
        [
            # d's -x face at -32: d1 = 96 - 32 = 64
            Query(
                trace((-96, 0, 0), (160, 0, 0), head="model:1"),
                hit(fr(2047, 8192), (-32.03125, 0, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            # +y face at 8: d1 = 64 - 8 = 56
            Query(
                trace((0, 64, 0), (0, -192, 0), head="model:1"),
                hit(fr(1791, 8192), (0, 8.03125, 0), ("py", 8), ("t2/d_py", 0, 0), 1),
            ),
            # a box: -x face moved out to 48, d1 = 96 - 48 = 48
            Query(
                trace((-96, 0, 0), (160, 0, 0), BOX, head="model:1"),
                hit(fr(1535, 8192), (-48.03125, 0, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            Query(trace((-96, 0, 0), (160, 0, 0), mask=w.PLAYERCLIP, head="model:1"), q.nohit((160, 0, 0))),
            # *2 is a leaf: the cube's -x face at -16, d1 = 64 - 16 = 48, d1 - d2 = 128
            Query(
                trace((-64, 0, 0), (64, 0, 0), head="model:2"),
                hit(fr(1535, 4096), (-16.03125, 0, 0), ("nx", 16), ("t2/c_nx", 0, 0), 1),
            ),
        ],
    )


def point_cases() -> Iterator[Case]:
    inside_at = {
        "s": ((320, 0, 0), 1),
        "w": ((-320, 0, 0), 0x80020),
        "a": ((136, 0, 0), 0x80),
        "p": ((-120, 0, 0), 0x10000),
        "m": ((-56, 0, 0), 0x20000),
        "l": ((-216, 0, 0), 0x20000001),
        "x": ((40, 0, 0), 0x80000001),
    }
    queries = [Query(q.point(p), {"ct": f"{c:x}"}) for p, c in inside_at.values()]
    queries += [
        Query(q.point((0, 0, 0)), {"ct": "0"}),
        Query(q.point((0, 0, -700)), {"ct": "1"}),  # the void: leaf 0 is solid
        Query(q.point((0, 0, -540)), {"ct": "1"}),  # the floor slab
    ]
    yield room_case(
        "cm.pc.contents",
        "CM-PC-1",
        "the contents of a point in each of the room's brushes (the leaf's contents), in empty space, in the void "
        "outside the shell (solid) and in the floor slab",
        queries,
    )
    yield room_case(
        "cm.pc.node_plane",
        "CM-PC-2",
        "a point on a node plane is on its front side (x >= the plane's distance, for the axial planes the engine "
        "finds its side from): s's -x face is the node plane x = 256 with s in front of it, so a point on it is in s "
        "and one 1/1024 before it is in empty space; s's +x face is the plane x = 384 with s behind it, so a point on "
        "it is in empty space and one 1/1024 before it is in s; the door has its own tree",
        [
            Query(q.point((256, 0, 0)), {"ct": "1"}),
            Query(q.point((256.0009765625, 0, 0)), {"ct": "1"}),
            Query(q.point((255.9990234375, 0, 0)), {"ct": "0"}),
            Query(q.point((384, 0, 0)), {"ct": "0"}),
            Query(q.point((383.9990234375, 0, 0)), {"ct": "1"}),
            Query(q.point((0, 0, 0), head="model:1"), {"ct": "1"}),
            Query(q.point((0, 16, 0), head="model:1"), {"ct": "0"}),
        ],
    )


def short_cases() -> Iterator[Case]:
    yield room_case(
        "cm.trace.very_short",
        "CM-TR-A6",
        "sweeps shorter than the 1/32 the engine stops short by, from 1/64 outside s's -x face: one that would enter "
        "at a fraction between -1 and 0 (here -2/3: the hit is at fraction 0) and one that enters at exactly -1, "
        "which a point does not count (no hit: it ends on the face, as in Kingpin 1.21) and the standing box does "
        "(the hit is at fraction 0)",
        [
            # d1 = 1/64, d2 = -1/128: f = (1/64 - 1/32) / (3/128) = -2/3
            Query(
                trace((255.984375, 0, 0), (256.0078125, 0, 0)),
                hit(q.bits(0.0), (255.984375, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            # d1 = 1/64, d2 = 0: f = (1/64 - 1/32) / (1/64) = -1
            Query(trace((255.984375, 0, 0), (256, 0, 0)), q.nohit((256, 0, 0))),
            # the standing box, its +x side 1/64 from the face: d1 = 1/64, d2 = 0, f = -1, clamped to 0
            Query(
                trace((239.984375, 0, 0), (240, 0, 0), PLAYER_BOX),
                hit(q.bits(0.0), (239.984375, 0, 0), ("nx", -256), S["nx"], 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.start_on_face",
        "CM-TR-B6",
        "start on s's -x face (d1 = 0 is not in front of it, so the start is inside s): moving in, moving out and "
        "moving along the face",
        [
            Query(trace((256, 0, 0), (320, 0, 0)), stuck((320, 0, 0), all_solid=1)),
            Query(trace((256, 0, 0), (192, 0, 0)), stuck((192, 0, 0), all_solid=0)),
            Query(trace((256, -32, 0), (256, 32, 0)), stuck((256, 32, 0), all_solid=1)),
        ],
    )
    yield room_case(
        "cm.trace.start_near_face",
        "CM-TR-B7",
        "start within 1/32 of s's -x face moving in: the hit is at fraction 0 (the fraction is clamped); 1/16 away the "
        "fraction is 1/2048 (d1 = 1/16, d1 - d2 = 64)",
        [
            # d1 = 1/64 and d1 - d2 = 64.015625 are not a power of two but the fraction is clamped to 0 anyway
            Query(
                trace((255.984375, 0, 0), (320, 0, 0)),
                hit(q.bits(0.0), (255.984375, 0, 0), ("nx", -256), S["nx"], 1),
            ),
            # end 319.9375: d2 = -63.9375, f = (1/16 - 1/32) / 64; the end point is 255.9375 + 64 f = 255.96875
            Query(
                trace((255.9375, 0, 0), (319.9375, 0, 0)),
                hit(fr(1, 2048), (255.96875, 0, 0), ("nx", -256), S["nx"], 1),
            ),
        ],
    )


def graze_cases() -> Iterator[Case]:
    yield room_case(
        "cm.trace.grazing",
        "CM-TR-C4",
        "a sweep along s's -x face's plane is inside s (d = 0 is not in front), 1/64 outside the face it is not "
        "blocked by it (d1 = d2 > 0 is completely in front), 1 unit outside the same",
        [
            Query(trace((256, -32, 0), (256, 32, 0)), stuck((256, 32, 0), all_solid=1)),
            Query(trace((255.984375, -32, 0), (255.984375, 32, 0)), q.nohit((255.984375, 32, 0))),
            Query(trace((255, -32, 0), (255, 32, 0)), q.nohit((255, 32, 0))),
        ],
    )
    yield room_case(
        "cm.trace.edge_corner",
        "CM-TR-C5",
        "a sweep across the edge x = 256, y = -64 of s (and its vertex x = 256, y = -64, z = -64): the -x and -y (and "
        "-z) planes are entered at the same fraction and the first of them, -x, is the hit (a side must be strictly "
        "later to replace it)",
        [
            # -x and -y: d1 = 64 and d1 - d2 = 128, f = (64 - 1/32) / 128
            Query(
                trace((192, -128, 0), (320, 0, 0)),
                hit(fr(2047, 4096), (255.96875, -64.03125, 0), ("nx", -256), S["nx"], 1),
            ),
            Query(
                trace((192, -128, -128), (320, 0, 0)),
                hit(fr(2047, 4096), (255.96875, -64.03125, -64.03125), ("nx", -256), S["nx"], 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.corner_miss",
        "CM-TR-C6",
        "a sweep that passes s's corner outside: it leaves the -y plane (at 0.06) before it enters the -x plane (at "
        "0.5), so it misses",
        [Query(trace((192, -56, 0), (320, -184, 0)), q.nohit((320, -184, 0)))],
    )
    yield room_case(
        "cm.trace.corner_miss_in_leaf",
        "CM-TR-C6",
        "a sweep through the leaf that q1 and q2 share, past q1's corner: it would enter q1's +y plane (at 0.9998) "
        "after it leaves its +x plane (at 0.75), so q1 is missed; q2's +y face is hit (d1 = 64, d1 - d2 = 128)",
        [
            Query(
                trace((-32, 448, 0), (96, 320, 0)),
                hit(fr(2047, 4096), (31.96875, 384.03125, 0), ("py", 384), ("t2/q2_py", 0, 0), w.PLAYERCLIP),
            )
        ],
    )
    yield room_case(
        "cm.trace.node_planes",
        "CM-TR-C10",
        "box sweeps near the node plane x = 200 between a and s, none of them near a brush: parallel to it inside the "
        "box's offset, across it, ending 1/64 inside the offset, starting just inside the offset, and along it with "
        "the box wholly on one side",
        [
            Query(trace((200, -32, 0), (200, 32, 0), BOX), q.nohit((200, 32, 0))),
            Query(trace((190, 0, 0), (210, 0, 0), BOX), q.nohit((210, 0, 0))),
            Query(trace((190, 0, 0), (194, 0, 0), BOX), q.nohit((194, 0, 0))),
            Query(trace((194, 0, 0), (190, 0, 0), BOX), q.nohit((190, 0, 0))),
            Query(trace((215.984375, 0, 0), (230, 0, 0), BOX), q.nohit((230, 0, 0))),
            Query(trace((230, 0, 0), (215.984375, 0, 0), BOX), q.nohit((215.984375, 0, 0))),
            Query(trace((170, -32, 0), (170, 32, 0), BOX), q.nohit((170, 32, 0))),
            Query(trace((230, 0, 0), (250, 0, 0)), q.nohit((250, 0, 0))),
        ],
    )
    yield room_case(
        "cm.trace.hit_at_zero",
        "CM-TR-C13",
        "a hit at fraction 0 in the leaf q1 and q2 share, which lists q1 first: the leaf's brushes after the hit one "
        "are not looked at. A sweep from 1/64 outside q1's -x face; and one from inside q2, 1/64 above q1's +y face, "
        "down onto q1: q1 is hit at fraction 0 and q2 is passed over, so the trace does not start solid (looked at, q2 "
        "would make it)",
        [
            # d1 = 1/64, d2 = -63.984375, f = (1/64 - 1/32) / 64 = -1/4096, clamped to 0
            Query(
                trace((-0.015625, 288, 0), (63.984375, 288, 0)),
                hit(q.bits(0.0), (-0.015625, 288, 0), ("nx", 0), ("t2/q1_nx", 0, 0), 1),
            ),
            # q1's +y face at 320: d1 = 1/64, d2 = -63.984375, f = -1/4096, clamped to 0
            Query(
                trace((32, 320.015625, 0), (32, 256.015625, 0)),
                hit(q.bits(0.0), (32, 320.015625, 0), ("py", 320), ("t2/q1_py", 0, 0), 1),
            ),
        ],
    )
    yield room_case(
        "cm.trace.shallow_entry",
        "CM-TR-A6",
        "sweeps along s's -x face that start within 1/32 of it and go less than about 1/32 closer: the face's "
        "fraction is below -1. A point that ends inside s does not count the face and ends there, as in Kingpin 1.21 "
        "(a particle sliding along a floor slips under it); the standing box hits the face at fraction 0 (a box "
        "sliding along a wall does not end inside it). One that ends still in front of the face does not reach s's "
        "leaf and hits nothing, a point and the standing box alike",
        [
            # d1 = 1/128, d2 = -1/128: f = (1/128 - 1/32) / (1/64) = -3/2
            Query(trace((255.9921875, -32, 0), (256.0078125, 32, 0)), q.nohit((256.0078125, 32, 0))),
            # d1 = 1/64, d2 = 1/128: in front of the node plane x = 256 all the way
            Query(trace((255.984375, -32, 0), (255.9921875, 32, 0)), q.nohit((255.9921875, 32, 0))),
            # the standing box, its +x side 1/128 from the face: d1 = 1/128, d2 = -1/128, f = -3/2
            Query(
                trace((239.9921875, -32, 0), (240.0078125, 32, 0), PLAYER_BOX),
                hit(q.bits(0.0), (239.9921875, -32, 0), ("nx", -256), S["nx"], 1),
            ),
            # the first sweep's end is inside s
            Query(trace((256.0078125, 32, 0), (256.0078125, 32, 0)), inside((256.0078125, 32, 0), 1)),
            # the standing box ending 1/128 in front of the face: d1 = 1/64, d2 = 1/128
            Query(
                trace((239.984375, -32, 0), (239.9921875, 32, 0), PLAYER_BOX),
                q.nohit((239.9921875, 32, 0)),
            ),
        ],
    )


def hull_cases() -> Iterator[Case]:
    nodes = len(w.room().nodes)
    box = q.box((-16, -16, -16), (16, 16, 16))
    h = {"head": str(nodes)}
    # the hull's brush has 6 sides: +x is plane 0 (type 0), -x plane 3 (type 3, sign bits 0), and so on
    yield room_case(
        "cm.trace.box_hull",
        "CM-TR-E3",
        "the box hull of a box of -16..16: its head node is the map's node count; a sweep with a mask that has monster "
        "contents (the shot mask) hits it, one with the solid mask passes through; the planes of the -x, -y and -z "
        "faces have types 3, 4, 5 and sign bits 0; its surface is the null surface",
        [
            Query(box, h),
            Query(
                trace((-64, 0, 0), (64, 0, 0), mask=SHOT, head="box"),
                hit(fr(1535, 4096), (-16.03125, 0, 0), ("nx", 16), None, 0x2000000, plane=(3, 0)),
            ),
            Query(
                trace((64, 0, 0), (-64, 0, 0), mask=SHOT, head="box"),
                hit(fr(1535, 4096), (16.03125, 0, 0), ("px", 16), None, 0x2000000),
            ),
            Query(
                trace((0, -64, 0), (0, 64, 0), mask=SHOT, head="box"),
                hit(fr(1535, 4096), (0, -16.03125, 0), ("ny", 16), None, 0x2000000, plane=(4, 0)),
            ),
            Query(
                trace((0, 0, -64), (0, 0, 64), mask=SHOT, head="box"),
                hit(fr(1535, 4096), (0, 0, -16.03125), ("nz", 16), None, 0x2000000, plane=(5, 0)),
            ),
            Query(trace((-64, 0, 0), (64, 0, 0), mask=SOLID_MASK, head="box"), q.nohit((64, 0, 0))),
            Query(trace((0, 0, 0), (0, 0, 0), head="box"), inside((0, 0, 0), 0x2000000)),
        ],
    )
    yield room_case(
        "cm.pc.box_hull",
        "CM-PC-4",
        "the contents of a point in the box hull (the monster contents of its leaf), outside it (the empty leaf), and "
        "in a model's tree",
        [
            Query(box, h),
            Query(q.point((0, 0, 0), head="box"), {"ct": "2000000"}),
            Query(q.point((15.96875, 15.96875, -15.96875), head="box"), {"ct": "2000000"}),
            Query(q.point((16.03125, 0, 0), head="box"), {"ct": "0"}),
        ],
    )
    yield room_case(
        "cm.hb.head_node",
        "CM-HB-2",
        "the box hull as a head node: the node count again for another box, and a trace through the new box (the hull "
        "is the one shared structure, rewritten for each box)",
        [
            Query(q.box((-32, -8, -8), (32, 8, 8)), h),
            Query(
                trace((-64, 0, 0), (64, 0, 0), mask=SHOT, head="box"),
                hit(fr(1023, 4096), (-32.03125, 0, 0), ("nx", 32), None, 0x2000000, plane=(3, 0)),
            ),
        ],
    )
    yield room_case(
        "cm.trace.head_leaf",
        "CM-TR-E4",
        "a model whose head node is a leaf (*2, a cube of 32): the sweep goes straight to that leaf, and the position "
        "test tests the cube whatever the point (outside it nothing is hit)",
        [
            Query(
                trace((-64, 0, 0), (64, 0, 0), head="model:2"),
                hit(fr(1535, 4096), (-16.03125, 0, 0), ("nx", 16), ("t2/c_nx", 0, 0), 1),
            ),
            Query(trace((0, 0, 0), (0, 0, 0), head="model:2"), inside((0, 0, 0), 1)),
            Query(trace((0, 0, 40), (0, 0, 40), head="model:2"), q.nohit((0, 0, 40))),
        ],
    )
    yield room_case(
        "cm.bl.position_test_heads",
        "CM-BL-6",
        "the position test (start == end) under the head node of a model and under a leaf: inside and outside the door "
        "*1, inside and outside the cube of *2 (a leaf head node)",
        [
            Query(trace((0, 0, 0), (0, 0, 0), head="model:1"), inside((0, 0, 0), 1)),
            Query(trace((100, 0, 0), (100, 0, 0), head="model:1"), q.nohit((100, 0, 0))),
            Query(trace((0, 0, 0), (0, 0, 0), head="model:2"), inside((0, 0, 0), 1)),
            Query(trace((100, 0, 0), (100, 0, 0), head="model:2"), q.nohit((100, 0, 0))),
        ],
    )


def cases() -> Iterator[Case]:
    yield from position_cases()
    yield from sweep_cases()
    yield from empty_cases()
    yield from face_cases()
    yield from contents_cases()
    yield from surface_cases()
    yield from head_cases()
    yield from point_cases()
    yield from extent_cases()
    yield from short_cases()
    yield from graze_cases()
    yield from hull_cases()
