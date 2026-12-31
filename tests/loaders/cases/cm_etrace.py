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
"""cm_etrace.py: CM_EntityShapeTrace, an entity's own shape (a box turned with the entity, or a ball) swept by a point,
an upright box, a box with axes of its own and a sphere, on the room of formats/cmworld.py (only the shape is swept: the
map is loaded because a trace needs one).

How the answers are worked out. The entity's frame for its angles (pitch, yaw, roll) is forward and up of AngleVectors
(pitch, yaw, -roll) with left minus its right, so a point p is (d . forward, -(d . right), d . up) in it, with
d = p - origin: formats/cmoracle.py's to_model with the angles (pitch, yaw, -roll). A box is the brush of its six
planes in that frame, swept as cmoracle sweeps a brush: a point by its planes (clip), a box by its planes and the
separating planes, the box's axes taken into the frame (oclip), a sphere by its distance from the brush (sclip). A ball
of centre c (the middle of the cube mins..maxs, turned out of the frame) and radius R (half the cube's side) met by a
point or a sphere of radius r stops where the centres are R + r + 1/32 apart: the smaller root of the quadratic; met by
a box, it is the same contact seen from the box: the ball's centre swept the other way (c - start to c - end) in the
box's own frame against the box, by sclip. The answer's normal is the oracle's turned back into the world (for a ball
met by a box, reversed); the plane's distance is from the entity's origin (a box: the box's extent along the normal; a
ball: n . (c - origin) + R); its type and sign bits are a map plane's for that normal (written where no component is
within 1/1024 of 0 or of the largest, as a turned frame's tiny components decide them); contents monster (0x2000000),
the null surface, no entity. A start inside is start solid (a position test: all solid, fraction 0, the contents); a
sweep that cannot come near the shape answers as one that hits nothing, from the bound reject. Every query's numbers
come from the oracle when the case is made, and a query whose answer the oracle does not make clear (the shape 1/4 unit
smaller or larger gives another verdict) is refused there."""

import math
from collections.abc import Iterator, Sequence
from dataclasses import dataclass

from loaders.cases import Case, Query
from loaders.cases.cm_trace import SHOT, SOLID_MASK, inside, room_case, stuck
from loaders.cases.cm_trace2 import POS, UNIT, F
from loaders.formats import cmoracle as oracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
ALL = -1
EPS = 1.0 / 32  # the distance the engine stops short of a shape
MONSTER = 0x2000000
CLEAR = 0.25  # an answer the oracle makes clear: the same this much nearer and farther
IDENTITY = ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))


@dataclass(frozen=True)
class Shape:
    """an entity's shape: kind box or ball, mins..maxs in its frame (a ball's cube), at org turned by ang"""

    kind: str
    mins: Vec
    maxs: Vec
    org: Vec
    ang: Vec

    def frame(self) -> tuple[float, float, float]:
        """the angles whose AngleVectors give the frame's forward and up: the roll the other way"""
        return self.ang[0], self.ang[1], -self.ang[2]

    def to_frame(self, p: Vec) -> tuple[float, float, float]:
        return oracle.to_model(p, self.org, self.frame())

    def to_world(self, n: Vec) -> tuple[float, float, float]:
        """a direction of the frame in the world"""
        return oracle.to_world(n, self.frame())

    def at(self, local: Vec) -> tuple[float, float, float]:
        """a point of the frame in the world"""
        v = self.to_world(local)
        return self.org[0] + v[0], self.org[1] + v[1], self.org[2] + v[2]

    def centre(self) -> tuple[float, float, float]:
        return self.at([(self.mins[k] + self.maxs[k]) / 2 for k in range(3)])

    def radius(self) -> float:
        return (self.maxs[0] - self.mins[0]) / 2


@dataclass(frozen=True)
class Mover:
    """a swept shape: kind point, box (upright), obox (axes of its own) or sphere"""

    kind: str
    mins: Vec = (0.0, 0.0, 0.0)
    maxs: Vec = (0.0, 0.0, 0.0)
    axes: Sequence[Vec] = IDENTITY
    radius: float = 0.0

    def words(self) -> str:
        if self.kind == "point":
            return q.point_mover()
        if self.kind == "sphere":
            return q.sphere_mover(self.radius)
        if self.kind == "box":
            return q.box_mover(self.mins, self.maxs)
        return q.obox_mover(self.mins, self.maxs, self.axes)

    def is_box(self) -> bool:
        return self.kind in {"box", "obox"}

    def reach(self) -> float:
        """the farthest it reaches from its origin"""
        return max(*(abs(v) for v in self.mins), *(abs(v) for v in self.maxs)) * math.sqrt(3) + self.radius


def exact_axes(angles: Vec) -> tuple[Vec, Vec, Vec]:
    """a box's own axes (forward, left, up of the angles), each component rounded to a float, as a query gives them"""
    forward, right, up = oracle.axes(angles)
    return tuple(q.f32(v) for v in forward), tuple(q.f32(-v) for v in right), tuple(q.f32(v) for v in up)


POINT = Mover("point")
SPHERE = Mover("sphere", radius=6.0)
UPRIGHT = Mover("box", (-4.0, -6.0, -8.0), (8.0, 6.0, 4.0))
TURNED = Mover("obox", (-6.0, -4.0, -5.0), (6.0, 4.0, 7.0), exact_axes((25.0, -40.0, 15.0)))
MOVERS = (POINT, UPRIGHT, TURNED, SPHERE)


@dataclass
class Answer:
    """the oracle's answer: start inside; else the fraction (-1: no hit), the normal in the world and the plane's
    distance from the entity's origin"""

    startsolid: bool
    fraction: float = -1.0
    normal: Vec = (0.0, 0.0, 0.0)
    dist: float = 0.0


def box_target(s: Shape, m: Mover, start: Vec, end: Vec, grow: float) -> Answer:
    """the mover against the shape's box, in its frame (grow: the box that much larger every way)"""
    p1, p2 = s.to_frame(start), s.to_frame(end)
    brush = oracle.hull_brush(w.box_planes([v - grow for v in s.mins], [v + grow for v in s.maxs]), MONSTER)
    if m.kind == "point":
        f, ins, normals = oracle.clip(brush, p1, p2, ((0, 0, 0), (0, 0, 0)))
    elif m.kind == "sphere":
        f, ins, normals = oracle.sclip(brush, p1, p2, m.radius)
    else:
        body = oracle.Body((m.axes[0], m.axes[1], m.axes[2]), m.mins, m.maxs).turned(s.frame())
        f, ins, normals = oracle.oclip(brush, p1, p2, body)
    if ins:
        return Answer(startsolid=True)
    if f < 0:
        return Answer(startsolid=False)
    if len(normals) != 1:
        msg = f"{m.kind} at {start} -> {end}: {len(normals)} planes at the hit, not one"
        raise ValueError(msg)
    n = normals[0]
    dist = max(oracle.dot(n, c) for c in oracle.hull(brush).corners)
    return Answer(startsolid=False, fraction=f, normal=s.to_world(n), dist=dist)


def mover_frame(m: Mover, v: Vec) -> tuple[float, float, float]:
    """a vector in the mover box's own frame"""
    return oracle.dot(v, m.axes[0]), oracle.dot(v, m.axes[1]), oracle.dot(v, m.axes[2])


def ball_by_box(m: Mover, c: Vec, start: Vec, end: Vec, radius: float) -> tuple[float, bool, Vec]:
    """a box swept against a ball: the ball's centre swept the other way in the box's frame; the normal reversed into
    the world"""
    brush = oracle.hull_brush(w.box_planes(m.mins, m.maxs), MONSTER)
    p1 = mover_frame(m, [c[k] - start[k] for k in range(3)])
    p2 = mover_frame(m, [c[k] - end[k] for k in range(3)])
    f, ins, normals = oracle.sclip(brush, p1, p2, radius)
    if ins or f < 0:
        return f, ins, (0.0, 0.0, 0.0)
    local = normals[0]
    return f, False, tuple(-sum(local[i] * m.axes[i][k] for i in range(3)) for k in range(3))


def ball_by_sphere(c: Vec, start: Vec, end: Vec, reach: float) -> tuple[float, bool, Vec]:
    """a sphere (or a point) swept against a ball, reach the radii summed: the closed form"""
    d = [start[k] - c[k] for k in range(3)]
    if oracle.dot(d, d) <= reach * reach:
        return -1.0, True, (0.0, 0.0, 0.0)
    move = [end[k] - start[k] for k in range(3)]
    a, b = oracle.dot(move, move), oracle.dot(d, move)
    cc = oracle.dot(d, d) - (reach + EPS) ** 2
    if a == 0 or b >= 0 or b * b - a * cc < 0:
        return -1.0, False, (0.0, 0.0, 0.0)
    f = cc / (-b + math.sqrt(b * b - a * cc))
    if f > 1:
        return -1.0, False, (0.0, 0.0, 0.0)
    p = oracle.along(start, end, max(f, 0.0))
    return f, False, oracle.unit([p[k] - c[k] for k in range(3)]) or (0.0, 0.0, 0.0)


def ball_target(s: Shape, m: Mover, start: Vec, end: Vec, grow: float) -> Answer:
    """the mover against the shape's ball (grow: the ball that much larger)"""
    c, big = s.centre(), s.radius() + grow
    if m.is_box():
        f, ins, n = ball_by_box(m, c, start, end, big)
    else:
        f, ins, n = ball_by_sphere(c, start, end, big + m.radius)
    if ins:
        return Answer(startsolid=True)
    if f < 0:
        return Answer(startsolid=False)
    rel = [c[k] - s.org[k] for k in range(3)]
    return Answer(startsolid=False, fraction=f, normal=n, dist=oracle.dot(n, rel) + big)


def answer(s: Shape, m: Mover, start: Vec, end: Vec, *, grow: float = 0.0) -> Answer:
    return (box_target if s.kind == "box" else ball_target)(s, m, start, end, grow)


def plane_bits(n: Vec) -> tuple[int, int] | None:
    """the type (the axis of a +1 axial normal, else 3 + the axis of its largest component) and sign bits of a plane
    along n; None where a component within 1/1024 of 0, or the two largest within 1/1024 of each other, leave them to
    the float's last bits"""
    a = sorted(abs(v) for v in n)
    if any(0 < abs(v) < 1 / 1024 for v in n) or (a[2] - a[1] < 1 / 1024 and a[1] > 0):
        return None
    axial = [i for i in range(3) if n[i] == 1]
    kind = axial[0] if axial else 3 + max(range(3), key=lambda i: abs(n[i]))
    return kind, sum(1 << i for i in range(3) if n[i] < 0)


def query(s: Shape, m: Mover, start: Vec, end: Vec, *, mask: int = ALL) -> Query:
    """the query of a sweep and its answer by the oracle, refused when the answer is not clear: the shape 1/4 unit
    smaller and larger must give the same verdict (start inside, a hit, a miss)"""
    line = q.etrace(start, end, m.words(), (s.kind, s.mins, s.maxs), org=s.org, ang=s.ang, mask=mask)
    r = answer(s, m, start, end)
    small, large = answer(s, m, start, end, grow=-CLEAR), answer(s, m, start, end, grow=CLEAR)
    if len({(x.startsolid, x.fraction >= 0) for x in (r, small, large)}) != 1:
        msg = f"{line}: the oracle's answer is not clear ({r}, {small}, {large})"
        raise ValueError(msg)
    if start == end and r.startsolid and mask & MONSTER:
        return Query(line, inside(start, MONSTER))
    if not mask & MONSTER or r.startsolid or r.fraction < 0:
        # the end point is start + (end - start), which a float need not round back to end
        ended = answer(s, m, end, end).startsolid
        got = stuck(end, all_solid=int(ended)) if mask & MONSTER and r.startsolid else q.nohit(end)
        del got["end"]
        return Query(line, got, near={"end": (tuple(end), POS)})
    exact = {"ss": "0", "as": "0", "pr": "0000:0:0:0000", "sn": "", "sf": "0", "sv": "0", "ct": f"{MONSTER:x}"}
    exact["ent"] = "0"
    bits = plane_bits(r.normal)
    if bits:
        exact.update({"pt": str(bits[0]), "ps": str(bits[1])})
    near = {
        "fr": ((r.fraction,), F),
        "end": (oracle.along(start, end, r.fraction), POS),
        "pn": (tuple(r.normal), UNIT * 4),
        "pd": ((r.dist,), UNIT * 64),
    }
    return Query(line, exact, near=near)


def f32v(v: Vec) -> tuple[float, float, float]:
    return q.f32(v[0]), q.f32(v[1]), q.f32(v[2])


def toward(s: Shape, local: Vec, out: Vec, *, back: float = 80, past: float = 4) -> tuple[Vec, Vec]:
    """a sweep aimed at the shape's point local (in its frame): it starts back units from the point along the frame's
    direction out and ends past units beyond the point, both ends rounded to floats"""
    p = s.at(local)
    d = oracle.unit(s.to_world(out)) or (1.0, 0.0, 0.0)
    return f32v([p[k] + back * d[k] for k in range(3)]), f32v([p[k] - past * d[k] for k in range(3)])


def spots(s: Shape) -> list[tuple[Vec, Vec]]:
    """the points a sweep is aimed at and the directions it comes from, in the frame: a box's three faces, an edge and
    two corners (from directions that enter one face first); a ball's middle and two sides"""
    lo, hi = s.mins, s.maxs
    mid = [(lo[k] + hi[k]) / 2 for k in range(3)]
    if s.kind == "box":
        return [
            ((hi[0], mid[1], mid[2]), (1, 0, 0)),
            ((mid[0], lo[1], mid[2]), (0, -1, 0)),
            ((mid[0], mid[1], hi[2]), (0, 0, 1)),
            ((hi[0], hi[1], mid[2]), (1, 0.7, 0)),
            ((lo[0], mid[1], lo[2]), (-1, 0, -0.6)),
            ((hi[0], lo[1], hi[2]), (1, -0.8, 0.6)),
        ]
    r = (hi[0] - lo[0]) / 2
    return [
        (mid, (1, 0, 0)),
        ((mid[0], mid[1] + r / 2, mid[2]), (1, 0, 0)),
        ((mid[0], mid[1], mid[2] - r / 2), (0, 1, 0)),
    ]


def shape_queries(s: Shape) -> list[Query]:
    """for each mover: the spots, a pass 4 units clear, a start inside (and a position test there), and a sweep far
    away"""
    lo, hi = s.mins, s.maxs
    mid = [(lo[k] + hi[k]) / 2 for k in range(3)]
    side = hi[1] if s.kind == "box" else mid[1] + s.radius()
    out: list[Query] = []
    for m in MOVERS:
        out += [query(s, m, *toward(s, local, d)) for local, d in spots(s)]
        clear = side + 4 + m.reach()
        out.append(query(s, m, f32v(s.at((lo[0] - 120, clear, mid[2]))), f32v(s.at((hi[0] + 40, clear, mid[2])))))
        inner = tuple(round(v * 8) / 8 for v in s.at(mid))  # on the grid of 1/8: inner + 200 is exact
        out += [query(s, m, inner, (inner[0] + 200, inner[1], inner[2])), query(s, m, inner, inner)]
        far = (s.org[0] + 900, s.org[1] - 700, s.org[2] + 300)
        out.append(query(s, m, far, (far[0] - 100, far[1] + 50, far[2])))
    return out


BOX = ((-24.0, -8.0, -12.0), (40.0, 16.0, 12.0))  # not about the origin: the middle is turned too
BALL = ((-12.0, -24.0, -14.0), (28.0, 16.0, 26.0))  # a ball of radius 20 about (8, -4, 6) in the frame
ANGLES = {
    "unturned": (0.0, 0.0, 0.0),
    "yaw": (0.0, 30.0, 0.0),
    "pitch": (30.0, 0.0, 0.0),
    "roll": (0.0, 0.0, 30.0),
    "turned": (20.0, -35.0, 50.0),
}
ORIGIN = (64.0, 32.0, 16.0)


def turned_cases() -> Iterator[Case]:
    for kind, (mins, maxs) in (("box", BOX), ("ball", BALL)):
        where = "three faces, an edge and two corners" if kind == "box" else "its middle and two sides"
        for name, ang in ANGLES.items():
            yield room_case(
                f"cm.etrace.{kind}_{name}",
                "CM-ET-2" if kind == "box" else "CM-ET-3",
                f"a {kind} ({mins} to {maxs} in its frame, at {ORIGIN}, angles {ang}) swept by a point, an upright "
                f"box, a box with axes of its own and a sphere of radius 6: at {where}, a pass 4 units clear, a start "
                "inside (and its position test), and a sweep far away (the bound reject): the oracle's numbers",
                shape_queries(Shape(kind, mins, maxs, ORIGIN, ang)),
            )


def unturned_query(s: Shape, start: Vec, end: Vec, n: Vec, *, bits: tuple[int, int], at: Vec) -> Query:
    """a point's sweep onto a face of the unturned box, worked out by hand and checked by the oracle"""
    f = 1535 / 4096
    r = answer(s, POINT, start, end)
    if abs(r.fraction - f) > 1e-9 or max(abs(r.normal[k] - n[k]) for k in range(3)) > 1e-9:  # noqa: PLR2004
        msg = f"{start} -> {end}: worked out {f} {n}, the oracle says {r.fraction} {r.normal}"
        raise ValueError(msg)
    got = q.nohit(at)
    got.update({"fr": q.bits(f), "pn": q.vbits(*n), "pd": q.bits(16.0), "pt": str(bits[0]), "ps": str(bits[1])})
    got["ct"] = f"{MONSTER:x}"
    line = q.etrace(start, end, POINT.words(), (s.kind, s.mins, s.maxs), org=s.org, ang=s.ang, mask=SHOT)
    return Query(line, got)


def unturned_cases() -> Iterator[Case]:
    s = Shape("box", (-16.0, -16.0, -16.0), (16.0, 16.0, 16.0), (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))
    words = (s.kind, s.mins, s.maxs)
    queries = [
        unturned_query(s, (-64, 0, 0), (64, 0, 0), (-1, 0, 0), bits=(3, 1), at=(-16.03125, 0, 0)),
        unturned_query(s, (64, 0, 0), (-64, 0, 0), (1, 0, 0), bits=(0, 0), at=(16.03125, 0, 0)),
        unturned_query(s, (0, -64, 0), (0, 64, 0), (0, -1, 0), bits=(4, 2), at=(0, -16.03125, 0)),
        unturned_query(s, (0, 0, -64), (0, 0, 64), (0, 0, -1), bits=(5, 4), at=(0, 0, -16.03125)),
        Query(
            q.etrace((-64, 0, 0), (64, 0, 0), POINT.words(), words, org=s.org, ang=s.ang, mask=SOLID_MASK),
            q.nohit((64, 0, 0)),
        ),
        Query(
            q.etrace((0, 0, 0), (0, 0, 0), POINT.words(), words, org=s.org, ang=s.ang, mask=SHOT),
            inside((0, 0, 0), MONSTER),
        ),
    ]
    yield room_case(
        "cm.etrace.unturned",
        "CM-ET-1",
        "a box of -16..16 at the origin, angles 0, swept by a point as cm.trace.box_hull sweeps the box hull: fraction "
        "1535/4096 at each face, the plane at 16; the plane's type and sign bits match BoxOnPlaneSide (+x: 0 and 0, "
        "-x: 3 and 1, -y: 4 and 2, -z: 5 and 4), where the box hull's are 3 and 0, 4 and 0, 5 and 0; the solid mask "
        "passes through (no monster contents), and the position test at the middle is all solid with monster contents",
        queries,
    )


def mask_cases() -> Iterator[Case]:
    queries = []
    for kind, (mins, maxs) in (("box", BOX), ("ball", BALL)):
        s = Shape(kind, mins, maxs, ORIGIN, ANGLES["turned"])
        start, end = toward(s, [(mins[k] + maxs[k]) / 2 for k in range(3)], (1, 0, 0), back=120, past=0)
        inner = tuple(round(v * 8) / 8 for v in s.centre())
        for m in (POINT, SPHERE):
            queries += [query(s, m, start, end, mask=SHOT), query(s, m, start, end, mask=SOLID_MASK)]
            queries.append(query(s, m, inner, inner, mask=SOLID_MASK))
    yield room_case(
        "cm.etrace.masks",
        "CM-ET-4",
        "the turned box and ball, a point and a sphere swept into their middles under the shot mask (a hit with "
        "monster contents) and the solid mask (no monster contents: nothing hit), and a position test at the middle "
        "under the solid mask (not inside)",
        queries,
    )


def timing_cases() -> Iterator[Case]:
    queries = []
    away = (512, 512, 512)
    x, y, z = ((-64, 0, 0), (64, 0, 0)), ((0, -64, 0), (0, 64, 0)), ((0, 0, -64), (0, 0, 64))
    lines = [x, (x[1], x[0]), y, z]
    for kind in ("box", "ball"):
        target = Shape(kind, (-16.0, -16.0, -16.0), (16.0, 16.0, 16.0), (0.0, 0.0, 0.0), (0.0, 30.0, 0.0))
        for m in MOVERS:
            for start, end in lines:
                queries.append(query(target, m, start, end, mask=SHOT))
                far = ([start[k] + away[k] for k in range(3)], [end[k] + away[k] for k in range(3)])
                queries.append(query(target, m, *far))
    yield room_case(
        "cm.etrace.timing",
        "CM-ET-5",
        "for kp-ctest -TimeLoader beside cm.trace.box_hull: its four sweeps against a box of -16..16 and a ball of "
        "radius 16 turned by yaw 30, by each mover, and the same sweeps 512 units away along each axis (answered by "
        "the bound reject): the oracle's numbers",
        queries,
    )


def cases() -> Iterator[Case]:
    yield from unturned_cases()
    yield from turned_cases()
    yield from mask_cases()
    yield from timing_cases()
