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
"""cm_otrace_random.py: seeded random sweeps of turned boxes (CM_OrientedBoxTrace) through the room, the two wedges, the
ramp, the box hull and the gem of formats/cmworld.py, each against formats/cmoracle.py's otrace, which finds each
brush's corners from every three of its planes in double precision and clips the sweep by every plane that can separate
the box from it. Each answer is within cm_trace2.py's tolerances of the oracle's: the same start solid, a fraction near
the oracle's (so never one above it by more than the tolerance: never less contact), the end point near it, and the
normal near the oracle's where one plane is entered last by a clear margin. The boxes are turned by random pitch, yaw
and roll (their axes the rows of the turn, as floats), their sizes and the sweeps' ends multiples of 1/8. A sweep the
oracle cannot answer clearly is left out and another drawn: one whose answer (start solid, a hit) changes when every
plane is moved 1/256 either way, one that meets its plane at a grazing angle (under 8 units of approach along its normal
over the sweep), and one that starts solid and also hits (the engine stops looking at brushes after a hit at fraction
0)."""

import random
from collections.abc import Iterator, Sequence
from dataclasses import dataclass

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_trace2 import POS, UNIT, F
from loaders.formats import bsp
from loaders.formats import cmgeom as geom
from loaders.formats import cmoracle as oracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
SEED = 20261227
PER_CASE = 40
SHIFT = 1.0 / 256  # how far every plane is moved either way to see whether an answer is clear
APPROACH = 8.0  # the least approach along the hit plane's normal over the sweep
SHOT = 0x6000003


class Draw:
    """numbers drawn from Python's seeded generator through random() alone, whose sequence for a seed every Python
    keeps"""

    def __init__(self, seed: int) -> None:
        self.rng = random.Random(seed)  # noqa: S311 (test data, not a secret)

    def uniform(self, lo: float, hi: float) -> float:
        return lo + (hi - lo) * self.rng.random()

    def eighths(self, lo: float, hi: float) -> float:
        """a multiple of 1/8 from lo to hi"""
        steps = int((hi - lo) * 8)
        return lo + min(int(self.rng.random() * (steps + 1)), steps) / 8

    def point(self, lo: Vec, hi: Vec) -> tuple[float, float, float]:
        return self.eighths(lo[0], hi[0]), self.eighths(lo[1], hi[1]), self.eighths(lo[2], hi[2])

    def turned(self) -> oracle.Body:
        """a box of random size, turned by random angles"""
        rows = geom.matrix(self.uniform(-90, 90), self.uniform(0, 360), self.uniform(-180, 180))
        axes = [(q.f32(r[0]), q.f32(r[1]), q.f32(r[2])) for r in rows]
        mins = (-self.eighths(1, 24), -self.eighths(1, 24), -self.eighths(0, 24))
        maxs = (self.eighths(1, 24), self.eighths(1, 24), self.eighths(1, 32))
        return oracle.Body((axes[0], axes[1], axes[2]), mins, maxs)


@dataclass
class Place:
    """where the sweeps are drawn: a map, the brushes the oracle clips, the region the sweeps' ends are in, the head
    node and mask of the queries, and the queries that come first (the box hull's)"""

    name: str
    doc: str
    world: bsp.Bsp
    brushes: list[oracle.Brush]
    region: tuple[Vec, Vec]
    head: str = "world"
    mask: int = -1
    setup: Sequence[Query] = ()


def clear(brushes: list[oracle.Brush], start: Vec, end: Vec, b: oracle.Body, mask: int) -> oracle.Result | None:
    """the oracle's answer, or None when it is not clear (see the module's description)"""
    r = oracle.otrace(brushes, start, end, b, mask)
    out = oracle.otrace(brushes, start, end, b, mask, grow=SHIFT)
    back = oracle.otrace(brushes, start, end, b, mask, grow=-SHIFT)
    if out.startsolid != back.startsolid or (out.fraction < 1) != (back.fraction < 1):
        return None
    if r.startsolid and r.fraction < 1:
        return None
    if r.fraction < 1 and back.fraction - out.fraction > 2 * SHIFT / APPROACH:
        return None
    return r


def answer(line: str, r: oracle.Result, start: Vec, end: Vec, *, steady: bool) -> Query:
    """the query of a sweep and the oracle's answer (steady: the plane entered last is the same with every plane moved
    either way, so the normal is checked too)"""
    if r.startsolid and start == end:
        return Query(line, {"ss": "1", "as": "1", "fr": q.bits(0.0)})
    if r.startsolid:
        return Query(line, {"ss": "1"}, near={"fr": ((r.fraction,), F)})
    if r.fraction == 1:
        return Query(line, q.nohit(end))
    at = tuple(start[i] + r.fraction * (end[i] - start[i]) for i in range(3))
    near = {"fr": ((r.fraction,), F), "end": (at, POS)}
    if steady:
        near["pn"] = (tuple(r.normals[0]), UNIT)
    return Query(line, {"ss": "0", "as": "0"}, near=near)


def same_normal(a: oracle.Result, b: oracle.Result) -> bool:
    return (
        len(a.normals) == 1
        and len(b.normals) == 1
        and max(abs(a.normals[0][k] - b.normals[0][k]) for k in range(3)) < 1e-6  # noqa: PLR2004
    )


def sweeps(draw: Draw, place: Place, count: int) -> list[Query]:
    """count random sweeps of turned boxes from and to points of the place's region, each answered clearly by the
    oracle"""
    out: list[Query] = []
    while len(out) < count:
        b = draw.turned()
        start = draw.point(*place.region)
        end = start if draw.uniform(0, 1) < 0.1 else draw.point(*place.region)  # noqa: PLR2004 (a position test now and then)
        r = clear(place.brushes, start, end, b, place.mask)
        if r is None:
            continue
        steady = r.fraction < 1 and same_normal(
            oracle.otrace(place.brushes, start, end, b, place.mask, grow=SHIFT),
            oracle.otrace(place.brushes, start, end, b, place.mask, grow=-SHIFT),
        )
        line = q.otrace(start, end, b.mins, b.maxs, b.axes, head=place.head, mask=place.mask)
        out.append(answer(line, r, start, end, steady=steady))
    return out


def place_cases(draw: Draw, place: Place, count: int) -> Iterator[Case]:
    for k in range(count // PER_CASE):
        queries = sweeps(draw, place, PER_CASE)
        yield ctrace(
            f"cm.otrace.random_{place.name}_{k + 1}", "CM-OT-15", place.doc, place.world, [*place.setup, *queries]
        )


def cases() -> Iterator[Case]:
    draw = Draw(SEED)
    room = w.room()
    doc = "random turned boxes swept through the room's lane of brushes and against its walls, every mask"
    yield from place_cases(
        draw, Place("room", doc, room, oracle.brushes(room), ((-500, -200, -200), (500, 200, 200))), 120
    )
    wedge = w.wedge()
    for model in (1, 2):
        doc = (
            f"random turned boxes swept at the wedge *{model} ({'without' if model == 1 else 'with'} the plane x = 128)"
        )
        region = ((-48, -96, -48), (176, 96, 144))
        yield from place_cases(
            draw, Place(f"wedge{model}", doc, wedge, oracle.brushes(wedge, model), region, f"model:{model}"), 40
        )
    ramp = w.ramp()
    doc = "random turned boxes swept up, down and across the ramp and its crest onto the platform"
    yield from place_cases(draw, Place("ramp", doc, ramp, oracle.brushes(ramp), ((-48, -96, -32), (432, 96, 160))), 80)
    hull = oracle.hull_brush(w.box_planes((-16, -16, -16), (16, 16, 16)), 0x2000000)
    setup = [Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(len(room.nodes))})]
    doc = "random turned boxes swept at the box hull of a box of -16..16 under the shot mask"
    region = ((-64, -64, -64), (64, 64, 64))
    yield from place_cases(draw, Place("hull", doc, room, [hull], region, "box", SHOT, setup), 40)
    gem = w.gem()
    doc = "random turned boxes swept at the gem, a brush of eight slanted faces cut by six caps"
    region = ((-128, -128, -112), (128, 128, 112))
    yield from place_cases(draw, Place("gem", doc, gem, oracle.brushes(gem), region), 40)
