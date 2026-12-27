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
"""cm_strace.py: CM_ShapeTrace and CM_TransformedShapeTrace for a sphere, swept through the room, the wedge, the ramp
and the course of formats/cmworld.py (read their descriptions first).

How the answers are worked out. A sphere of radius r meets a brush where its centre comes within r of it: the brush with
its faces moved out by r, its edges rounded into cylinders and its corners into balls of radius r. The engine stops
1/32 unit before that surface, so at a hit the centre is R = r + 1/32 from the brush. On a face this is the box trace's
plane moved out by the sphere's reach r along its normal, so a sweep onto a face answers as cm_trace.py's numbers say,
and on an axial face as the cube of half side r does, bit for bit: f = (d1 - 1/32) / (d1 - d2), whole numbers over
powers of two where the sweep is axial and starts on a multiple of 1/32. At an edge the centre meets the cylinder of
radius R about the edge's line: swept across an edge at a height h above (or below) it, it stops where its distance
along the sweep from the edge is sqrt (R^2 - h^2), and the answer's normal points from the edge to the centre, at
asin (h / R) from the sweep's level (so the contact point endpos - r * normal is 1/32 off the edge along the normal, and
endpos - R * normal is on it); at a corner the centre meets the ball of radius R about it. The answer's plane there has
that normal, at the brush's greatest extent along it, with the surface of the side the sweep entered by the brush's
planes moved out. These answers are near the numbers worked out here within cm_trace2.py's tolerances, and each is
checked against formats/cmoracle.py's strace (the distance from the centre to the brush followed along the sweep) when
the case is made. A start within r of a brush is inside it (start solid; all solid when the end is too); a start the
moved planes take in but farther than r from the brush, beside an edge or a corner, is outside. A radius of 0 is a
point: the box trace's point, bit for bit."""

import math
from collections.abc import Iterator, Sequence

from loaders.cases import Answers, Case, Query, ctrace
from loaders.cases import cm_trace as box
from loaders.cases.cm_otrace import pinned_answers
from loaders.cases.cm_trace import PLAYER, SHOT, SOLID_MASK, fr, hit, inside, stuck
from loaders.cases.cm_trace2 import POS, UNIT, F
from loaders.formats import bsp
from loaders.formats import cmoracle as oracle
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w

Vec = Sequence[float]
ALL = -1
EPS = 1.0 / 32  # the distance the engine stops short of a brush
Contact = tuple[float, Vec]  # where a sweep meets a brush and the answer's normal there
COURSE = w.course()
COURSE_BRUSHES = oracle.brushes(COURSE)


def strace(
    start: Vec,
    end: Vec,
    radius: float,
    *,
    mask: int = ALL,
    head: str = "world",
    org: Vec | None = None,
    ang: Vec | None = None,
) -> str:
    return q.strace(start, end, radius, head=head, mask=mask, org=org, ang=ang)


def course_case(name: str, part: str, doc: str, queries: list[Query]) -> Case:
    return ctrace(name, part, doc, COURSE, queries)


def plane_kind(n: Vec) -> tuple[int, int]:
    """the type (the axis of an axial normal, else 3 + the axis of the largest component, the first on a tie) and the
    sign bits of a plane"""
    axial = [i for i in range(3) if abs(n[i]) == 1]
    kind = axial[0] if axial else 3 + max(range(3), key=lambda i: abs(n[i]))
    return kind, sum(1 << i for i in range(3) if n[i] < 0)


def extent(brush: oracle.Brush, n: Vec) -> float:
    """the brush's greatest extent along n"""
    return max(oracle.dot(n, c) for c in oracle.hull(brush).corners)


def agree(brushes: Sequence[oracle.Brush], start: Vec, end: Vec, radius: float, contact: Contact) -> None:
    """the oracle's answer must be the fraction and normal worked out by hand (a check of the working)"""
    f, normal = contact
    r = oracle.strace(brushes, start, end, radius, ALL)
    off = [max(abs(n[k] - normal[k]) for k in range(3)) for n in r.normals]
    if abs(r.fraction - f) > 1e-6 or not off or max(off) > 1e-6:  # noqa: PLR2004
        msg = f"strace {start} {end} {radius}: worked out {f} {normal}, the oracle says {r.fraction} {r.normals}"
        raise ValueError(msg)


def rounded(
    line: str,
    start: Vec,
    end: Vec,
    contact: Contact,
    surface: str | None,
    *,
    dist: float,
    kind: tuple[int, int] | None = None,
) -> Query:
    """the answer of a sweep that meets a brush's edge or corner at the contact (the fraction and the normal; the
    plane's distance the brush's extent along it): the fraction, end point, normal and distance near these, the
    plane's type and sign bits where given, the surface of the side the moved planes entered (None: two brushes meet
    the sweep there, and which is first is pinned, not worked out), the brush's contents (solid)"""
    f, normal = contact
    exact = {"ss": "0", "as": "0", "pr": "0000:0:0:0000", "sf": "0", "sv": "0", "ct": "1", "ent": "0"}
    if surface is not None:
        exact["sn"] = surface
    if kind is not None:
        exact.update({"pt": str(kind[0]), "ps": str(kind[1])})
    near = {
        "fr": ((f,), F),
        "end": (oracle.along(start, end, f), POS),
        "pn": (tuple(normal), UNIT),
        "pd": ((dist,), UNIT * 64),
    }
    return Query(line, exact, near=near)


def on_face(
    line: str, start: Vec, end: Vec, f: float, *, plane: tuple[Vec, float], surface: str, kind: tuple[int, int]
) -> Query:
    """the answer of a sweep that meets a face whose plane (normal, distance) is not axial: the plane exact (the map's),
    the fraction and end point near f"""
    exact = {
        "ss": "0",
        "as": "0",
        "pn": q.vbits(*plane[0]),
        "pd": q.bits(plane[1]),
        "pt": str(kind[0]),
        "ps": str(kind[1]),
        "pr": "0000:0:0:0000",
        "sn": surface,
        "sf": "0",
        "sv": "0",
        "ct": "1",
        "ent": "0",
    }
    return Query(line, exact, near={"fr": ((f,), F), "end": (oracle.along(start, end, f), POS)})


def face_fraction(plane: tuple[Vec, float], radius: float, start: Vec, end: Vec) -> float:
    """where a sweep meets the plane moved out by the radius, 1/32 before it"""
    n, d = plane
    d1 = oracle.dot(n, start) - d - radius
    d2 = oracle.dot(n, end) - d - radius
    return (d1 - EPS) / (d1 - d2)


# ---- radius 0, and faces ----


def point_cases() -> Iterator[Case]:
    """cm_trace's point sweeps as spheres of radius 0, each answered as its pinned answer (answers/cm_trace.txt)"""
    pinned = pinned_answers()
    zero = q.vec(0, 0, 0)
    for c in box.cases():
        if not isinstance(c.engine, Answers) or not c.bsp:
            continue
        queries = []
        for i, query in enumerate(c.engine.queries):
            words = query.line.split(" ")
            answer = pinned.get(f"{c.name} {i}")
            if words[0] == "trace" and words[3] == zero and words[4] == zero and answer:
                line = " ".join(["strace", words[1], words[2], "0.0", *words[5:]])
                queries.append(Query(line, q.parse_answer(answer)[1]))
            elif words[0] == "box":
                queries.append(query)
        if any(x.line.startswith("strace") for x in queries):
            yield ctrace(
                f"cm.strace.point_{c.name.split('.', 1)[1].replace('.', '_')}",
                "CM-SPH-1",
                f"{c.name}'s point traces as spheres of radius 0: each answer is the point's pinned answer "
                f"(answers/cm_trace.txt), bit for bit. Theirs: {c.doc}",
                c.bsp,
                queries,
            )


def cube_cases() -> Iterator[Case]:
    s = box.S
    pairs = [
        # s's -x face: d1 = 256 - 16 - 192 = 48, d1 - d2 = 256
        ((192, 0, 0), (448, 0, 0), 16, hit(fr(1535, 8192), (239.96875, 0, 0), ("nx", -256), s["nx"], 1)),
        # its +z face: d1 = 128 - 64 - 8 = 56, d1 - d2 = 128
        ((320, 0, 128), (320, 0, 0), 8, hit(fr(1791, 4096), (320, 0, 72.03125), ("pz", 64), s["pz"], 1)),
        # its +y face: d1 = 160 - 64 - 12 = 84
        ((320, 160, 0), (320, 32, 0), 12, hit(fr(2687, 4096), (320, 76.03125, 0), ("py", 64), s["py"], 1)),
        # its -z face (no surface): d1 = 160 - 64 - 8 = 88
        ((320, 0, -160), (320, 0, -32), 8, hit(fr(2815, 4096), (320, 0, -72.03125), ("nz", 64), s["nz"], 1)),
        # its +x face from 1/64 outside the moved plane: d1 = 1/64, the entry at -1/2, the hit at fraction 0
        ((392.015625, 0, 0), (360.015625, 0, 0), 8, hit(q.bits(0.0), (392.015625, 0, 0), ("px", 384), s["px"], 1)),
    ]
    queries = []
    for start, end, r, answer in pairs:
        queries.append(Query(box.trace(start, end, ((-r, -r, -r), (r, r, r))), answer))
        queries.append(Query(strace(start, end, r), answer))
    yield box.room_case(
        "cm.strace.axial_faces",
        "CM-SPH-2",
        "spheres of radius 16, 8 and 12 swept onto s's -x, +z, +y and -z faces, each beside the cube of half side r: "
        "where the sphere touches a face away from its edges the plane moved out by r is the cube's, and the answers "
        "are the cube's, bit for bit (d1 = 48, 56, 84, 88 with d1 - d2 = 256 or 128); from 1/64 outside the moved +x "
        "face the entry is at -1/2 and the hit at fraction 0",
        queries,
    )


def slope_cases() -> Iterator[Case]:
    wedge = w.wedge()
    w1 = oracle.brushes(wedge, 1)
    slope = ((q.f32(0.6), 0.0, q.f32(0.8)), q.f32(76.8))
    queries = []
    for r in (8.0, 16.0):
        start, end = (64, 0, 100), (64, 0, 0)
        f = face_fraction(slope, r, start, end)
        agree(w1, start, end, r, (f, slope[0]))
        queries.append(
            on_face(strace(start, end, r, head="model:1"), start, end, f, plane=slope, surface="t2/wd_sl", kind=(5, 0))
        )
    yield ctrace(
        "cm.strace.slope_face",
        "CM-SPH-3",
        "spheres of radius 8 and 16 dropped onto the wedge's slanted face (*1, 0.6 x + 0.8 z = 76.8) at x = 64: each "
        "comes to rest with its centre R from the face along its normal, where the face's plane moved out by r stops "
        "it (fraction (d1 - 1/32) / (d1 - d2), d1 = 0.8 * 100 + 38.4 - 76.8 - r), on the face's own plane: where a box "
        "of half side r would rest 0.4 r higher on its corner",
        wedge,
        queries,
    )
    yield from ramp_cases()


def ramp_cases() -> Iterator[Case]:
    ramp = w.ramp()
    brushes = oracle.brushes(ramp)
    slope = (q.f32(-0.6), 0.0, q.f32(0.8))
    queries = []
    for r, gap in ((8.0, 1 / 16), (16.0, 1 / 4)):
        lift = r + gap
        start = (q.f32(40 + lift * slope[0]), 0.0, q.f32(30 + lift * slope[2]))
        end = (q.f32(160 + lift * slope[0]), 0.0, q.f32(120 + lift * slope[2]))
        planes = oracle.planes_strace(brushes, start, end, r, ALL)
        if oracle.strace(brushes, start, end, r, ALL).fraction != 1 or planes.fraction == 1:
            msg = "the ramp's roll does not pass the crest by the rounding alone"
            raise ValueError(msg)
        queries.append(Query(strace(start, end, r), q.nohit(end)))
    # dropped onto the crest from above x = 124: the centre meets the cylinder about the crest's line (x 128, z 96)
    for r in (8.0, 16.0):
        start, end = (124, 0, 160), (124, 0, 64)
        reach = r + EPS
        z = 96 + math.sqrt(reach * reach - 16)
        f = (160 - z) / 96
        normal = (-4 / reach, 0.0, (z - 96) / reach)
        agree(brushes, start, end, r, (f, normal))
        queries.append(rounded(strace(start, end, r), start, end, (f, normal), None, dist=extent(brushes[1], normal)))
    yield ctrace(
        "cm.strace.ramp_crest",
        "CM-SPH-3",
        "spheres of radius 8 and 16 rolled up the ramp (1/16 and 1/4 off its slope, along it from above x = 40 to "
        "above x = 160) past the crest x = 128, z = 96: the brush rounded by the radius lets them over (the crest "
        "is an edge of both brushes, farther than R from the centre all the way), where the planes moved out by r "
        "(the platform's top at 96 + r and its -x face at 128 - r) would stop them. Dropped onto the crest above "
        "x = 124 they meet its edge, the centre at z = 96 + sqrt (R^2 - 16), the normal from the edge to the centre "
        "(-4, 0, z - 96) / R: the crest is an edge of both brushes (the wedge's a little higher, its slope's normal "
        "not exact in a float), so which brush's surface the answer has is pinned, not worked out",
        ramp,
        queries,
    )


# ---- a step's edge, turned and not, and its corner ----

F1, F2, K, BEAM, THIN, WALL, CEILING, K30, K45 = range(9)  # the course's brushes, in its description's order
TENTHS = (1, 3, 5, 7, 9)  # the heights of the edge below the centre, in tenths of the radius


def edge_on(start: Vec, end: Vec, radius: float, plane: tuple[Vec, float], top: float) -> tuple[float, Vec]:
    """where a level sweep meets the edge of a face (plane, its normal level) with a top face at z = top, the centre
    above the edge, and the normal there: the centre's level distance in front of the face is sqrt (R^2 - h^2)"""
    n, d = plane
    length = math.hypot(n[0], n[1])
    reach = radius + EPS
    h = start[2] - top
    run = math.sqrt(reach * reach - h * h)
    s1, s2 = ((oracle.dot(n, p) - d) / length for p in (start, end))
    f = (s1 - run) / (s1 - s2)
    return f, (n[0] / length * run / reach, n[1] / length * run / reach, h / reach)


def step_queries(number: int, at: tuple[float, float], u: tuple[float, float], radius: float) -> list[Query]:
    """level sweeps of a sphere along u at a step's -u face (brush number of the course, its face's middle at `at`)
    from 128 before it: across its top edge at TENTHS of the radius below the centre, and onto the face with the edge
    half the radius above the centre"""
    brush = COURSE_BRUSHES[number]
    plane = brush.planes[1 if number == K else 0]  # the -x side of a box brush, the -u side of a turned step
    tag = {K: "k_nx", K30: "k30_nu", K45: "k45_nu"}[number]
    out = []
    for tenth in TENTHS:
        z = q.f32(32 + tenth * radius / 10)
        start = (q.f32(at[0] - 128 * u[0]), q.f32(at[1] - 128 * u[1]), z)
        end = (q.f32(at[0] + 128 * u[0]), q.f32(at[1] + 128 * u[1]), z)
        f, normal = edge_on(start, end, radius, plane, 32)
        agree(COURSE_BRUSHES, start, end, radius, (f, normal))
        kind = None if number == K45 else plane_kind(normal)
        line = strace(start, end, radius)
        out.append(rounded(line, start, end, (f, normal), f"t2/{tag}", dist=extent(brush, normal), kind=kind))
    z = 32 - radius / 2
    start = (q.f32(at[0] - 128 * u[0]), q.f32(at[1] - 128 * u[1]), z)
    end = (q.f32(at[0] + 128 * u[0]), q.f32(at[1] + 128 * u[1]), z)
    f = face_fraction(plane, radius, start, end)
    agree(COURSE_BRUSHES, start, end, radius, (f, oracle.unit(plane[0]) or plane[0]))
    out.append(
        on_face(strace(start, end, radius), start, end, f, plane=plane, surface=f"t2/{tag}", kind=plane_kind(plane[0]))
    )
    return out


def step_cases() -> Iterator[Case]:
    for r in (8.0, 16.0):
        yield course_case(
            f"cm.strace.step_edge_r{int(r)}",
            "CM-SPH-4",
            f"a sphere of radius {r:g} swept level along x at y = 0 from x = 128 into the step k (its -x face x = 256, "
            "its top z = 32), with the edge 0.1, 0.3, 0.5, 0.7 and 0.9 r below the centre: it meets the edge where "
            "its centre is sqrt (R^2 - h^2) before x = 256, R = r + 1/32, and the normal points from the edge to the "
            "centre, (-sqrt (R^2 - h^2), 0, h) / R: asin (h / R) above the level, so endpos - R * normal is on the "
            "edge. The plane's type is 3 while the normal is nearer x than z (h / R under 0.707), else 5; its sign "
            "bits 1; its distance the step's extent along the normal, (-256 sqrt (R^2 - h^2) + 32 h) / R; the "
            "surface the -x face's, which the moved planes enter. With the edge r / 2 above the centre the sphere "
            "meets the face itself: the cube's answer, fraction (128 - r - 1/32) / 256",
            step_queries(K, (256, 0), (1.0, 0.0), r),
        )
        for number, yaw, y in ((K30, 30, 1024), (K45, 45, 2048)):
            a = math.radians(yaw)
            u = (math.cos(a), math.sin(a))
            yield course_case(
                f"cm.strace.step_edge_yaw{yaw}_r{int(r)}",
                "CM-SPH-4",
                f"the same sweeps at the step turned {yaw} degrees about z (k{yaw}), along its length u = (cos {yaw}, "
                f"sin {yaw}, 0) from 128 before the middle of its -u face (x 256, y {y}), the points rounded to "
                "floats: the edge's normal is (-u sqrt (R^2 - h^2), h) / R, with u the face's normal as the map holds "
                "it, made unit length; the fraction is where the centre's level distance from the face comes down "
                "to sqrt (R^2 - h^2). The face's own hit has the map's plane, bit for bit"
                + (" (its type 3: the normal's x and y are the same float)" if yaw == 45 else ""),  # noqa: PLR2004
                step_queries(number, (256, y), u, r),
            )
    queries = []
    for r, a in ((8.0, 3.0), (16.0, 6.0)):
        reach = r + EPS
        start, end = (128, -128 - a, 32 + a), (384, -128 - a, 32 + a)
        run = math.sqrt(reach * reach - 2 * a * a)
        f = (128 - run) / 256
        normal = (-run / reach, -a / reach, a / reach)
        agree(COURSE_BRUSHES, start, end, r, (f, normal))
        line = strace(start, end, r)
        dist = extent(COURSE_BRUSHES[K], normal)
        queries.append(rounded(line, start, end, (f, normal), "t2/k_nx", dist=dist, kind=plane_kind(normal)))
    yield course_case(
        "cm.strace.step_corner",
        "CM-SPH-4",
        "spheres of radius 8 and 16 swept level along x past the step k's corner x = 256, y = -128, z = 32, their "
        "centres 3 (6) units beside it in -y and above it: the centre meets the ball of radius R about the corner, "
        "sqrt (R^2 - 2 a^2) before x = 256, and the normal is (-sqrt (R^2 - 2 a^2), -a, a) / R",
        queries,
    )


# ---- the head: small spheres swept fast at walls, a ceiling and a beam ----


def without(answer: dict[str, str], *keys: str) -> dict[str, str]:
    """the answer's fields but those named"""
    return {k: v for k, v in answer.items() if k not in keys}


def head_queries(r: float, length: float) -> list[Query]:
    """the sweeps of cm.strace.head_r*: the wall h head on and at 30 and 60 degrees, the ceiling c, the beam b's lower
    edge, the wall's outer corner (and just clear of it), along the wall closing to within 1/32 (and to 1/16) and
    through the thin wall t, each `length` long and meeting what it meets half way"""
    half = length / 2
    out = []
    head_on = fr(int(32 * half - 1), int(32 * length))
    start: Vec = (2048 - r - half, 0, 256)
    end: Vec = (start[0] + length, 0, 256)
    out.append(
        Query(strace(start, end, r), hit(head_on, (2048 - r - EPS, 0, 256), ("nx", -2048), ("t2/h_nx", 0, 0), 1))
    )
    wall = ((-1.0, 0.0, 0.0), -2048.0)
    for angle in (30, 60):
        a = math.radians(angle)
        start = (q.f32(2048 - r - half * math.cos(a)), q.f32(-half * math.sin(a)), 256)
        end = (q.f32(start[0] + length * math.cos(a)), q.f32(start[1] + length * math.sin(a)), 256)
        f = face_fraction(wall, r, start, end)
        agree(COURSE_BRUSHES, start, end, r, (f, wall[0]))
        out.append(on_face(strace(start, end, r), start, end, f, plane=wall, surface="t2/h_nx", kind=(0, 1)))
    start, end = (2816, 0, 640 - r - half), (2816, 0, 640 - r + half)
    out.append(Query(strace(start, end, r), hit(head_on, (2816, 0, 640 - r - EPS), ("nz", -640), ("t2/c_nz", 0, 0), 1)))
    reach = r + EPS
    run = math.sqrt(reach * reach - r * r / 4)
    for name, face, start, normal in (
        ("t2/b_nx", 1024, (q.f32(1024 - run - half), 0, 96 - r / 2), (-run / reach, 0.0, -r / 2 / reach)),
        ("t2/h_nx", 2048, (q.f32(2048 - run - half), -512 - r / 2, 256), (-run / reach, -r / 2 / reach, 0.0)),
    ):
        end = (q.f32(start[0] + length), start[1], start[2])
        f = (face - run - start[0]) / (end[0] - start[0])
        agree(COURSE_BRUSHES, start, end, r, (f, normal))
        brush = COURSE_BRUSHES[BEAM if name == "t2/b_nx" else WALL]
        dist = extent(brush, normal)
        out.append(rounded(strace(start, end, r), start, end, (f, normal), name, dist=dist, kind=plane_kind(normal)))
    start, end = (2048 - r - half, -512 - r - 1 / 16, 256), (2048 - r + half, -512 - r - 1 / 16, 256)
    out.append(Query(strace(start, end, r), q.nohit(end)))
    start, end = (2048 - r - 1, -half, 256), (2048 - r + 1 / 2, half, 256)
    out.append(on_face(strace(start, end, r), start, end, 31 / 48, plane=wall, surface="t2/h_nx", kind=(0, 1)))
    cube = ((-r, -r, -r), (r, r, r))
    for gap in (1 / 64, 1 / 16):
        end = (2048 - r - gap, half, 256)
        out += [Query(strace(start, end, r), q.nohit(end)), Query(box.trace(start, end, cube), q.nohit(end))]
    start, end = (1536 - r - half, 0, 128), (1536 - r + half, 0, 128)
    out.append(
        Query(strace(start, end, r), hit(head_on, (1536 - r - EPS, 0, 128), ("nx", -1536), ("t2/t_nx", 0, 0), 1))
    )
    return out


def head_cases() -> Iterator[Case]:
    for r in (8.0, 12.0, 16.0):
        yield course_case(
            f"cm.strace.head_r{int(r)}",
            "CM-SPH-12",
            f"a rider's head, a sphere of radius {r:g} high above the floor, swept 64 and then 512 units (several "
            "radii) at what it meets half way: the wall h head on (its -x face x = 2048: d1 = L / 2, fraction "
            "(L / 2 - 1/32) / L, the end r + 1/32 before the face) and at 30 and 60 degrees from its normal (the "
            "face's plane, the fraction where the moved plane is reached); the ceiling c from below (its -z face "
            "z = 640); the beam b's lower edge (x 1024, z 96), the centre r / 2 below it, and the wall's outer "
            "corner (x 2048, y -512, upright), the centre r / 2 beside it: each met half way, the normal from the "
            "edge to the centre, (-sqrt (R^2 - r^2 / 4), 0, -r / 2) / R and (-sqrt (R^2 - r^2 / 4), -r / 2, 0) / R; "
            "past the corner r + 1/16 beside it, nothing; along the wall closing from 1 in front of the moved face to "
            "1/2 behind it (a shallow hit at (1 - 1/32) / (3/2) = 31/48), and from 1 to 1/64 and to 1/16 in front of "
            "it: nothing, as for the cube of half side r (the walk, as the box trace's, reaches the wall's leaf only "
            "where the sweep crosses its node plane moved out by r, so a sweep that ends within 1/32 of the moved face "
            "is not stopped; it ends farther than r from the wall); "
            "through the thin wall t (x 1536..1537), stopped before it as before a thick one",
            [*head_queries(r, 64), *head_queries(r, 512)],
        )


# ---- Fable's: chained sweeps, the seam, starts near the moved plane, the overshoot, far and odd radii ----


def chain_queries(r: float) -> list[Query]:
    """a sphere dropped onto the floor, rolled on its skin across the seam into the step k, slid along the step's face
    and pushed into it; then swept onto the step's edge, slid along it, lifted off it and rolled over the step's top"""
    skin = r + EPS
    k_nx = ("t2/k_nx", 0, 0)
    face = 256 - r - EPS
    into = fr(int(32 * (64 - r) - 1), 4096)
    out = [
        Query(
            strace((-512, 0, r + 64), (-512, 0, r - 64), r),
            hit(fr(2047, 4096), (-512, 0, skin), ("pz", 0), ("t2/f1_pz", 0, 0), 1),
        ),
        Query(strace((-512, 0, skin), (-64, 0, skin), r), q.nohit((-64, 0, skin))),
        Query(strace((-64, 0, skin), (192, 0, skin), r), q.nohit((192, 0, skin))),
        Query(strace((192, 0, skin), (320, 0, skin), r), hit(into, (face, 0, skin), ("nx", -256), k_nx, 1)),
        Query(strace((face, 0, skin), (face, 96, skin), r), q.nohit((face, 96, skin))),
        Query(
            strace((face, 96, skin), (face + 32, 128, skin), r),
            hit(q.bits(0.0), (face, 96, skin), ("nx", -256), k_nx, 1),
        ),
    ]
    z = 32 + r / 2
    start, end = (128, 0, z), (384, 0, z)
    f, normal = edge_on(start, end, r, COURSE_BRUSHES[K].planes[1], 32)
    out.append(
        rounded(strace(start, end, r), start, end, (f, normal), "t2/k_nx", dist=extent(COURSE_BRUSHES[K], normal))
    )
    at = (q.f32(128 + 256 * f), 0.0, z)
    over = (at[0], 0.0, z + r)
    out += [
        Query(strace(at, (at[0], 64, z), r), q.nohit((at[0], 64, z))),
        Query(strace(at, over, r), q.nohit(over)),
        Query(strace(over, (400, 0, z + r), r), q.nohit((400, 0, z + r))),
    ]
    return out


def chain_cases() -> Iterator[Case]:
    for r in (8.0, 16.0):
        yield course_case(
            f"cm.strace.chain_r{int(r)}",
            "CM-SPH-13",
            f"chained sweeps of a sphere of radius {r:g}, each from where the last stopped: dropped 128 onto the floor "
            "f1 (d1 = 64: it rests on its skin, r + 1/32 above the floor), rolled on the skin to x = -64 and across "
            "the seam x = 0, where f1 and f2 share the plane z = 0, to x = 192 (no stop, no bump: d1 = d2 = 1/32 for "
            "both tops), into the step k (d1 = 64 - r), slid along its face (d1 = d2 = 1/32) and pushed into it (an "
            "entry at fraction 0). Then swept onto the step's edge with the edge r / 2 below the centre, and from "
            "where it stopped (the float nearest to the answer's end) slid 64 along the edge, lifted r off it and "
            "rolled over the step's top 1.5 r above it: none of these meets anything",
            chain_queries(r),
        )
    seam_z = 8 + 1 / 64
    landed = [
        Query(
            strace((0, 0, r + 64), (0, 0, r - 64), r),
            without(hit(fr(2047, 4096), (0, 0, r + EPS), ("pz", 0), None, 1), "sn"),
        )
        for r in (8.0, 16.0)
    ]
    yield course_case(
        "cm.strace.seam",
        "CM-SPH-13",
        "the seam x = 0 of the floor's two brushes, which share the plane z = 0: a sphere of radius 8 rolled across it "
        "1/64 above its skin (r + 1/64 above the floor, within the 1/32 the engine stops short by, d1 = d2 = 1/64) "
        "meets nothing; spheres of radius 8 and 16 dropped onto the seam itself come to rest on the plane z = 0 "
        "(fraction 2047/4096), on whichever brush the walk meets first (the surface is pinned, not worked out)",
        [
            Query(strace((-64, 0, seam_z), (64, 0, seam_z), 8), q.nohit((64, 0, seam_z))),
            *landed,
        ],
    )


def start_cases() -> Iterator[Case]:
    k_nx = ("t2/k_nx", 0, 0)
    front, behind = 256 - 8 - 1 / 64, 256 - 8 + 1 / 64
    corner, step = (250, -134, 38), (262, -122, 26)
    reach = 8 + EPS
    s = 6 * math.sqrt(3) - reach
    f = s / (12 * math.sqrt(3))
    normal = (-1 / math.sqrt(3), -1 / math.sqrt(3), 1 / math.sqrt(3))
    agree(COURSE_BRUSHES, corner, step, 8, (f, normal))
    dist = extent(COURSE_BRUSHES[K], normal)
    yield course_case(
        "cm.strace.starts",
        "CM-SPH-6",
        "spheres of radius 8 at the step k. Just in front of its -x face moved out by 8 (1/64 before it), pushed in: "
        "the entry is at -1, the hit at fraction 0; just behind it (1/64 in, 8 - 1/64 from the face) it starts solid, "
        "and all solid when it ends in the step. Deep in the step: start solid and all solid. In the moved planes' "
        "overshoot beside the corner x 256, y -128, z 32 (6 units from it on each axis: 6 sqrt 3 = 10.39 from it, "
        "farther than R): moving away it meets nothing and does not start solid (the planes alone would put it "
        "inside); moving at the corner along (1, 1, -1) it meets the ball of radius R about it 6 sqrt 3 - R along, "
        "the normal (-1, -1, 1) / sqrt 3, with the surface of the side the start is nearest to by the moved planes "
        "(-x, the first of three at -2)",
        [
            Query(
                strace((front, 0, 16), (front + 32, 0, 16), 8), hit(q.bits(0.0), (front, 0, 16), ("nx", -256), k_nx, 1)
            ),
            Query(strace((behind, 0, 16), (280, 0, 16), 8), stuck((280, 0, 16), all_solid=1)),
            Query(strace((behind, 0, 16), (216, 0, 16), 8), stuck((216, 0, 16), all_solid=0)),
            Query(strace((384, 0, 16), (400, 0, 16), 8), stuck((400, 0, 16), all_solid=1)),
            Query(strace(corner, (200, -184, 88), 8), q.nohit((200, -184, 88))),
            rounded(strace(corner, step, 8), corner, step, (f, normal), "t2/k_nx", dist=dist),
        ],
    )
    yield course_case(
        "cm.strace.under_moving_away",
        "CM-SPH-6",
        "spheres of radius 8 under the beam b (its underside z = 96): in the moved planes' overshoot beside its lower "
        "-x edge (x 1018, z 90: 6 sqrt 2 = 8.49 from the edge) moving down and away, nothing; touching its underside "
        "within 1/32 (1/64 below the moved face) moving down, nothing; the same moving up, the hit at fraction 0",
        [
            Query(strace((1018, 0, 90), (1018, 0, 40), 8), q.nohit((1018, 0, 40))),
            Query(strace((1056, 0, 88 - 1 / 64), (1056, 0, 40), 8), q.nohit((1056, 0, 40))),
            Query(
                strace((1056, 0, 88 - 1 / 64), (1056, 0, 120), 8),
                hit(q.bits(0.0), (1056, 0, 88 - 1 / 64), ("nz", -96), ("t2/b_nz", 0, 0), 1),
            ),
        ],
    )
    yield course_case(
        "cm.strace.position_test",
        "CM-SPH-7",
        "position tests (start == end) of spheres of radius 8 at the step k: 4 units from its corner on each axis "
        "(6.93 from it) inside; 6 units (10.39) not, though the moved planes take it in; 6 and 8 in front of its -x "
        "face inside (8: touching counts); 8 + 1/32 in front not",
        [
            Query(strace((252, -132, 36), (252, -132, 36), 8), inside((252, -132, 36), 1)),
            Query(strace(corner, corner, 8), q.nohit(corner)),
            Query(strace((250, 0, 16), (250, 0, 16), 8), inside((250, 0, 16), 1)),
            Query(strace((248, 0, 16), (248, 0, 16), 8), inside((248, 0, 16), 1)),
            Query(strace((247.96875, 0, 16), (247.96875, 0, 16), 8), q.nohit((247.96875, 0, 16))),
        ],
    )


def far_cases() -> Iterator[Case]:
    queries = []
    for r in (8.0, 16.0):
        start, end = (-4000, -4000, r + 512), (3000, 3000, r - 512)
        f = 16383 / 32768
        landed = hit(q.bits(f), (0, 0, 0), ("pz", 0), ("t2/f1_pz", 0, 0), 1)
        near = {"end": ((-4000 + 7000 * f, -4000 + 7000 * f, r + EPS), POS)}
        queries.append(Query(strace(start, end, r), without(landed, "end"), near=near))
        queries.append(Query(strace((4000, 3990, r + EPS), (4000, -3990, r + EPS), r), q.nohit((4000, -3990, r + EPS))))
    yield course_case(
        "cm.strace.far",
        "CM-SPH-14",
        "spheres of radius 8 and 16 far from the origin: swept 7,000 across and 1,024 down from (-4000, -4000) onto "
        "the floor f1 (d1 = 512, fraction 16383/32768, resting on its skin near x = y = -500), and rolled on their "
        "skin along y from 3990 to -3990 at x = 4000 (nothing)",
        queries,
    )
    tiny = 1 / 64
    edge_z = 32 + tiny / 2
    f, normal = edge_on((128, 0, edge_z), (384, 0, edge_z), tiny, COURSE_BRUSHES[K].planes[1], 32)
    agree(COURSE_BRUSHES, (128, 0, edge_z), (384, 0, edge_z), tiny, (f, normal))
    dist = extent(COURSE_BRUSHES[K], normal)
    big = 4096.0
    yield course_case(
        "cm.strace.radii",
        "CM-SPH-14",
        "a sphere of radius 1/64 (less than the 1/32 the engine stops short by) into the step k's -x face (d1 = "
        "128 - 1/64, fraction 8189/16384) and across its top edge 1/128 below the centre (the edge's answer, "
        "R = 3/64); a sphere of radius 4096 dropped 128 onto the floor f1 far from everything else (d1 = 64, fraction "
        "2047/4096, its centre 4096 + 1/32 above the floor)",
        [
            Query(
                strace((128, 0, 16), (384, 0, 16), tiny),
                hit(fr(8189, 16384), (256 - 3 / 64, 0, 16), ("nx", -256), ("t2/k_nx", 0, 0), 1),
            ),
            rounded(
                strace((128, 0, edge_z), (384, 0, edge_z), tiny),
                (128, 0, edge_z),
                (384, 0, edge_z),
                (f, normal),
                "t2/k_nx",
                dist=dist,
            ),
            Query(
                strace((-3000, -3000, big + 64), (-3000, -3000, big - 64), big),
                hit(fr(2047, 4096), (-3000, -3000, big + EPS), ("pz", 0), ("t2/f1_pz", 0, 0), 1),
            ),
        ],
    )


# ---- the room, the wedge's bevel, the box hull, the door, masks, a brush with no sides ----


def bevel_cases() -> Iterator[Case]:
    wedge = w.wedge()
    start, end = (200, 0, 0), (72, 0, 0)
    w1 = oracle.brushes(wedge, 1)
    agree(oracle.brushes(wedge, 2), start, end, 8, (2047 / 4096, (1.0, 0.0, 0.0)))
    agree(w1, start, end, 8, (2047 / 4096, (1.0, 0.0, 0.0)))
    yield ctrace(
        "cm.strace.bevel",
        "CM-SPH-5",
        "a sphere of radius 8 swept along -x at z = 0 at the wedge's corner edge x = 128, z = 0. *2 has the bevel side "
        "x = 128, which touches the wedge along that edge: the moved bevel plane is entered (d1 = 200 - 136 = 64, "
        "fraction 2047/4096) and the point the sphere touches on it is the edge, on every other plane, so the bevel's "
        "hit stands, its plane and surface exact. *1 has no such side: its slanted face moved out by 8 would stop the "
        "sphere at x = 141.33; the rounded edge stops it where *2's bevel does (x = 136 + 1/32), the normal from the "
        "edge to the centre (1, 0, 0), with the slanted side's surface, which the moved planes enter",
        wedge,
        [
            Query(
                strace(start, end, 8, head="model:2"),
                hit(fr(2047, 4096), (136.03125, 0, 0), ("px", 128), ("t2/wb_px", 0, 0), 1),
            ),
            rounded(
                strace(start, end, 8, head="model:1"), start, end, (2047 / 4096, (1.0, 0.0, 0.0)), "t2/wd_sl", dist=128
            ),
        ],
    )


def room_cases() -> Iterator[Case]:
    room = w.room()
    lane = oracle.brushes(room)
    corner_start, corner_end = (232, -88, 88), (280, -40, 40)
    reach = 8 + EPS
    f = (24 * math.sqrt(3) - reach) / (48 * math.sqrt(3))
    normal = (-1 / math.sqrt(3), -1 / math.sqrt(3), 1 / math.sqrt(3))
    agree(lane, corner_start, corner_end, 8, (f, normal))
    s_brush = next(b for b in lane if b.planes[0] == ((1.0, 0.0, 0.0), 384.0) and b.planes[1][1] == -256)  # noqa: PLR2004
    yield box.room_case(
        "cm.strace.corner",
        "CM-SPH-4",
        "a sphere of radius 8 swept along (1, 1, -1) straight at s's corner x 256, y -64, z 64 from 24 sqrt 3 before "
        "it: it meets the ball of radius R about the corner 24 sqrt 3 - R along, the normal (-1, -1, 1) / sqrt 3, "
        "with the surface of the side the moved planes enter (three at once, d1 = 16 of 48: the first of them in the "
        "brush's order, s's -x face, wood)",
        [
            Query(
                strace(corner_start, corner_end, 8),
                {"ss": "0", "as": "0", "sn": "t2/s_nx", "sf": f"{w.SURF_WOOD:x}", "sv": "0", "ct": "1", "ent": "0"},
                near={
                    "fr": ((f,), F),
                    "end": (oracle.along(corner_start, corner_end, f), POS),
                    "pn": (normal, UNIT),
                    "pd": ((extent(s_brush, normal),), UNIT * 64),
                },
            )
        ],
    )
    past = 64 + 5.671875  # 8.021 from s's +y +z edge (y 64, z 64): within R of its line
    if oracle.strace(lane, (300, past, past), (460, past, past), 8, ALL).fraction != 1:
        msg = "a sphere sliding along s's edge past its end meets the brush by the oracle"
        raise ValueError(msg)
    yield box.room_case(
        "cm.strace.past_edge",
        "CM-SPH-4",
        "a sphere of radius 8 starting within R of s's long +y +z edge (y and z 69.671875, 8.021 from the edge's "
        "line) and swept along x past the edge's end at x 384: it slides along the edge and away and meets nothing "
        "(no curved entry whose touching plane leaves part of the brush in front of it)",
        [Query(strace((300, past, past), (460, past, past), 8), q.nohit((460, past, past)))],
    )
    yield box.room_case(
        "cm.strace.masks",
        "CM-SPH-10",
        "a sphere of radius 16 on the lane from x = -176, clear of l, under three masks: the player's stops at p (its "
        "-x face at -128 moved out to -144: d1 = 32, d1 - d2 = 1024), the solid mask leaves p and m out and stops at x "
        "(its face at 32 moved out to 16: d1 = 192), mask 0 hits nothing: the cube's answers",
        [
            Query(
                strace((-176, 0, 0), (848, 0, 0), 16, mask=PLAYER),
                hit(fr(1023, 32768), (-144.03125, 0, 0), ("nx", 128), ("t2/p_nx", 0, 0), w.PLAYERCLIP),
            ),
            Query(
                strace((-176, 0, 0), (848, 0, 0), 16, mask=SOLID_MASK),
                hit(fr(6143, 32768), (15.96875, 0, 0), ("nx", -32), ("t2/x_nx", 0, 0), 0x80000001),
            ),
            Query(strace((-176, 0, 0), (848, 0, 0), 16, mask=0), q.nohit((848, 0, 0))),
        ],
    )
    nodes = len(room.nodes)
    hull = oracle.hull_brush(w.box_planes((-16, -16, -16), (16, 16, 16)), 0x2000000)
    diagonal = (-1 / math.sqrt(3),) * 3
    f = (48 * math.sqrt(3) - reach) / (64 * math.sqrt(3))
    agree([hull], (-64, -64, -64), (0, 0, 0), 8, (f, diagonal))
    yield box.room_case(
        "cm.strace.box_hull",
        "CM-SPH-8",
        "the box hull of a box of -16..16 (head=box) under the shot mask: a sphere of radius 8 swept along x into its "
        "-x face (type 3, sign bits 0, as the hull's planes are; d1 = 64 - 24 = 40, d1 - d2 = 128), and swept along "
        "(1, 1, 1) from (-64, -64, -64) at its corner (-16, -16, -16): the ball of radius R about the corner, "
        "48 sqrt 3 - R along, the normal (-1, -1, -1) / sqrt 3",
        [
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": str(nodes)}),
            Query(
                strace((-64, 0, 0), (64, 0, 0), 8, mask=SHOT, head="box"),
                hit(fr(1279, 4096), (-24.03125, 0, 0), ("nx", 16), None, 0x2000000, plane=(3, 0)),
            ),
            Query(
                strace((-64, -64, -64), (0, 0, 0), 8, mask=SHOT, head="box"),
                {"ss": "0", "as": "0", "sn": "", "ct": "2000000", "ent": "0"},
                near={
                    "fr": ((f,), F),
                    "end": (oracle.along((-64, -64, -64), (0, 0, 0), f), POS),
                    "pn": (diagonal, UNIT),
                    "pd": ((16 * math.sqrt(3),), UNIT * 64),
                },
            ),
        ],
    )
    yield from door_cases(room)
    yield ctrace(
        "cm.strace.brush_without_sides",
        "CM-SPH-11",
        "a solid leaf (cmw_quirk's *2) whose brush has no sides: a sphere's sweep through it and its position test in "
        "it hit nothing",
        w.quirk(),
        [
            Query(strace((-64, 32, 0), (192, 32, 0), 16, head="model:2"), q.nohit((192, 32, 0))),
            Query(strace((32, 32, 0), (32, 32, 0), 16, head="model:2"), q.nohit((32, 32, 0))),
        ],
    )


def door_cases(room: bsp.Bsp) -> Iterator[Case]:
    door = oracle.brushes(room, 1)
    org = (512, 512, 0)
    queries = [
        Query(
            strace((416, 512, 0), (672, 512, 0), 16, head="model:1", org=org, ang=(0, 0, 0)),
            hit(fr(1535, 8192), (463.96875, 512, 0), ("nx", 32), ("t2/d_nx", 0, 0), 1),
        )
    ]
    for yaw in (90, 30):
        ang = (0, yaw, 0)
        forward = oracle.axes(ang)[0]
        start = tuple(q.f32(org[k] - 96 * forward[k]) for k in range(3))
        end = tuple(q.f32(org[k] + 160 * forward[k]) for k in range(3))
        local = oracle.strace(door, oracle.to_model(start, org, ang), oracle.to_model(end, org, ang), 16, ALL)
        queries.append(
            Query(
                strace(start, end, 16, head="model:1", org=org, ang=ang),
                {"ss": "0", "as": "0", "pd": q.bits(32.0), "pt": "0", "ps": "1", "sn": "t2/d_nx", "ct": "1"},
                near={
                    "fr": ((local.fraction,), F),
                    "end": (oracle.along(start, end, local.fraction), POS),
                    "pn": (oracle.to_world(local.normals[0], ang), UNIT),
                },
            )
        )
    yield box.room_case(
        "cm.strace.door",
        "CM-SPH-9",
        "the door *1 moved to (512, 512, 0) (tstrace): unturned, a sphere of radius 16 swept along x onto its -x face "
        "answers as the cube's (cm.tt.translation's numbers, d1 = 48); turned by yaw 90 and 30, the same sweep in the "
        "door's frame (from 96 before its middle along its x to 160 past it): the points are taken into the frame "
        "(a sphere has no axes to turn), the fraction near 1535/8192, the plane the door's own -x face (its distance "
        "32, type 0 and sign bits 1 as the model's plane) with its normal turned back",
        queries,
    )


def cases() -> Iterator[Case]:
    yield from point_cases()
    yield from cube_cases()
    yield from slope_cases()
    yield from step_cases()
    yield from head_cases()
    yield from chain_cases()
    yield from start_cases()
    yield from far_cases()
    yield from bevel_cases()
    yield from room_cases()
