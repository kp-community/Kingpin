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
"""cm_otrace.py: CM_ShapeTrace and CM_TransformedShapeTrace for a turned box, a box with axes of its own swept through
the room, the wedge and the ramp of formats/cmworld.py (read their descriptions first).

How the answers are worked out. The box is mins..maxs along its three axes a0, a1, a2: its corners are
x a0 + y a1 + z a2 for x, y and z each its min or its max. The engine clips a brush by its own planes first, each moved
out by the box's reach along it (the least n.q over the box's corners q), and stops 1/32 unit before a plane as
cm_trace.py says. With the box's axes along the frame's, that reach is the box trace's corner pick, so those sweeps
answer as cm_trace's do, bit for bit. Where that pass hits the brush (or starts inside it), the planes that can
separate the box from the brush are clipped too: along each box axis, and along each box axis crossed with a brush
edge, both ways, each at the brush's greatest extent along it. A box swept past a brush's edge or corner is then let
through where the brush's planes alone would stop it; a hit's plane is the one entered last, a separating plane with
the surface of the side the first pass entered last. A sweep whose numbers are all whole numbers over powers of two (the
frame's axes, quarter turns) is worked out as in cm_trace.py; the others are near formats/cmoracle.py's otrace (the
brush's corners from every three of its planes, in double precision) within cm_trace2.py's tolerances."""

from collections.abc import Iterator, Sequence
from pathlib import Path

from loaders.cases import Answers, Case, Query, ctrace
from loaders.cases import cm_trace as box
from loaders.cases.cm_trace import BOX, PLAYER, SOLID_MASK, fr, hit, inside, stuck
from loaders.cases.cm_trace2 import POS, UNIT, F
from loaders.formats import bsp
from loaders.formats import cmgeom as geom
from loaders.formats import cmoracle as oracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
Axes = tuple[Vec, Vec, Vec]
ALL = -1
SHOT = 0x6000003  # MASK_SHOT
R45 = q.f32(0.70710678)  # the cosine and sine of 45 degrees, as a float
IDENTITY: Axes = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
YAW90: Axes = ((0, 1, 0), (-1, 0, 0), (0, 0, 1))  # a quarter turn about z: a0 along y, a1 along -x
YAW45: Axes = ((R45, R45, 0), (-R45, R45, 0), (0, 0, 1))
# the wedge's slope (normal 0.6 0 0.8) as a box's a2, a0 down the slope
DOWN_SLOPE: Axes = ((q.f32(0.8), 0, q.f32(-0.6)), (0, 1, 0), (q.f32(0.6), 0, q.f32(0.8)))
# the ramp's slope (normal -0.6 0 0.8) as a box's a2, a0 up the slope
UP_RAMP: Axes = ((q.f32(0.8), 0, q.f32(0.6)), (0, 1, 0), (q.f32(-0.6), 0, q.f32(0.8)))
STAND = ((-16, -16, 0), (16, 16, 16))  # a box standing on its origin
PINNED = Path(__file__).resolve().parent.parent / "answers" / "cm_trace.txt"


def otrace(
    start: Vec,
    end: Vec,
    shape: tuple[Vec, Vec],
    axes: Axes,
    *,
    mask: int = ALL,
    head: str = "world",
    org: Vec | None = None,
    ang: Vec | None = None,
) -> str:
    return q.otrace(start, end, shape[0], shape[1], axes, head=head, mask=mask, org=org, ang=ang)


def body(shape: tuple[Vec, Vec], axes: Axes) -> oracle.Body:
    return oracle.Body(axes, shape[0], shape[1])


def along(start: Vec, end: Vec, f: float) -> tuple[float, float, float]:
    return start[0] + f * (end[0] - start[0]), start[1] + f * (end[1] - start[1]), start[2] + f * (end[2] - start[2])


def near_hit(line: str, r: oracle.Result, start: Vec, end: Vec, exact: dict[str, str], *, dist: float) -> Query:
    """the answer of a sweep the oracle has stop at one plane: fraction, end point, normal and distance near its, the
    rest exact (exact: the plane's type and sign bits, the surface and the contents)"""
    (normal,) = r.normals
    near = {
        "fr": ((r.fraction,), F),
        "end": (along(start, end, r.fraction), POS),
        "pn": (tuple(normal), UNIT),
        "pd": ((dist,), UNIT * 64),
    }
    hand = {"ss": "0", "as": "0", "pr": "0000:0:0:0000", "sf": "0", "sv": "0", "ent": "0", **exact}
    return Query(line, hand, near=near)


def surface(name: str, ptype: int, signbits: int, contents: int = 1) -> dict[str, str]:
    return {"sn": name, "pt": str(ptype), "ps": str(signbits), "ct": f"{contents:x}"}


def resting(x: float, gap: float, slope: tuple[float, float, float], dist: float) -> tuple[float, float, float]:
    """the point gap in front of the slope n.p = dist (n's y is 0) above x, as floats"""
    z = (dist - slope[0] * x) / slope[2]
    return q.f32(x + gap * slope[0]), 0.0, q.f32(z + gap * slope[2])


def pinned_answers() -> dict[str, str]:
    """cm_trace's pinned answers (answers/cm_trace.txt), by "CASE N\""""
    out = {}
    for line in PINNED.read_text().splitlines():
        name, number, rest = line.split(" ", 2)
        out[f"{name} {number}"] = rest
    return out


def as_oriented(line: str) -> str:
    """a trace line of cm_trace.py as an oriented trace with the frame's axes"""
    words = line.split(" ")
    return " ".join(["otrace", *words[1:5], *(q.vec(*a) for a in IDENTITY), *words[5:]])


def identity_cases() -> Iterator[Case]:
    pinned = pinned_answers()
    for c in box.cases():
        if not isinstance(c.engine, Answers):
            continue
        queries = []
        for i, query in enumerate(c.engine.queries):
            if query.line.startswith("trace "):
                answer = pinned.get(f"{c.name} {i}")
                hand = q.parse_answer(answer)[1] if answer else query.hand
                queries.append(Query(as_oriented(query.line), hand, near={} if answer else query.near))
            elif query.line.startswith("box "):
                queries.append(query)
        if c.bsp and any(x.line.startswith("otrace") for x in queries):
            yield ctrace(
                f"cm.otrace.as_{c.name.split('.', 1)[1].replace('.', '_')}",
                "CM-OT-1",
                f"{c.name}'s traces with the box's axes along the frame's: each answer is the box trace's pinned "
                "answer (answers/cm_trace.txt), bit for bit; a box of no size is the box trace's point. "
                f"Theirs: {c.doc}",
                c.bsp,
                queries,
            )


def turn_cases() -> Iterator[Case]:
    swapped = ((-16, -8, -24), (16, 8, 48))
    turned = ((-8, -16, -24), (8, 16, 48))  # the same box with its x and y swapped, turned a quarter about z
    s = box.S
    yield box.room_case(
        "cm.otrace.quarter_turn",
        "CM-OT-2",
        "a box -8..8 by -16..16 by -24..48 turned a quarter about z (a0 along y, a1 along -x) is the box -16..16 by "
        "-8..8 by -24..48 along the frame's axes: the same answer as that box's trace onto s's -x face (moved out by "
        "16: d1 = 240 - 192 = 48, d1 - d2 = 256) and its -y face (moved out by 8: d1 = 192 - 72 = 120)",
        [
            Query(
                box.trace((192, 0, 0), (448, 0, 0), swapped),
                hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), s["nx"], 1),
            ),
            Query(
                otrace((192, 0, 0), (448, 0, 0), turned, YAW90),
                hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), s["nx"], 1),
            ),
            Query(
                otrace((320, -192, 0), (320, 64, 0), turned, YAW90),
                hit(fr(3839, 8192), (320, -72.03125, 0), ("ny", 64), s["ny"], 1),
            ),
        ],
    )
    yield box.room_case(
        "cm.otrace.masks",
        "CM-OT-12",
        "the turned box -8..8 by -16..16 by -16..16 (16 either way along x) on the lane from x = -176, clear of l, "
        "under three masks: the player's stops at p (its -x face at -128 moved out to -144: d1 = 32, d1 - d2 = 1024), "
        "the solid mask leaves p and m out and stops at x (its face at 32 moved out to 16: d1 = 192), mask 0 hits "
        "nothing",
        [
            Query(
                otrace((-176, 0, 0), (848, 0, 0), ((-8, -16, -16), (8, 16, 16)), YAW90, mask=PLAYER),
                hit(fr(1023, 32768), (-144.03125, 0, 0), ("nx", 128), ("t2/p_nx", 0, 0), w.PLAYERCLIP),
            ),
            Query(
                otrace((-176, 0, 0), (848, 0, 0), ((-8, -16, -16), (8, 16, 16)), YAW90, mask=SOLID_MASK),
                hit(fr(6143, 32768), (15.96875, 0, 0), ("nx", -32), ("t2/x_nx", 0, 0), 0x80000001),
            ),
            Query(
                otrace((-176, 0, 0), (848, 0, 0), ((-8, -16, -16), (8, 16, 16)), YAW90, mask=0),
                q.nohit((848, 0, 0)),
            ),
        ],
    )


def corner_cases() -> Iterator[Case]:
    room = oracle.brushes(w.room())
    cube = ((-16, -16, -16), (16, 16, 16))
    turned = body(cube, YAW45)
    start, end = (192, -72, 0), (256, -72, 0)
    into = oracle.otrace(room, start, end, turned, ALL)
    # the plane the box's +a0 face meets the corner by: -a0 at the brush's greatest extent along it, -(256 - 64) R45
    corner_dist = -192 * R45
    yield box.room_case(
        "cm.otrace.yaw45_corner",
        "CM-OT-6",
        "a cube of 32 turned 45 degrees about z (a square of half diagonal 16 sqrt 2 = 22.63 in x and y) by the corner "
        "x = 256, y = -64 of s. Along the line x + y = 160 down and to the right it passes the corner: its face along "
        "a0 stays (192 - 160) R45 - 16 = 6.6 units off the corner while its bounds cross s's (the brush's planes moved "
        "out by 22.63 would stop it); nothing is hit. Along x at y = -72 its face along a0 meets the corner edge where "
        "x + y + 22.63 = 192, x = 241.37 (the planes alone stop it at x = 233.37, 0.646 of the way): the hit is the "
        "separating plane -a0 (-R45 -R45 0, type 3, sign bits 3, at -192 R45), with the surface of s's -x side, which "
        "the first pass entered",
        [
            Query(otrace((192, -32, 0), (288, -128, 0), cube, YAW45), q.nohit((288, -128, 0))),
            near_hit(
                otrace(start, end, cube, YAW45),
                into,
                start,
                end,
                {**surface("t2/s_nx", 3, 3), "sf": f"{w.SURF_WOOD:x}"},
                dist=corner_dist,
            ),
        ],
    )
    yield box.room_case(
        "cm.otrace.first_pass_inside",
        "CM-OT-8",
        "the turned cube at x = 238, y = -72, between where s's planes moved out by 22.63 take it in (x 233.37) and "
        "where it meets the corner (x 241.37): the first pass has its start inside s, the separating plane -a0 "
        "(x + y = 166 against 192 - 22.63) puts it outside. A sweep away from s starts outside and hits nothing; a "
        "position test there is not in s; the upright box of 23 either way, whose bounds reach x = 261 and y = -49, is",
        [
            Query(otrace((238, -72, 0), (200, -72, 0), cube, YAW45), q.nohit((200, -72, 0))),
            Query(otrace((238, -72, 0), (238, -72, 0), cube, YAW45), q.nohit((238, -72, 0))),
            Query(box.trace((238, -72, 0), (238, -72, 0), ((-23, -23, -16), (23, 23, 16))), inside((238, -72, 0), 1)),
        ],
    )


def wedge_cases() -> Iterator[Case]:
    wedge = w.wedge()
    w1 = oracle.brushes(wedge, 1)
    slope, dist = (q.f32(0.6), 0.0, q.f32(0.8)), q.f32(76.8)
    pitched, upright = body(STAND, DOWN_SLOPE), body(STAND, IDENTITY)
    drop = ((64, 0, 100), (64, 0, 0))
    yield ctrace(
        "cm.otrace.wedge_rest",
        "CM-OT-3",
        "a box standing on its origin, -16..16 by -16..16 by 0..16, dropped onto the wedge's slanted face (*1) at "
        "x = 64, where the face is at z = (76.8 - 38.4) / 0.8 = 48. Turned to the slope (a2 its normal 0.6 0 0.8, a0 "
        "down the slope) its bottom face comes to rest on the face: the origin stops 1/32 off it along the normal, "
        "z = 48 + (1/32) / 0.8 = 48.0390625, fraction 0.519609375. Upright, the corner x = -16 of its bottom reaches "
        "the face first (the plane moves out by 0.6 * 16 = 9.6): z = 60.0390625, fraction 0.399609375",
        wedge,
        [
            near_hit(
                otrace(*drop, STAND, DOWN_SLOPE, head="model:1"),
                oracle.otrace(w1, *drop, pitched, ALL),
                *drop,
                surface("t2/wd_sl", 5, 0),
                dist=dist,
            ),
            near_hit(
                otrace(*drop, STAND, IDENTITY, head="model:1"),
                oracle.otrace(w1, *drop, upright, ALL),
                *drop,
                surface("t2/wd_sl", 5, 0),
                dist=dist,
            ),
        ],
    )
    high, low = resting(24, 1 / 16, slope, dist), resting(88, 1 / 16, slope, dist)
    edge_high, edge_low = resting(24, 1 / 32, slope, dist), resting(88, 1 / 32, slope, dist)
    yield ctrace(
        "cm.otrace.wedge_slide",
        "CM-OT-4",
        "the box turned to the slope sliding down the wedge's face (*1) from above x = 24 to above x = 88 with its "
        "bottom face 1/16 off the face: the face's plane is 1/16 in front of the whole sweep, so it misses the wedge. "
        "At 1/32 off the face the sweep is on the entry rule's edge (d1 = d2 = 1/32 along a slope that is not exact in "
        "a float): that answer is pinned, not worked out",
        wedge,
        [
            Query(otrace(high, low, STAND, DOWN_SLOPE, head="model:1"), q.nohit(low)),
            Query(
                otrace(edge_high, edge_low, STAND, DOWN_SLOPE, head="model:1"),
                golden="on the entry rule's edge: d1 = d2 = 1/32 in float arithmetic",
            ),
        ],
    )
    yield ctrace(
        "cm.otrace.wedge_corner",
        "CM-OT-14",
        "the box trace's contact where no part of the brush is (cm.trace.wedge_bevel): a box of -16..16 swept down at "
        "x = 150 beside the corner of the wedge *1, which has no plane x = 128. The box trace stops on the slanted "
        "plane moved out by 22.4; the oriented trace with the frame's axes clips the separating plane +a0 (x = 128) "
        "too, which the box is wholly in front of: nothing is hit (never more contact than the box trace)",
        wedge,
        [Query(otrace((150, 0, 64), (150, 0, -192), BOX, IDENTITY, head="model:1"), q.nohit((150, 0, -192)))],
    )
    sunk = resting(48, -4, slope, dist)
    risen = resting(48, 28, slope, dist)
    small = ((-4, -4, -4), (4, 4, 4))
    yield ctrace(
        "cm.otrace.wedge_solid",
        "CM-OT-8",
        "the box turned to the slope with its bottom 4 units into the wedge *1 (above x = 48), rising along the normal "
        "until it is 28 above: it starts solid and is not all solid, fraction 1. A cube of 8 turned to the slope deep "
        "inside the wedge (at 32, 0, 24: 0.6 * 32 + 0.8 * 24 = 38.4, its reach under 6) moving 4 along x: start solid "
        "and all solid",
        wedge,
        [
            Query(otrace(sunk, risen, STAND, DOWN_SLOPE, head="model:1"), stuck(risen, all_solid=0)),
            Query(otrace((32, 0, 24), (36, 0, 24), small, DOWN_SLOPE, head="model:1"), stuck((36, 0, 24), all_solid=1)),
        ],
    )
    rest = resting(64, 1 / 16, slope, dist)
    yield ctrace(
        "cm.otrace.position_test",
        "CM-OT-9",
        "position tests (start == end) of boxes turned to the slope: the cube of 8 deep inside the wedge *1 is in it "
        "(fraction 0, its contents); the standing box resting 1/16 above the face is not",
        wedge,
        [
            Query(otrace((32, 0, 24), (32, 0, 24), small, DOWN_SLOPE, head="model:1"), inside((32, 0, 24), 1)),
            Query(otrace(rest, rest, STAND, DOWN_SLOPE, head="model:1"), q.nohit(rest)),
        ],
    )
    yield from skew_cases(wedge)


def skew_cases(wedge: bsp.Bsp) -> Iterator[Case]:
    w2 = oracle.brushes(wedge, 2)
    rows = geom.matrix(20, 15, 45)
    axes: Axes = tuple(tuple(q.f32(v) for v in row) for row in rows)  # type: ignore[assignment]
    small = ((-8, -8, -8), (8, 8, 8))
    start, end = (64, 112, 72), (64, 16, 40)
    r = oracle.otrace(w2, start, end, body(small, axes), ALL)
    (normal,) = r.normals
    shape = oracle.hull(w2[0])
    dist = max(oracle.dot(normal, c) for c in shape.corners)
    first = oracle.otrace(w2, start, end, body(small, axes), ALL, separate=False)
    names = ["nx", "nz", "py", "ny", "sl", "px"]
    (side,) = [names[i] for i, (n, _d) in enumerate(w2[0].planes) if n == first.normals[0]]
    yield ctrace(
        "cm.otrace.skew_edge",
        "CM-OT-7",
        "a cube of 16 turned by pitch 20, yaw 15 and roll 45 (its axes the rows of that turn, as floats) swept from "
        "(64, 112, 72) down to (64, 16, 40) onto the edge where the wedge *2's slanted face meets its +y side: an edge "
        "of the box meets that edge, which neither is parallel to. The hit is the plane of a box axis crossed with the "
        "brush edge (normal near 0.37 0.78 0.50, type 4), at the wedge's extent along it, with the surface of the "
        f"side the first pass entered last ({side}); every other plane is entered at least 0.06 earlier",
        wedge,
        [
            near_hit(
                otrace(start, end, small, axes, head="model:2"),
                r,
                start,
                end,
                surface(f"t2/wb_{side}", 4, 0),
                dist=dist,
            )
        ],
    )


def ramp_cases() -> Iterator[Case]:
    ramp = w.ramp()
    brushes = oracle.brushes(ramp)
    slope = (q.f32(-0.6), 0.0, q.f32(0.8))
    start, end = resting(40, 1 / 16, slope, 0.0), resting(140, 1 / 16, slope, 0.0)
    first = oracle.otrace(brushes, start, end, body(STAND, UP_RAMP), ALL, separate=False)
    yield ctrace(
        "cm.otrace.ramp_crest",
        "CM-OT-5",
        "the standing box turned to the ramp's slope (a2 its normal -0.6 0 0.8, a0 up the "
        "slope) sliding up it 1/16 off the face from above x = 40 to above x = 140, past the crest x = 128, z = 96: "
        "its own bottom face separates it from the platform's edge all the way (the platform lies at or below the "
        "slope's plane through the crest, 1/16 behind the box), so nothing is hit. By the brushes' planes alone it "
        "would stop: the platform's -x face moved out by the box's reach along x (0.8 * 16 = 12.8) takes the origin "
        f"in at x = 115.2, fraction {first.fraction:.4f}",
        ramp,
        [Query(otrace(start, end, STAND, UP_RAMP), q.nohit(end))],
    )
    sweeps = ramp_sweeps()
    yield ctrace(
        "cm.otrace.ramp_upright",
        "CM-OT-5",
        "the standing box upright (the box trace) on the ramp: dropped onto the slope at "
        "x = 16, 48, 80 and 104 (its corner x + 16 reaches the slope first) and at x = 256 onto the platform, and "
        "pushed up the slope from 1/16 and from 12 off it (the first starts solid); the answers near the oracle's. "
        "The same sweeps as cm.otrace.ramp_turned, for their times",
        ramp,
        [ramp_query(brushes, s, e, IDENTITY, upright=True) for s, e in sweeps],
    )
    yield ctrace(
        "cm.otrace.ramp_turned",
        "CM-OT-5",
        "the standing box turned to the ramp's slope, on the sweeps of "
        "cm.otrace.ramp_upright: dropped onto the slope it rests on its bottom face, 1/32 off it along the normal; "
        "onto the platform it lands on its lowest corner; pushed up the slope it does not start solid and passes the "
        "crest",
        ramp,
        [ramp_query(brushes, s, e, UP_RAMP, upright=False) for s, e in sweeps],
    )


def ramp_sweeps() -> list[tuple[Vec, Vec]]:
    """drops onto the slope and the platform, and pushes up the slope from 1/16 above it to past the crest"""
    drops: list[tuple[Vec, Vec]] = [((x, 0, 160), (x, 0, 0)) for x in (16, 48, 80, 104, 256)]
    slope = (q.f32(-0.6), 0.0, q.f32(0.8))
    climbs: list[tuple[Vec, Vec]] = [
        (resting(x, 1 / 16 + lift, slope, 0.0), resting(x + 96, 1 / 16 + lift, slope, 0.0))
        for x, lift in ((24, 0), (40, 12))
    ]
    return drops + climbs


def ramp_query(brushes: list[oracle.Brush], start: Vec, end: Vec, axes: Axes, *, upright: bool) -> Query:
    """a sweep of the standing box on the ramp, near the oracle's answer (upright: the box trace's line)"""
    line = box.trace(start, end, STAND) if upright else otrace(start, end, STAND, axes)
    r = oracle.otrace(brushes, start, end, body(STAND, axes), ALL)
    if r.startsolid:
        return Query(line, {"ss": "1"}, near={"fr": ((r.fraction,), F)})
    if r.fraction == 1:
        return Query(line, q.nohit(end))
    near = {"fr": ((r.fraction,), F), "end": (along(start, end, r.fraction), POS), "pn": (tuple(r.normals[0]), UNIT)}
    return Query(line, {"ss": "0", "as": "0", "ct": "1"}, near=near)


def hull_cases() -> Iterator[Case]:
    nodes = len(w.room().nodes)
    small = ((-8, -8, -8), (8, 8, 8))
    hull = oracle.hull_brush(w.box_planes((-16, -16, -16), (16, 16, 16)), 0x2000000)
    start, end = (-64, 0, 0), (64, 0, 0)
    turned = oracle.otrace([hull], start, end, body(small, YAW45), SHOT)
    yield box.room_case(
        "cm.otrace.box_hull",
        "CM-OT-10",
        "the box hull of a box of -16..16 (head=box) and a cube of 16 swept along x into it "
        "under the shot mask: with the frame's axes its -x face (type 3, sign bits 0, as the hull's planes are) moved "
        "out by 8, d1 = 64 - 24 = 40 and d1 - d2 = 128; turned 45 degrees about z, its corner reaches 8 sqrt 2 = "
        "11.31 ahead and meets the same face at fraction near (64 - 27.31 - 1/32) / 128",
        [
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(nodes)}),
            Query(
                otrace(start, end, small, IDENTITY, mask=SHOT, head="box"),
                hit(fr(1279, 4096), (-24.03125, 0, 0), ("nx", 16), None, 0x2000000, plane=(3, 0)),
            ),
            near_hit(
                otrace(start, end, small, YAW45, mask=SHOT, head="box"),
                turned,
                start,
                end,
                {**surface("", 3, 0, 0x2000000)},
                dist=16,
            ),
        ],
    )


def door_cases() -> Iterator[Case]:
    room = w.room()
    door = oracle.brushes(room, 1)
    org, ang = (512, 512, 0), (0, 90, 0)
    shape = ((-8, -16, -24), (8, 16, 48))
    start, end = (512, 416, 0), (512, 672, 0)
    local = oracle.otrace(
        door,
        oracle.to_model(start, org, ang),
        oracle.to_model(end, org, ang),
        body(shape, IDENTITY).turned(ang),
        ALL,
    )
    upright = oracle.clip(door[0], oracle.to_model(start, org, ang), oracle.to_model(end, org, ang), shape)
    exact = {"sn": "t2/d_nx", "ct": "1"}
    yield box.room_case(
        "cm.otrace.door",
        "CM-OT-11",
        "the door *1 moved to (512, 512, 0) (totrace): unturned, a cube of 32 with the frame's axes swept along x onto "
        "its -x face answers as cm.tt.translation's box (d1 = 48); turned by yaw 90, a box 16 wide in x and 32 in y "
        "swept along the world's y onto the face that is now its -x face: the box's axes are taken into the model's "
        "frame with the points, so its reach along the face's normal is its 16 along the world's y (d1 = 96 - 48, "
        "fraction near 1535/8192, y near 463.97), where the box trace takes the box upright in the model's frame and "
        "stops at its 8 along the model's x instead (fraction near 1791/8192, y near 471.97); the plane's distance is "
        "the door's own (the turned sweep may report the separating plane along the same face, at the door's extent "
        "along it), its normal turned back to -y",
        [
            Query(
                otrace((416, 512, 0), (672, 512, 0), BOX, IDENTITY, head="model:1", org=org, ang=(0, 0, 0)),
                hit(fr(1535, 8192), (463.96875, 512, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            Query(
                otrace(start, end, shape, IDENTITY, head="model:1", org=org, ang=ang),
                {"ss": "0", "as": "0", **exact},
                near={
                    "fr": ((local.fraction,), F),
                    "end": (along(start, end, local.fraction), POS),
                    "pn": ((0.0, -1.0, 0.0), UNIT),
                    "pd": ((32.0,), UNIT * 64),
                },
            ),
            Query(
                box.trace(start, end, shape, head="model:1", org=org, ang=ang),
                {"ss": "0", "as": "0", "pd": q.bits(32.0), "pt": "0", "ps": "1", **exact},
                near={"fr": ((upright[0],), F), "end": (along(start, end, upright[0]), POS)},
            ),
        ],
    )


def degenerate_cases() -> Iterator[Case]:
    s = box.S
    yield box.room_case(
        "cm.otrace.degenerate_box",
        "CM-OT-13",
        "a box of no size is a point whatever its axes: the box trace's point sweep (cm.trace.point_sweep, d1 = 64); a "
        "flat box -16..16 by -8..8 by 0..0 turned a quarter about z reaches 8 along x (d1 = 256 - 8 - 192 = 56)",
        [
            Query(
                otrace((192, 16, 0), (448, 16, 0), ((0, 0, 0), (0, 0, 0)), YAW45),
                hit(fr(2047, 8192), (255.96875, 16, 0), ("nx", -256), s["nx"], 1),
            ),
            Query(
                otrace((192, 0, 0), (448, 0, 0), ((-16, -8, 0), (16, 8, 0)), YAW90),
                hit(fr(1791, 8192), (247.96875, 0, 0), ("nx", -256), s["nx"], 1),
            ),
        ],
    )
    yield ctrace(
        "cm.otrace.brush_without_sides",
        "CM-OT-13",
        "a solid leaf (cmw_quirk's *2) whose brush has no sides: a turned box's sweep through it and its position "
        "test in it hit nothing",
        w.quirk(),
        [
            Query(otrace((-64, 32, 0), (192, 32, 0), BOX, YAW45, head="model:2"), q.nohit((192, 32, 0))),
            Query(otrace((32, 32, 0), (32, 32, 0), BOX, YAW45, head="model:2"), q.nohit((32, 32, 0))),
        ],
    )


def cases() -> Iterator[Case]:
    yield from identity_cases()
    yield from turn_cases()
    yield from corner_cases()
    yield from wedge_cases()
    yield from ramp_cases()
    yield from hull_cases()
    yield from door_cases()
    yield from degenerate_cases()
