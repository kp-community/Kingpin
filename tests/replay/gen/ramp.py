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
"""ramp.py: gen_ramp, a map to drive up: a flat floor, a ramp whose crest meets the side of a separate platform brush,
walls on every side, built straight into a BSP tree as bsp.py's maps are (the ramp's surface is a node plane that is not
axial)."""

import math
from collections.abc import Sequence

from gen.bsp import CONTENTS_SOLID, ONE_CLUSTER, Bsp, Node, start_at
from gen.formats import Point, Vec

LENGTH, WIDTH, HEIGHT = 1280, 256, 256  # the room: x 0..LENGTH, y 0..WIDTH, z 0..HEIGHT
RAMP_X0, RAMP_X1, RISE = 256, 512, 64  # the ramp rises RISE from z = 0 at RAMP_X0 to the platform's top at RAMP_X1
THICK = 16  # the brushes' thickness outside the room and under the floor
START = start_at((64, 128, 24))


def _sloped_plane(b: Bsp) -> int:
    """the ramp's surface as a map plane (its normal up and back, toward -x) and the plane facing the other way after
    it: the index of the first"""
    run = RAMP_X1 - RAMP_X0
    length = math.hypot(run, RISE)
    normal = (-RISE / length, 0.0, run / length)
    dist = normal[0] * RAMP_X0
    b.planes.append((normal, dist, 5))  # type 5: nearest the z axis, as PLANE_ANYZ
    b.planes.append((tuple(-c for c in normal), -dist, 5))
    return len(b.planes) - 2


def _face(b: Bsp, plane: int, side: int, corners: Sequence[Point], texinfo: int) -> int:
    """an unlit face on a plane with its own vertices and edges, wound clockwise seen from its front (side 0: the
    plane's normal side, 1: the other); corners go round the polygon in either direction"""
    normal = b.planes[plane][0]
    pts = list(corners)
    e1 = [pts[1][i] - pts[0][i] for i in range(3)]
    e2 = [pts[2][i] - pts[0][i] for i in range(3)]
    cross = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
    facing = sum(cross[i] * normal[i] for i in range(3)) * (1 if side == 0 else -1)
    if facing > 0:
        pts.reverse()
    first, base = len(b.surfedges), len(b.verts)
    b.verts.extend(pts)
    for k in range(len(pts)):
        b.edges.append((base + k, base + (k + 1) % len(pts)))
        b.surfedges.append(len(b.edges) - 1)
    b.faces.append((plane, side, first, len(pts), texinfo, (255, 255, 255, 255), -1))
    return len(b.faces) - 1


def _rect_z(z: float, x0: float, x1: float) -> list[Point]:
    """the corners of the room's width on the plane z, from x0 to x1"""
    return [(x0, 0, z), (x1, 0, z), (x1, WIDTH, z), (x0, WIDTH, z)]


def _rect_x(x: float, z0: float, z1: float) -> list[Point]:
    """the corners of the room's width on the plane x, from z0 to z1"""
    return [(x, 0, z0), (x, WIDTH, z0), (x, WIDTH, z1), (x, 0, z1)]


def _node(b: Bsp, plane: int, box: tuple[Vec, Vec], faces: Sequence[int]) -> int:
    b.nodes.append(Node(plane, [0, 0], box[0], box[1], list(faces)))
    return len(b.nodes) - 1


def _brush(b: Bsp, sides: Sequence[int]) -> int:
    b.brushes.append(len(b.brushsides))
    b.brushsides += sides
    return len(b.brushes) - 1


def ramp_map(*, qbsp: bool = False) -> bytes:
    """the file (qbsp: in the QBSP map layout, Bsp.pack). The ramp is a wedge brush (x RAMP_X0 to RAMP_X1) whose top
    ends at the platform's top, and the platform a box brush of its own from RAMP_X1 on, so that the two meet along an
    edge with no brush across it; the wedge is deliberately left unbevelled at that edge (a seventh side would take a
    brush writer of its own). Every solid is a brush in leaf 0, the solid leaf, as in bsp.wide_corridor. The tree: the
    room's five walls (floor excluded), then the floor's flat part, the ramp's surface and the platform's top, each a
    node with the room's empty space in front of it. One cluster; the player start at START."""
    b = Bsp()
    plane = b.plane
    b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (LENGTH, WIDTH, HEIGHT), faces=[])
    slope = _sloped_plane(b)
    top = RISE

    # the brushes, six sides each: the room's floor, the ramp's wedge, the platform, the walls and the ceiling
    brushes = [b.brush((0, 0, -THICK), (RAMP_X0, WIDTH, 0)), b.brush((RAMP_X1, 0, -THICK), (LENGTH, WIDTH, top))]
    brushes.append(
        _brush(
            b,
            [
                slope,
                plane(2, -THICK) + 1,
                plane(0, RAMP_X0) + 1,
                plane(0, RAMP_X1),
                plane(1, WIDTH),
                plane(1, 0) + 1,
            ],
        )
    )
    brushes += [
        b.brush((-THICK, 0, -THICK), (0, WIDTH, HEIGHT + THICK)),
        b.brush((LENGTH, 0, -THICK), (LENGTH + THICK, WIDTH, HEIGHT + THICK)),
        b.brush((-THICK, -THICK, -THICK), (LENGTH + THICK, 0, HEIGHT + THICK)),
        b.brush((-THICK, WIDTH, -THICK), (LENGTH + THICK, WIDTH + THICK, HEIGHT + THICK)),
        b.brush((0, 0, HEIGHT), (LENGTH, WIDTH, HEIGHT + THICK)),
    ]
    b.leaf_brushes[0] = brushes

    # the faces, by the node whose plane they lie on; the walls above the ground are polygons along its profile
    floor_ti, ceil_ti = b.tex("gen/floor", 2), b.tex("gen/ceil", 2)
    side_ti, end_ti = b.tex("gen/wall", 1), b.tex("gen/wall", 0)
    b.texinfo.append(((1.0, 0.0, 0.0), (0.0, -1.0, 0.0), 0, 0, "gen/floor"))  # the ramp's, along its slope
    slope_ti = len(b.texinfo) - 1
    # a side wall's face above the ground, in three convex pieces: over the floor, the ramp and the platform
    pieces = [
        [(0, 0), (RAMP_X0, 0), (RAMP_X0, HEIGHT), (0, HEIGHT)],
        [(RAMP_X0, 0), (RAMP_X1, top), (RAMP_X1, HEIGHT), (RAMP_X0, HEIGHT)],
        [(RAMP_X1, top), (LENGTH, top), (LENGTH, HEIGHT), (RAMP_X1, HEIGHT)],
    ]
    floor = _face(b, plane(2, 0), 0, _rect_z(0, 0, RAMP_X0), floor_ti)
    ramp = _face(
        b,
        slope,
        0,
        [(RAMP_X0, 0, 0), (RAMP_X1, 0, top), (RAMP_X1, WIDTH, top), (RAMP_X0, WIDTH, 0)],
        slope_ti,
    )
    platform = _face(b, plane(2, top), 0, _rect_z(top, RAMP_X1, LENGTH), floor_ti)
    ceil = _face(b, plane(2, HEIGHT), 1, _rect_z(HEIGHT, 0, LENGTH), ceil_ti)
    wall0 = [_face(b, plane(1, 0), 0, [(x, 0, z) for x, z in piece], side_ti) for piece in pieces]
    wall1 = [_face(b, plane(1, WIDTH), 1, [(x, WIDTH, z) for x, z in piece], side_ti) for piece in pieces]
    end0 = _face(b, plane(0, 0), 0, _rect_x(0, 0, HEIGHT), end_ti)
    end1 = _face(b, plane(0, LENGTH), 1, _rect_x(LENGTH, top, HEIGHT), end_ti)
    everything = sorted([floor, ramp, platform, ceil, *wall0, *wall1, end0, end1])

    # three empty leaves (above the flat floor, the ramp and the platform), each of which sees every face
    box = ((0, 0, 0), (LENGTH, WIDTH, HEIGHT))
    flat = b.leaf(0, 0, 1, (0, 0, 0), (RAMP_X0, WIDTH, HEIGHT), faces=everything)
    above_ramp = b.leaf(0, 0, 1, (RAMP_X0, 0, 0), (RAMP_X1, WIDTH, HEIGHT), faces=everything)
    above_platform = b.leaf(0, 0, 1, (RAMP_X1, 0, top), (LENGTH, WIDTH, HEIGHT), faces=everything)
    walls = [(plane(2, HEIGHT), False, [ceil]), (plane(1, 0), True, wall0), (plane(1, WIDTH), False, wall1)]
    walls += [(plane(0, 0), True, [end0]), (plane(0, LENGTH), False, [end1])]
    chain = [_node(b, p, box, fs) for p, _, fs in walls]
    cut_flat = _node(b, plane(2, 0), box, [floor])
    cut_ramp = _node(b, slope, box, [ramp])
    cut_platform = _node(b, plane(2, top), box, [platform])
    split_ramp = _node(b, plane(0, RAMP_X1), box, [])
    split_floor = _node(b, plane(0, RAMP_X0), box, [])
    for k in range(len(chain) - 1):  # a node's children: its front, then its back; the room is on the front of a wall
        b.nodes[chain[k]].children = [chain[k + 1], -1] if walls[k][1] else [-1, chain[k + 1]]
    b.nodes[chain[-1]].children = [-1, split_floor]  # the last wall has the room behind it
    b.nodes[split_floor].children = [split_ramp, cut_flat]
    b.nodes[split_ramp].children = [cut_platform, cut_ramp]
    b.nodes[cut_flat].children = [-(flat + 1), -1]
    b.nodes[cut_ramp].children = [-(above_ramp + 1), -1]
    b.nodes[cut_platform].children = [-(above_platform + 1), -1]
    b.models = [((0, 0, 0), (LENGTH, WIDTH, HEIGHT), (0, 0, 0), chain[0], 0, len(b.faces))]
    world = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n'
    return b.pack(world + START, ONE_CLUSTER, [(0, 0), (0, 0)], (), qbsp=qbsp)


def maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the ramp's map by file name; qbsp: in the QBSP map layout (the loader tests compare it with the map's twin)"""
    return {"gen_ramp": ramp_map(qbsp=qbsp)}
