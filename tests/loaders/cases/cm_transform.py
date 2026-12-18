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
"""cm_transform.py: CM_TransformedBoxTrace and CM_TransformedPointContents on the door of the room (cmw_room's *1:
solid, x -32..32, y -8..8, z -64..64, in its own frame). A model is moved by its origin and turned by its angles
(pitch, yaw, roll in degrees); a trace is made in the model's frame and its end point is worked out again in the
world's from the fraction. A sweep that is exact in the model's frame (a power of two long, from a multiple of 1/32)
is worked out here as in cm_trace.py; one through a turned model is near its answer by the tolerances of
cm_trace2.py (the angles' sines and cosines are not exact). The normal of a hit is turned back with the negated
angles, which is the inverse for a turn about one axis only; the plane's distance stays the model's own."""

from collections.abc import Iterator, Sequence

from loaders.cases import Case, Query
from loaders.cases.cm_trace import BOX, PLAYER_BOX, fr, hit, lined, room_case, trace
from loaders.cases.cm_trace2 import POS, UNIT, F
from loaders.formats import cmgeom as geom
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
ORG = (512, 512, 0)  # where the model is: the sweeps below are made at it


def turned(
    f: float, end: Vec, normal: Vec, face: tuple[str, float], surface: tuple[str, int, int], *, contents: int = 1
) -> Query:
    """the answer of a hit on a face of a turned model: the plane's type, sign bits and distance are the model's own and
    exact; the fraction, the end point and the normal are near what they are worth"""
    got = hit(q.bits(0.0), (0, 0, 0), face, surface, contents)
    for key in ("fr", "end", "pn"):
        del got[key]
    return Query("", got, near={"fr": ((f,), F), "end": (tuple(end), POS), "pn": (tuple(normal), UNIT)})


def plain_cases() -> Iterator[Case]:
    yield room_case(
        "cm.tt.identity",
        "CM-TT-1",
        "a transformed trace with the origin 0 and no angles is the trace of the door in its own frame, with the end "
        "point worked out again as start + fraction * (end - start); where that is not exactly the end point (a sweep "
        "that hits nothing, between two floats whose sum with their difference is a bit away from the second) the "
        "answer is near it",
        [
            Query(
                trace((-96, 0, 0), (160, 0, 0), head="model:1", org=(0, 0, 0), ang=(0, 0, 0)),
                hit(fr(2047, 8192), (-32.03125, 0, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            # 40.1 + (168.23 - 40.1) is 168.23001 in a float, a bit above the end point
            Query(
                trace((40.099998474121094, 100, 0), (168.22999572753906, 100, 0), head="model:1", org=(0, 0, 0)),
                {"ss": "0", "as": "0", "fr": q.bits(1.0)},
                near={"end": ((168.23, 100.0, 0.0), 1e-4)},
            ),
        ],
    )
    yield room_case(
        "cm.tt.translation",
        "CM-TT-2",
        "the door moved to (512, 512, 0): the same hit in the model's frame, the end point in the world's",
        [
            Query(
                trace((416, 512, 0), (672, 512, 0), head="model:1", org=ORG),
                hit(fr(2047, 8192), (479.96875, 512, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            Query(
                trace((416, 512, 0), (672, 512, 0), BOX, head="model:1", org=ORG),
                hit(fr(1535, 8192), (463.96875, 512, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
            ),
            Query(
                trace((512, 608, 0), (512, 352, 0), PLAYER_BOX, head="model:1", org=ORG),
                hit(fr(2303, 8192), (512, 536.03125, 0), ("py", 8), ("t2/d_py", 0, 0), 1),
            ),
        ],
    )


def turn_cases() -> Iterator[Case]:
    # a sweep along the model's x axis (the world's direction depends on the angles), 96 before the door's -x face:
    # d1 = 64 to the face at -32 and a sweep of 256 give f = (64 - 1/32) / 256 and a stop at -32.03125 in the model's
    # frame
    f_x = 2047 / 8192
    nx = ("nx", 32)
    d = ("t2/d_nx", 0, 0)
    yield room_case(
        "cm.tt.single_angles",
        "CM-TT-3",
        "the door turned about one axis, each angle alone: yaw 90, 180 and 270, pitch 90, roll 90; the sweep is along "
        "the model's x axis (the world's y, -x, -y, -z) or, for the roll, along its z axis (the world's y), onto the "
        "door's -x face (+z face), and the normal comes back turned the other way",
        lined(
            [
                (
                    trace((512, 416, 0), (512, 672, 0), head="model:1", org=ORG, ang=(0, 90, 0)),
                    turned(f_x, (512, 479.96875, 0), (0, -1, 0), nx, d),
                ),
                (
                    trace((608, 512, 0), (352, 512, 0), head="model:1", org=ORG, ang=(0, 180, 0)),
                    turned(f_x, (544.03125, 512, 0), (1, 0, 0), nx, d),
                ),
                (
                    trace((512, 608, 0), (512, 352, 0), head="model:1", org=ORG, ang=(0, 270, 0)),
                    turned(f_x, (512, 544.03125, 0), (0, 1, 0), nx, d),
                ),
                (
                    trace((512, 512, 96), (512, 512, -160), head="model:1", org=ORG, ang=(90, 0, 0)),
                    turned(f_x, (512, 512, 32.03125), (0, 0, 1), nx, d),
                ),
                (
                    trace((512, 320, 0), (512, 576, 0), head="model:1", org=ORG, ang=(0, 0, 90)),
                    turned(4095 / 8192, (512, 447.96875, 0), (0, -1, 0), ("pz", 64), ("t2/d_pz", 0, 0)),
                ),
            ]
        ),
    )
    # yaw 30: the sweep (-96, 0, 0) to (160, 0, 0) of the model's frame is, in the world's, the same turned by 30
    # degrees
    # about z: (x, y) -> (x cos 30 - y sin 30, x sin 30 + y cos 30)
    yaw = geom.matrix(0, 30, 0)
    start_w = geom.unapply(yaw, (-96, 0, 0))
    end_w = geom.unapply(yaw, (160, 0, 0))
    hit_w = geom.unapply(yaw, (-32.03125, 0, 0))
    normal_w = geom.unapply(yaw, (-1, 0, 0))
    s30 = tuple(q.f32(ORG[i] + start_w[i]) for i in range(3))
    e30 = tuple(q.f32(ORG[i] + end_w[i]) for i in range(3))
    at = tuple(ORG[i] + hit_w[i] for i in range(3))
    yield room_case(
        "cm.tt.yaw_30",
        "CM-TT-4",
        "the door turned by 30 degrees about z, swept along its own x axis: the answers are near the model's sweep "
        "turned by the same angle (the inputs are the nearest floats to it)",
        lined([(trace(s30, e30, head="model:1", org=ORG, ang=(0, 30, 0)), turned(f_x, at, normal_w, nx, d))]),
    )
    # about all three axes: the positions are those of the turned sweep; the normal is the engine's own turning back by
    # the
    # negated angles, which for a turn about more than one axis is not the face's normal in the world, so its answer has
    # no hand value
    angles = (20, 40, 10)
    mat = geom.matrix(*angles)
    s3 = tuple(q.f32(ORG[i] + geom.unapply(mat, (-96, 0, 0))[i]) for i in range(3))
    e3 = tuple(q.f32(ORG[i] + geom.unapply(mat, (160, 0, 0))[i]) for i in range(3))
    at3 = tuple(ORG[i] + geom.unapply(mat, (-32.03125, 0, 0))[i] for i in range(3))
    got = turned(f_x, at3, (0, 0, 0), nx, d)
    near = {k: v for k, v in got.near.items() if k != "pn"}
    yield room_case(
        "cm.tt.all_angles",
        "CM-TT-4",
        "the door turned by pitch 20, yaw 40, roll 10, swept along its own x axis: the fraction and the end point "
        "are near the model's sweep turned the same way; the normal is the face's turned back with the negated angles, "
        "which is the inverse only for a turn about one axis, so for these angles it is not the face's normal in the "
        "world (a pinned quirk: -0.72 -0.68 0.15 where the face's is -0.72 -0.60 0.34)",
        lined([(trace(s3, e3, head="model:1", org=ORG, ang=angles), Query("", got.hand, near=near))]),
    )


def plane_cases() -> Iterator[Case]:
    yield room_case(
        "cm.tt.plane_distance",
        "CM-TT-5",
        "a hit on the turned door (yaw 90): the plane's distance stays the door's own (32 for its -x face, not "
        "moved by its origin or its turn), its type and sign bits are the door's, and the normal is turned back",
        lined(
            [
                (
                    trace((512, 416, 0), (512, 672, 0), head="model:1", org=ORG, ang=(0, 90, 0)),
                    Query(
                        "",
                        {"pd": q.bits(32.0), "pt": "0", "ps": "1"},
                        near={"pn": ((0.0, -1.0, 0.0), UNIT)},
                    ),
                )
            ]
        ),
    )


def miss_cases() -> Iterator[Case]:
    yield room_case(
        "cm.tt.no_hit_turned",
        "CM-TT-6",
        "a sweep through the turned door that hits nothing: fraction 1, the end point, no plane (the normal is turned "
        "back only when something was hit)",
        [
            Query(
                trace((512, 416, 64), (512, 672, 64), head="model:1", org=ORG, ang=(0, 90, 0)), q.nohit((512, 672, 64))
            )
        ],
    )
    box = q.box((-16, -16, -16), (16, 16, 16))
    nodes = len(w.room().nodes)
    hull = hit(fr(1535, 4096), (-16.03125, 0, 0), ("nx", 16), None, 0x2000000, plane=(3, 0))
    yield room_case(
        "cm.tt.box_hull_turned",
        "CM-TT-7",
        "the box hull as the head node of a transformed trace with angles: it is not turned (a box is always along the "
        "axes), so the answer is the untransformed one, and its normal is not turned back",
        [
            Query(box, {"head": str(nodes)}),
            Query(
                trace((-64, 0, 0), (64, 0, 0), mask=0x6000003, head="box", org=(0, 0, 0), ang=(0, 90, 0)),
                hull,
            ),
        ],
    )
    yield room_case(
        "cm.tt.start_inside_turned",
        "CM-TT-8",
        "a sweep that starts inside the turned door and leaves it: start solid and not all solid, fraction 1",
        [
            Query(
                trace((512, 512, 0), (512, 712, 0), head="model:1", org=ORG, ang=(0, 90, 0)),
                {"ss": "1", "as": "0", "fr": q.bits(1.0), "end": q.vbits(512, 712, 0), "ct": "0"},
            ),
            Query(
                trace((512, 512, 0), (512, 520, 0), head="model:1", org=ORG, ang=(0, 90, 0)),
                {"ss": "1", "as": "1", "fr": q.bits(1.0), "end": q.vbits(512, 520, 0), "ct": "0"},
            ),
        ],
    )


def point_cases() -> Iterator[Case]:
    def tpoint(p: Vec, head: str, org: Vec, ang: Vec) -> str:
        return f"tpoint {q.vec(*p)} head={head} org={q.vec(*org)} ang={q.vec(*ang)}"

    yield room_case(
        "cm.tp.door",
        "CM-TP-1",
        "the contents of a point in the door moved to (512, 512, 0), and turned by yaw 90 there: a point 20 along the "
        "world's y is inside the turned door (its x axis) and one 20 along the world's x is not (the door is 8 wide "
        "in its y); unturned it is the other way",
        [
            Query(tpoint((512, 512, 0), "model:1", ORG, (0, 0, 0)), {"ct": "1"}),
            Query(tpoint((552, 512, 0), "model:1", ORG, (0, 0, 0)), {"ct": "0"}),
            Query(tpoint((532, 512, 0), "model:1", ORG, (0, 0, 0)), {"ct": "1"}),
            Query(tpoint((512, 532, 0), "model:1", ORG, (0, 0, 0)), {"ct": "0"}),
            Query(tpoint((512, 532, 0), "model:1", ORG, (0, 90, 0)), {"ct": "1"}),
            Query(tpoint((532, 512, 0), "model:1", ORG, (0, 90, 0)), {"ct": "0"}),
            # pitch 90 takes the model's x to the world's -z and its z to the world's x
            Query(tpoint((512, 512, 40), "model:1", ORG, (90, 0, 0)), {"ct": "0"}),
            Query(tpoint((552, 512, 0), "model:1", ORG, (90, 0, 0)), {"ct": "1"}),
            # roll 90 takes the model's y to the world's z and its z to the world's -y
            Query(tpoint((512, 552, 0), "model:1", ORG, (0, 0, 90)), {"ct": "1"}),
            Query(tpoint((512, 512, 40), "model:1", ORG, (0, 0, 90)), {"ct": "0"}),
        ],
    )
    nodes = len(w.room().nodes)
    yield room_case(
        "cm.tp.box_hull_turned",
        "CM-TP-2",
        "a point in the box hull of a box 32 wide in x and 8 in y, with the yaw 90 given: the hull is not turned, so a "
        "point 10 along y is outside it and one 10 along x is inside",
        [
            Query(q.box((-16, -4, -16), (16, 4, 16)), {"head": str(nodes)}),
            Query(tpoint((10, 0, 0), "box", (0, 0, 0), (0, 90, 0)), {"ct": "2000000"}),
            Query(tpoint((0, 10, 0), "box", (0, 0, 0), (0, 90, 0)), {"ct": "0"}),
        ],
    )


def cases() -> Iterator[Case]:
    yield from plain_cases()
    yield from turn_cases()
    yield from plane_cases()
    yield from miss_cases()
    yield from point_cases()
