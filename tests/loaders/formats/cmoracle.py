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
moved or turned model is swept in its own frame, the start and end taken into it as the engine takes them."""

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


def clip(
    brush: Brush, p1: Vec, p2: Vec, box: tuple[Vec, Vec], *, epsilon: float = EPSILON, grow: float = 0.0
) -> tuple[float, bool, list[Vec]]:
    """the sweep against one brush (each plane moved out by grow): (enter fraction, starts inside, the normals of the
    planes it enters by at that fraction) with the fraction -1 when the sweep does not enter"""
    mins, maxs = box
    enter, leave = -1.0, 1.0
    startout = False
    normals: list[Vec] = []
    point = not any(mins) and not any(maxs)
    for n, d in brush.planes:
        dist = d + grow
        if not point:
            ofs = [maxs[i] if n[i] < 0 else mins[i] for i in range(3)]
            dist -= sum(ofs[i] * n[i] for i in range(3))
        d1 = sum(p1[i] * n[i] for i in range(3)) - dist
        d2 = sum(p2[i] * n[i] for i in range(3)) - dist
        startout = startout or d1 > 0
        if d1 > 0 and d2 >= d1:
            return -1.0, False, []
        if d1 <= 0 and d2 <= 0:
            continue
        if d1 > d2:
            f = (d1 - epsilon) / (d1 - d2)
            if f > enter + 1e-9:
                enter, normals = f, [n]
            elif abs(f - enter) <= 1e-9:  # noqa: PLR2004
                normals.append(n)
        else:
            leave = min(leave, (d1 + epsilon) / (d1 - d2))
    if not startout:
        return -1.0, True, []
    if normals and enter < leave:
        return max(enter, 0.0), False, normals
    return -1.0, False, []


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
    r = Result()
    low = [min(start[i], end[i]) + mins[i] - 1 for i in range(3)]
    high = [max(start[i], end[i]) + maxs[i] + 1 for i in range(3)]
    for brush in brushes:
        if not brush.contents & mask:
            continue
        if any(brush.hi[i] < low[i] or brush.lo[i] > high[i] for i in range(3)):
            continue
        fraction, inside, normals = clip(brush, start, end, box, epsilon=epsilon, grow=grow)
        if inside:
            r.startsolid = True
            r.inside_brushes.append(brush)
        elif 0 <= fraction < r.fraction:
            r.fraction, r.tied, r.hit_brushes, r.normals = fraction, [brush.contents], [brush], normals
        elif fraction >= 0 and abs(fraction - r.fraction) < 1e-9:  # noqa: PLR2004
            r.tied.append(brush.contents)
            r.hit_brushes.append(brush)
            r.normals += normals
    r.touching = bool(r.inside_brushes) and all(on_face(b, start, mins, maxs) for b in r.inside_brushes)
    return r
