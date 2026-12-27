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
"""cmoracle.py: a second opinion on the collision map's traces, made another way: no tree and no leaf lists, every
brush a model's tree reaches clipped against the sweep directly, in double precision. A box sweeps through a brush
by the plane offsets (each plane moved out by the box's corner on its side) and a point by the planes as they are:
this is the definition the engine's sweep stops 1/32 unit before a face by, written out for one brush at a time. A
moved or turned model is swept in its own frame, the start and end taken into it as the engine takes them.

A box with axes of its own (otrace) is swept the same way through the planes that can separate it from a brush: the
brush's own, the box's three axes, and each box axis crossed with each direction of a brush edge, each plane at the
brush's greatest extent along it (two convex shapes are apart exactly when one of these separates them). The corners
are found from every three of the brush's planes and kept when they are behind all of them; an edge is two corners
that lie on the same two planes.

A sphere (strace) is answered from its definition, not by the engine's method: the exact distance from a point to the
brush (0 inside it; else the nearest of its faces, where the foot of the point on a face's plane lies on the face, its
edges and its corners, from those corners) is followed along the sweep in steps no longer than a quarter of the radius
(at most 128 steps: the distance is convex along the sweep, so a dip between two steps is found at its least), and the
first point where it comes down to the radius and 1/32 is found by bisection. The answer's normal points from the
brush's nearest point to the centre there; a start within the radius of a brush is inside it."""

import itertools
import math
from collections.abc import Callable, Sequence
from dataclasses import dataclass, field

from loaders.formats import bsp

EPSILON = 1.0 / 32.0  # the distance the engine stops short of a face


Vec = Sequence[float]


@dataclass
class Brush:
    planes: list[tuple[Vec, float]]
    contents: int
    lo: tuple[float, float, float]  # the bounds of the leaves that list it
    hi: tuple[float, float, float]
    leaves: list[tuple[Vec, Vec, int]]  # the bounds and the contents of each leaf that lists it
    shape: "Hull | None" = field(default=None, repr=False, compare=False)  # its corners and edges, once found


@dataclass
class Result:
    fraction: float = 1.0
    startsolid: bool = False
    tied: list[int] = field(default_factory=list)  # the contents of every brush that gave the hit at its fraction
    hit_brushes: list["Brush"] = field(default_factory=list)  # those brushes
    normals: list[Vec] = field(default_factory=list)  # the normals of the planes they were entered by (a corner: each)
    inside_brushes: list["Brush"] = field(default_factory=list)  # the brushes the start is inside
    touching: bool = False  # the start is on a face of every brush it is inside (a point the tree may put outside)


def brushes(b: bsp.Bsp, model: int = 0) -> list[Brush]:
    """the brushes the tree of a model reaches (0: the world), with the bounds of the leaves that list them"""
    seen: set[int] = set()
    leaves: set[int] = set()
    stack = [b.models[model].headnode]
    while stack:
        ref = stack.pop()
        if ref < 0:
            leaves.add(-1 - ref)
        elif ref not in seen:
            seen.add(ref)
            stack += list(b.nodes[ref].children)
    bounds: dict[int, tuple[list[float], list[float]]] = {}
    listed: dict[int, list[tuple[Vec, Vec, int]]] = {}
    for leaf_number in leaves:
        leaf = b.leafs[leaf_number]
        for k in range(leaf.numleafbrushes):
            number = b.leafbrushes[leaf.firstleafbrush + k]
            listed.setdefault(number, []).append((tuple(leaf.mins), tuple(leaf.maxs), leaf.contents & 0xFFFFFFFF))
            lo, hi = bounds.setdefault(number, ([float(v) for v in leaf.mins], [float(v) for v in leaf.maxs]))
            for i in range(3):
                lo[i], hi[i] = min(lo[i], leaf.mins[i]), max(hi[i], leaf.maxs[i])
    out = []
    for number in sorted(bounds):
        brush = b.brushes[number]
        sides = b.brushsides[brush.firstside : brush.firstside + brush.numsides]
        if not sides:
            continue
        planes: list[tuple[Vec, float]] = [
            (tuple(b.planes[s.planenum].normal), b.planes[s.planenum].dist) for s in sides
        ]
        lo, hi = bounds[number]
        out.append(
            Brush(
                planes,
                brush.contents & 0xFFFFFFFF,
                (lo[0], lo[1], lo[2]),
                (hi[0], hi[1], hi[2]),
                listed[number],
            )
        )
    return out


def axes(angles: Vec) -> tuple[Vec, Vec, Vec]:
    """forward, right and up of the angles (pitch, yaw, roll in degrees), as the engine's AngleVectors makes them"""
    sp, sy, sr = (math.sin(math.radians(a)) for a in angles)
    cp, cy, cr = (math.cos(math.radians(a)) for a in angles)
    forward = (cp * cy, cp * sy, -sp)
    right = (-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp)
    up = (cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp)
    return forward, right, up


def to_model(p: Vec, origin: Vec, angles: Vec) -> tuple[float, float, float]:
    """a point in the frame of a model at the origin, turned by the angles"""
    d = [p[i] - origin[i] for i in range(3)]
    if not any(angles):
        return d[0], d[1], d[2]
    forward, right, up = axes(angles)
    return (
        sum(d[i] * forward[i] for i in range(3)),
        -sum(d[i] * right[i] for i in range(3)),
        sum(d[i] * up[i] for i in range(3)),
    )


def to_world(n: Vec, angles: Vec) -> tuple[float, float, float]:
    """a direction in the frame of a model turned by the angles, back in the world's"""
    if not any(angles):
        return n[0], n[1], n[2]
    forward, right, up = axes(angles)
    w = [n[0] * forward[i] - n[1] * right[i] + n[2] * up[i] for i in range(3)]
    return w[0], w[1], w[2]


def hidden(brush: Brush, mask: int) -> bool:
    """whether a leaf that lists the brush has contents without the mask: the engine, which looks at a brush only
    through a leaf that has the mask, may not see it"""
    return any(not contents & mask for _lo, _hi, contents in brush.leaves)


def on_face(brush: Brush, p: Vec, mins: Vec, maxs: Vec) -> bool:
    """whether the box at p touches the brush's plane exactly (its distance from the offset plane is 0)"""
    point = not any(mins) and not any(maxs)
    for n, d in brush.planes:
        dist = d
        if not point:
            ofs = [maxs[i] if n[i] < 0 else mins[i] for i in range(3)]
            dist = d - sum(ofs[i] * n[i] for i in range(3))
        if abs(sum(p[i] * n[i] for i in range(3)) - dist) < 1e-9:  # noqa: PLR2004
            return True
    return False


def same(a: Vec, b: Vec) -> bool:
    """whether two unit normals are one (within the rounding of a float)"""
    return max(abs(a[k] - b[k]) for k in range(3)) <= 1e-6  # noqa: PLR2004


def through(
    planes: Sequence[tuple[Vec, float]], p1: Vec, p2: Vec, *, epsilon: float, first: bool
) -> tuple[float, bool, list[Vec]]:
    """the sweep from p1 to p2 through planes already moved out for the box (normal, distance): (enter fraction,
    starts inside, the normals of the planes it enters by at that fraction) with the fraction -1 when the sweep does
    not enter. first: the first plane entered counts whatever its fraction (the engine's rule for a box), else only a
    later one"""
    enter, leave = -1.0, 1.0
    startout = False
    normals: list[Vec] = []
    for n, dist in planes:
        d1 = sum(p1[i] * n[i] for i in range(3)) - dist
        d2 = sum(p2[i] * n[i] for i in range(3)) - dist
        startout = startout or d1 > 0
        if d1 > 0 and d2 >= d1:
            return -1.0, False, []
        if d1 <= 0 and d2 <= 0:
            continue
        if d1 > d2:
            f = (d1 - epsilon) / (d1 - d2)
            if f > enter + 1e-9 or (first and not normals):
                enter, normals = f, [n]
            elif abs(f - enter) <= 1e-9 and not any(same(n, m) for m in normals):  # noqa: PLR2004
                normals.append(n)
        else:
            leave = min(leave, (d1 + epsilon) / (d1 - d2))
    if not startout:
        return -1.0, True, []
    if normals and enter < leave:
        return max(enter, 0.0), False, normals
    return -1.0, False, []


def clip(
    brush: Brush, p1: Vec, p2: Vec, box: tuple[Vec, Vec], *, epsilon: float = EPSILON, grow: float = 0.0
) -> tuple[float, bool, list[Vec]]:
    """the sweep against one brush (each plane moved out by grow): (enter fraction, starts inside, the normals of the
    planes it enters by at that fraction) with the fraction -1 when the sweep does not enter"""
    mins, maxs = box
    point = not any(mins) and not any(maxs)
    moved = []
    for n, d in brush.planes:
        dist = d + grow
        if not point:
            ofs = [maxs[i] if n[i] < 0 else mins[i] for i in range(3)]
            dist -= sum(ofs[i] * n[i] for i in range(3))
        moved.append((n, dist))
    return through(moved, p1, p2, epsilon=epsilon, first=False)


def nearest(
    brushes: Sequence[Brush],
    mask: int,
    reach: tuple[Vec, Vec],
    clip_one: Callable[[Brush], tuple[float, bool, list[Vec]]],
) -> Result:
    """the nearest entry of a sweep into the brushes whose contents the mask has and that lie within reach (the bounds
    of the sweep), each clipped by clip_one, and whether it starts inside one"""
    low, high = reach
    r = Result()
    for brush in brushes:
        if not brush.contents & mask:
            continue
        if any(brush.hi[i] < low[i] or brush.lo[i] > high[i] for i in range(3)):
            continue
        fraction, inside, normals = clip_one(brush)
        if inside:
            r.startsolid = True
            r.inside_brushes.append(brush)
        elif 0 <= fraction < r.fraction:
            r.fraction, r.tied, r.hit_brushes, r.normals = fraction, [brush.contents], [brush], normals
        elif fraction >= 0 and abs(fraction - r.fraction) < 1e-9:  # noqa: PLR2004
            r.tied.append(brush.contents)
            r.hit_brushes.append(brush)
            r.normals += normals
    return r


def reach(start: Vec, end: Vec, lo: Vec, hi: Vec) -> tuple[Vec, Vec]:
    """the bounds of a sweep of a box of bounds lo..hi from start to end, one unit more each way"""
    return (
        [min(start[i], end[i]) + lo[i] - 1 for i in range(3)],
        [max(start[i], end[i]) + hi[i] + 1 for i in range(3)],
    )


def trace(
    brushes: Sequence[Brush],
    start: Vec,
    end: Vec,
    box: tuple[Vec, Vec],
    mask: int,
    *,
    epsilon: float = EPSILON,
    grow: float = 0.0,
) -> Result:
    """the sweep of a box through the brushes whose contents the mask has: the nearest entry, and whether it starts
    inside one. epsilon: the distance stopped short of a face (0: the true geometry); grow: how far every plane is
    moved out"""
    mins, maxs = box
    r = nearest(
        brushes,
        mask,
        reach(start, end, mins, maxs),
        lambda brush: clip(brush, start, end, box, epsilon=epsilon, grow=grow),
    )
    r.touching = bool(r.inside_brushes) and all(on_face(b, start, mins, maxs) for b in r.inside_brushes)
    return r


# ---- a box with axes of its own ----


def dot(a: Vec, b: Vec) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a: Vec, b: Vec) -> tuple[float, float, float]:
    return a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]


def unit(v: Vec) -> tuple[float, float, float] | None:
    """v at unit length; None when it is too short to have a direction"""
    length = math.sqrt(dot(v, v))
    if length < 1e-9:  # noqa: PLR2004
        return None
    return v[0] / length, v[1] / length, v[2] / length


@dataclass(frozen=True)
class Body:
    """a box with axes of its own: mins..maxs along its three axes, about its origin (the axes as the engine gets
    them)"""

    axes: tuple[Vec, Vec, Vec]
    mins: Vec
    maxs: Vec

    def corners(self) -> list[tuple[float, float, float]]:
        """its eight corners, from its origin"""
        out = []
        for c in range(8):
            pick = [self.maxs[i] if c >> i & 1 else self.mins[i] for i in range(3)]
            p = [sum(pick[i] * self.axes[i][k] for i in range(3)) for k in range(3)]
            out.append((p[0], p[1], p[2]))
        return out

    def low(self, n: Vec) -> float:
        """the least n . q over its corners q"""
        return min(dot(n, q) for q in self.corners())

    def bounds(self) -> tuple[Vec, Vec]:
        """its bounds along the frame's axes"""
        cs = self.corners()
        return [min(c[k] for c in cs) for k in range(3)], [max(c[k] for c in cs) for k in range(3)]

    def turned(self, angles: Vec) -> "Body":
        """the box with its axes taken into the frame of a model turned by the angles"""
        a = [to_model(axis, (0.0, 0.0, 0.0), angles) for axis in self.axes]
        return Body((a[0], a[1], a[2]), self.mins, self.maxs)


def hull_brush(planes: Sequence[tuple[Vec, float]], contents: int) -> Brush:
    """a brush of these planes in no leaf of the map (the box hull's)"""
    return Brush(list(planes), contents, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0), [])


@dataclass
class Hull:
    corners: list[tuple[float, float, float]]
    dirs: list[tuple[float, float, float]]  # unit edge directions, none parallel to another
    on: list[set[int]] = field(default_factory=list)  # the planes each corner lies on
    edges: list[tuple[int, int]] = field(default_factory=list)  # the pairs of corners on the same two planes


def meet(planes: Sequence[tuple[Vec, float]]) -> tuple[float, float, float] | None:
    """the point where three planes meet (Cramer's rule); None when they do not meet in one point"""
    (a, da), (b, db), (c, dc) = planes
    bc, ca, ab = cross(b, c), cross(c, a), cross(a, b)
    det = dot(a, bc)
    if abs(det) < 1e-12:  # noqa: PLR2004
        return None
    return (
        (da * bc[0] + db * ca[0] + dc * ab[0]) / det,
        (da * bc[1] + db * ca[1] + dc * ab[1]) / det,
        (da * bc[2] + db * ca[2] + dc * ab[2]) / det,
    )


def hull(brush: Brush) -> Hull:
    """the brush's corners (where three of its planes meet, behind or on every plane) and the directions of its edges
    (two corners on the same two planes)"""
    if brush.shape is not None:
        return brush.shape
    on: list[tuple[tuple[float, float, float], set[int]]] = []
    for trio in itertools.combinations(range(len(brush.planes)), 3):
        p = meet([brush.planes[i] for i in trio])
        if p is None or any(dot(n, p) - d > 1e-6 for n, d in brush.planes):  # noqa: PLR2004
            continue
        planes = {i for i, (n, d) in enumerate(brush.planes) if abs(dot(n, p) - d) <= 1e-6}  # noqa: PLR2004
        same = next((c for c in on if max(abs(c[0][k] - p[k]) for k in range(3)) < 1e-6), None)  # noqa: PLR2004
        if same:
            same[1].update(planes)
        else:
            on.append((p, planes))
    dirs: list[tuple[float, float, float]] = []
    for (p, a), (q, b) in itertools.combinations(on, 2):
        e = unit([q[k] - p[k] for k in range(3)])
        if len(a & b) >= 2 and e and all(unit(cross(e, d)) for d in dirs):  # noqa: PLR2004
            dirs.append(e)
    pairs = itertools.combinations(range(len(on)), 2)
    lines = [(i, j) for i, j in pairs if len(on[i][1] & on[j][1]) >= 2]  # noqa: PLR2004
    brush.shape = Hull([p for p, _ in on], dirs, [planes for _, planes in on], lines)
    return brush.shape


def separating(brush: Brush, body: Body) -> list[tuple[Vec, float]]:
    """the planes that can separate the box from the brush besides its own, each at the brush's greatest extent along
    it: the box's axes, and each box axis crossed with each edge direction, both ways"""
    shape = hull(brush)
    normals: list[Vec] = list(body.axes)
    normals += [c for a in body.axes for e in shape.dirs if (c := unit(cross(a, e)))]
    both = [m for n in normals for m in (n, (-n[0], -n[1], -n[2]))]
    return [(m, max(dot(m, c) for c in shape.corners)) for m in both]


def oclip(
    brush: Brush,
    p1: Vec,
    p2: Vec,
    body: Body,
    *,
    epsilon: float = EPSILON,
    grow: float = 0.0,
    separate: bool = True,
) -> tuple[float, bool, list[Vec]]:
    """the oriented box's sweep against one brush, as clip's: through the brush's planes and (separate) the separating
    planes, each moved out by the box's reach along it and by grow"""
    planes = list(brush.planes) + (separating(brush, body) if separate and hull(brush).corners else [])
    moved = [(n, d + grow - body.low(n)) for n, d in planes]
    return through(moved, p1, p2, epsilon=epsilon, first=True)


def otrace(
    brushes: Sequence[Brush],
    start: Vec,
    end: Vec,
    body: Body,
    mask: int,
    *,
    epsilon: float = EPSILON,
    grow: float = 0.0,
    separate: bool = True,
) -> Result:
    """the oriented box's sweep through the brushes whose contents the mask has, as trace's but with no brush left out
    by the bounds of its leaves (a generated map's leaves have none); separate=False: by the brushes' own planes alone
    (the engine's first pass)"""
    everywhere = ([-math.inf] * 3, [math.inf] * 3)
    return nearest(
        brushes,
        mask,
        everywhere,
        lambda brush: oclip(brush, start, end, body, epsilon=epsilon, grow=grow, separate=separate),
    )


# ---- a sphere ----

Point = tuple[float, float, float]


def along(p1: Vec, p2: Vec, f: float) -> Point:
    """the point a fraction f of the way from p1 to p2"""
    return p1[0] + f * (p2[0] - p1[0]), p1[1] + f * (p2[1] - p1[1]), p1[2] + f * (p2[2] - p1[2])


def segment_point(p: Vec, a: Vec, b: Vec) -> Point:
    """the point of the segment a..b nearest to p"""
    d = [b[k] - a[k] for k in range(3)]
    t = max(0.0, min(1.0, dot([p[k] - a[k] for k in range(3)], d) / dot(d, d)))
    return a[0] + t * d[0], a[1] + t * d[1], a[2] + t * d[2]


def closest(brush: Brush, p: Vec) -> Point:
    """the point of the brush nearest to p: p itself when it is behind every plane, else the nearest of the feet of p on
    the faces it is in front of (where the foot lies on the face), the points of the edges nearest to it and the
    corners"""
    ahead = [dot(n, p) - d for n, d in brush.planes]
    if all(s <= 0 for s in ahead):
        return p[0], p[1], p[2]
    shape = hull(brush)
    found: list[Point] = list(shape.corners)
    found += [segment_point(p, shape.corners[i], shape.corners[j]) for i, j in shape.edges]
    for i, (n, _d) in enumerate(brush.planes):
        s = ahead[i]
        foot = (p[0] - s * n[0], p[1] - s * n[1], p[2] - s * n[2])
        others = (dot(m, foot) - d for j, (m, d) in enumerate(brush.planes) if j != i)
        if s > 0 and all(t <= 1e-9 * max(1.0, abs(s)) for t in others):
            found.append(foot)

    def squared(q: Point) -> float:
        d = [p[k] - q[k] for k in range(3)]
        return dot(d, d)

    return min(found, key=squared)


def distance(brush: Brush, p: Vec) -> float:
    q = closest(brush, p)
    d = [p[k] - q[k] for k in range(3)]
    return math.sqrt(dot(d, d))


def golden(g: Callable[[float], float], lo: float, hi: float) -> float:
    """where the convex g is least on lo..hi"""
    ratio = (math.sqrt(5) - 1) / 2
    for _ in range(64):
        a, b = hi - ratio * (hi - lo), lo + ratio * (hi - lo)
        if g(a) <= g(b):
            hi = b
        else:
            lo = a
    return (lo + hi) / 2


def bisect(g: Callable[[float], float], lo: float, hi: float) -> float:
    """where g, above 0 at lo and at or below 0 at hi, first comes down to 0"""
    for _ in range(64):
        mid = (lo + hi) / 2
        if g(mid) <= 0:
            hi = mid
        else:
            lo = mid
    return hi


def reach_fraction(g: Callable[[float], float], steps: int) -> float | None:
    """the first fraction of 0..1 where the convex g comes down to 0 from above, found by steps samples and bisection
    (a dip between two samples by the least of g there); None when it does not"""
    samples = [g(k / steps) for k in range(steps + 1)]
    for k in range(1, steps + 1):
        if samples[k] <= 0:
            return bisect(g, (k - 1) / steps, k / steps)
    m = min(range(steps + 1), key=lambda k: samples[k])
    lo, hi = max(m - 1, 0) / steps, min(m + 1, steps) / steps
    least = golden(g, lo, hi)
    return bisect(g, lo, least) if g(least) <= 0 and lo < least else None


def sclip(brush: Brush, p1: Vec, p2: Vec, radius: float, *, epsilon: float = EPSILON) -> tuple[float, bool, list[Vec]]:
    """the sphere's sweep against one brush, as clip's: (where the distance from the brush first comes down to radius +
    epsilon while the centre approaches it, starts inside (within the radius), the normal there) with the fraction -1
    when it does not come down to it"""
    if distance(brush, p1) <= radius:
        return -1.0, True, []
    reach = radius + epsilon
    sweep = [p2[k] - p1[k] for k in range(3)]
    length = math.sqrt(dot(sweep, sweep))

    def gap(f: float) -> float:
        return distance(brush, along(p1, p2, f)) - reach

    if gap(0) <= 0:
        q = closest(brush, p1)
        if length == 0 or dot([p1[k] - q[k] for k in range(3)], sweep) >= 0:
            return -1.0, False, []  # within reach and not approaching
        f = 0.0
    else:
        steps = max(16, min(128, math.ceil(4 * length / radius))) if length else 1
        found = reach_fraction(gap, steps) if length else None
        if found is None:
            return -1.0, False, []
        f = found
    at = along(p1, p2, f)
    q = closest(brush, at)
    normal = unit([at[k] - q[k] for k in range(3)])
    return f, False, [normal] if normal else []


def strace(brushes: Sequence[Brush], start: Vec, end: Vec, radius: float, mask: int, *, grow: float = 0.0) -> Result:
    """the sphere's sweep through the brushes whose contents the mask has (no brush left out by the bounds of its
    leaves, as otrace's): the nearest entry, and whether it starts inside one. grow: how much larger the sphere is"""
    size = radius + grow
    near = [b for b in brushes if within(b, start, end, size + 1)]
    everywhere = ([-math.inf] * 3, [math.inf] * 3)
    return nearest(near, mask, everywhere, lambda brush: sclip(brush, start, end, size))


def within(brush: Brush, start: Vec, end: Vec, reach: float) -> bool:
    """whether the bounds of the brush's corners come within reach of the bounds of the sweep (a brush whose corners
    cannot be found is kept)"""
    corners = hull(brush).corners
    if not corners:
        return True
    for k in range(3):
        lo, hi = min(c[k] for c in corners), max(c[k] for c in corners)
        if hi < min(start[k], end[k]) - reach or lo > max(start[k], end[k]) + reach:
            return False
    return True


def planes_strace(brushes: Sequence[Brush], start: Vec, end: Vec, radius: float, mask: int) -> Result:
    """the sphere's sweep through the brushes' planes moved out by the radius alone, with the box's entry rule"""
    everywhere = ([-math.inf] * 3, [math.inf] * 3)

    def one(brush: Brush) -> tuple[float, bool, list[Vec]]:
        moved = [(n, d + radius) for n, d in brush.planes]
        return through(moved, start, end, epsilon=EPSILON, first=True)

    return nearest(brushes, mask, everywhere, one)
