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
"""cm_strace_random.py: seeded random sweeps of spheres (CM_ShapeTrace) through the room, the two wedges, the ramp, the
box hull and the course of formats/cmworld.py, each against formats/cmoracle.py's strace, which follows the exact
distance from the centre to each brush along the sweep (from the brush's faces, edges and corners, its corners from
every three of its planes in double precision) and finds where it first comes down to the radius and 1/32. Each answer
is within cm_trace2.py's tolerances of the oracle's: the same start solid, a fraction near the oracle's (never one above
it by more than the tolerance: never less contact), the end point near it, and the normal near the oracle's where the
same brush is met with every plane moved; the oracle's fraction is never below that of the brushes' planes moved out by
the radius alone (checked when the case is made), so neither is the engine's beyond the tolerance. The radii and the
sweeps' ends are multiples of 1/8. A sweep the oracle cannot answer clearly is left out and another drawn: one whose
answer (start solid, a hit) changes when the sphere is 1/256 larger or smaller, one that meets the brush at a grazing
angle (under 8 units of approach along the normal over the sweep), and one that starts solid and also hits (the engine
stops looking at brushes after a hit at fraction 0)."""

from collections.abc import Iterator

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_otrace_random import APPROACH, SEED, SHIFT, SHOT, Draw, Place, answer
from loaders.formats import cmoracle as oracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

PER_CASE = 40


def clear(place: Place, start: oracle.Vec, end: oracle.Vec, radius: float) -> tuple[oracle.Result, bool] | None:
    """the oracle's answer and whether its normal is steady, or None when it is not clear (see the module's
    description)"""
    r = oracle.strace(place.brushes, start, end, radius, place.mask)
    out = oracle.strace(place.brushes, start, end, radius, place.mask, grow=SHIFT)
    back = oracle.strace(place.brushes, start, end, radius, place.mask, grow=-SHIFT)
    if out.startsolid != back.startsolid or (out.fraction < 1) != (back.fraction < 1):
        return None
    if r.startsolid and r.fraction < 1:
        return None
    if r.fraction < 1:
        sweep = [end[k] - start[k] for k in range(3)]
        if -oracle.dot(r.normals[0], sweep) < APPROACH:
            return None
        planes = oracle.planes_strace(place.brushes, start, end, radius, place.mask)
        if r.fraction < planes.fraction - 1e-9:
            msg = f"strace {start} {end} {radius}: the oracle gives more contact than the moved planes"
            raise ValueError(msg)
    steady = r.fraction < 1 and len(r.normals) == len(out.normals) == len(back.normals) == 1
    same = [id(b) for b in r.hit_brushes] == [id(b) for b in out.hit_brushes] == [id(b) for b in back.hit_brushes]
    return r, steady and same


def sweeps(draw: Draw, place: Place, count: int) -> list[Query]:
    """count random sweeps of spheres from and to points of the place's region, each answered clearly by the oracle"""
    out: list[Query] = []
    while len(out) < count:
        radius = draw.eighths(0.5, 24)
        start = draw.point(*place.region)
        end = start if draw.uniform(0, 1) < 0.1 else draw.point(*place.region)  # noqa: PLR2004 (a position test now and then)
        got = clear(place, start, end, radius)
        if got is None:
            continue
        line = q.strace(start, end, radius, head=place.head, mask=place.mask)
        out.append(answer(line, got[0], start, end, steady=got[1]))
    return out


def place_cases(draw: Draw, place: Place, count: int) -> Iterator[Case]:
    for k in range(count // PER_CASE):
        queries = sweeps(draw, place, PER_CASE)
        yield ctrace(
            f"cm.strace.random_{place.name}_{k + 1}", "CM-SPH-15", place.doc, place.world, [*place.setup, *queries]
        )


def cases() -> Iterator[Case]:
    draw = Draw(SEED)
    room = w.room()
    doc = "random spheres swept through the room's lane of brushes and against its walls"
    yield from place_cases(
        draw, Place("room", doc, room, oracle.brushes(room), ((-500, -200, -200), (500, 200, 200))), 80
    )
    wedge = w.wedge()
    for model in (1, 2):
        doc = f"random spheres swept at the wedge *{model} ({'without' if model == 1 else 'with'} the plane x = 128)"
        region = ((-48, -96, -48), (176, 96, 144))
        yield from place_cases(
            draw, Place(f"wedge{model}", doc, wedge, oracle.brushes(wedge, model), region, f"model:{model}"), 40
        )
    ramp = w.ramp()
    doc = "random spheres swept up, down and across the ramp and its crest onto the platform"
    yield from place_cases(draw, Place("ramp", doc, ramp, oracle.brushes(ramp), ((-48, -96, -32), (432, 96, 160))), 80)
    hull = oracle.hull_brush(w.box_planes((-16, -16, -16), (16, 16, 16)), 0x2000000)
    setup = [Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(len(room.nodes))})]
    doc = "random spheres swept at the box hull of a box of -16..16 under the shot mask"
    region = ((-64, -64, -64), (64, 64, 64))
    yield from place_cases(draw, Place("hull", doc, room, [hull], region, "box", SHOT, setup), 40)
    course = w.course()
    doc = "random spheres swept at the course's step k, turned step k30 and the floor's seam beneath them"
    region = ((-64, -192, 8), (640, 1280, 96))
    yield from place_cases(draw, Place("course", doc, course, oracle.brushes(course), region), 40)
