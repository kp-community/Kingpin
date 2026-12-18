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
brush the world's tree reaches clipped against the sweep directly, in double precision. A box sweeps through a brush
by the plane offsets (each plane moved out by the box's corner on its side) and a point by the planes as they are:
this is the definition the engine's sweep stops 1/32 unit before a face by, written out for one brush at a time."""

import math
from collections.abc import Sequence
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


@dataclass
class Result:
    fraction: float = 1.0
    normal: Vec | None = None
    contents: int = 0
    startsolid: bool = False
    allsolid: bool = False
    tied: list[int] = field(default_factory=list)  # the contents of every brush that gave the hit at its fraction
    hit_brushes: list["Brush"] = field(default_factory=list)  # those brushes
    inside_brushes: list["Brush"] = field(default_factory=list)  # the brushes the start is inside
    touching: bool = (
        False  # the start is on a face of every brush it is inside (a point the engine's tree may put outside)
    )


def world_brushes(b: bsp.Bsp) -> list[Brush]:
    """the brushes the world's tree reaches (not the inline models'), with the bounds of the leaves that list them"""
    seen: set[int] = set()
    leaves: set[int] = set()
    stack = [b.models[0].headnode]
    while stack:
        ref = stack.pop()
        if ref < 0:
            leaves.add(-1 - ref)
        elif ref not in seen:
            seen.add(ref)
            stack += list(b.nodes[ref].children)
    bounds: dict[int, tuple[list[int], list[int]]] = {}
    listed: dict[int, list[tuple[Vec, Vec, int]]] = {}
    for leaf_number in leaves:
        leaf = b.leafs[leaf_number]
        for k in range(leaf.numleafbrushes):
            number = b.leafbrushes[leaf.firstleafbrush + k]
            listed.setdefault(number, []).append((tuple(leaf.mins), tuple(leaf.maxs), leaf.contents & 0xFFFFFFFF))
            lo, hi = bounds.setdefault(number, (list(leaf.mins), list(leaf.maxs)))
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
                (float(lo[0]), float(lo[1]), float(lo[2])),
                (float(hi[0]), float(hi[1]), float(hi[2])),
                listed[number],
            )
        )
    return out


def seen_through(brush: Brush, low: Vec, high: Vec, mask: int) -> bool:
    """whether a leaf that lists the brush, in the sweep's bounds, has the mask in its contents"""
    return any(
        contents & mask and all(hi[i] >= low[i] and lo[i] <= high[i] for i in range(3))
        for lo, hi, contents in brush.leaves
    )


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


def clip(
    brush: Brush, p1: Vec, p2: Vec, box: tuple[Vec, Vec], *, epsilon: float = EPSILON
) -> tuple[float, Vec | None, bool, bool]:
    """the sweep against one brush: (enter fraction, its plane's normal, starts inside, ends inside) with the fraction
    -1 when the sweep does not enter"""
    mins, maxs = box
    enter, leave = -1.0, 1.0
    normal = None
    startout = getout = False
    point = not any(mins) and not any(maxs)
    for n, d in brush.planes:
        dist = d
        if not point:
            ofs = [maxs[i] if n[i] < 0 else mins[i] for i in range(3)]
            dist = d - sum(ofs[i] * n[i] for i in range(3))
        d1 = sum(p1[i] * n[i] for i in range(3)) - dist
        d2 = sum(p2[i] * n[i] for i in range(3)) - dist
        getout = getout or d2 > 0
        startout = startout or d1 > 0
        if d1 > 0 and d2 >= d1:
            return -1.0, None, False, False
        if d1 <= 0 and d2 <= 0:
            continue
        if d1 > d2:
            f = (d1 - epsilon) / (d1 - d2)
            if f > enter:
                enter, normal = f, n
        else:
            leave = min(leave, (d1 + epsilon) / (d1 - d2))
    if not startout:
        return -1.0, None, True, not getout
    if enter < leave and enter > -1:
        return max(enter, 0.0), normal, False, False
    return -1.0, None, False, False


def trace(
    brushes: Sequence[Brush],
    start: Vec,
    end: Vec,
    box: tuple[Vec, Vec],
    mask: int,
    *,
    gated: bool = False,
    epsilon: float = EPSILON,
) -> Result:
    """the sweep of a box through the brushes whose contents the mask has: the nearest entry, and whether it starts or
    ends inside one. gated: only the brushes whose leaves' contents have the mask too (as the engine, which looks at a
    brush only through a leaf that passes the mask); epsilon: the distance stopped short of a face (0: the true
    geometry)"""
    mins, maxs = box
    r = Result()
    low = [min(start[i], end[i]) + mins[i] - 1 for i in range(3)]
    high = [max(start[i], end[i]) + maxs[i] + 1 for i in range(3)]
    for brush in brushes:
        if not brush.contents & mask or (gated and not seen_through(brush, low, high, mask)):
            continue
        if any(brush.hi[i] < low[i] or brush.lo[i] > high[i] for i in range(3)):
            continue
        fraction, normal, inside, all_in = clip(brush, start, end, box, epsilon=epsilon)
        if inside:
            r.startsolid = True
            r.allsolid = r.allsolid or all_in
            r.inside_brushes.append(brush)
        elif 0 <= fraction < r.fraction and normal is not None:
            r.fraction, r.normal, r.contents, r.tied = fraction, normal, brush.contents, [brush.contents]
            r.hit_brushes = [brush]
        elif abs(fraction - r.fraction) < 1e-9 and normal is not None:  # noqa: PLR2004
            r.tied.append(brush.contents)
            r.hit_brushes.append(brush)
    r.touching = bool(r.inside_brushes) and all(on_face(b, start, mins, maxs) for b in r.inside_brushes)
    return r


def length(a: Sequence[float], b: Sequence[float]) -> float:
    return math.dist(a, b)
