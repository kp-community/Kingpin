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
"""kerb.py: gen_kerb, a map to ride over edges: along x from the player start, a flat floor, a kerb across the path, a
raised deck that ends in a ledge back down to the floor, a beam across the path whose underside is above a vehicle's
body and below its rider's head, and the end wall; walls on every side. Built straight into a BSP tree as ramp.py's
map is: every solid is an axial box brush in leaf 0, the solid leaf, and the room's inside is split by the boxes' face
planes into empty leaves and solid ones."""

from collections.abc import Sequence

from gen.bsp import CONTENTS_SOLID, ONE_CLUSTER, STYLE_NONE, Bsp, Node, start_at
from gen.formats import Vec

LENGTH, WIDTH, HEIGHT = 1280, 256, 256  # the room: x 0..LENGTH, y 0..WIDTH, z 0..HEIGHT
THICK = 16  # the brushes' thickness outside the room and under the floor
KERB = (320, 336, 6)  # the kerb: x from, x to, its height (below a wheel's radius, 13, and the body's lift, 13)
DECK = (400, 720, 6)  # the deck, 64 units past the kerb, ending in a ledge at its far x
BEAM = (1024, 1040, 80, 96)  # the beam: x from, x to, its underside and its top (the body's top on the floor is 72.25)
START = start_at((64, 128, 24))
UNLIT = (STYLE_NONE, STYLE_NONE, STYLE_NONE, STYLE_NONE)

Z = 2  # the up axis
Box = tuple[Vec, Vec]
Face = tuple[int, float, int, Box]  # a face's axis, its plane's distance, its side (0: facing +axis) and its extent


def obstacles() -> list[Box]:
    """the boxes on the room's floor, across its whole width: the kerb, the deck and the beam"""
    return [
        ((KERB[0], 0, 0), (KERB[1], WIDTH, KERB[2])),
        ((DECK[0], 0, 0), (DECK[1], WIDTH, DECK[2])),
        ((BEAM[0], 0, BEAM[2]), (BEAM[1], WIDTH, BEAM[3])),
    ]


def _face(b: Bsp, face: Face) -> int:
    """an unlit face on the plane coordinate[axis] = dist over its extent's other two axes, facing +axis (side 0) or
    -axis (1): a floor's texture facing up, a ceiling's facing down, a wall's across"""
    axis, dist, side, (lo, hi) = face
    a, c = [i for i in range(3) if i != axis]
    corners = []
    for u, v in ((lo[a], lo[c]), (hi[a], lo[c]), (hi[a], hi[c]), (lo[a], hi[c])):
        p = [0.0, 0.0, 0.0]
        p[axis], p[a], p[c] = dist, u, v
        corners.append((p[0], p[1], p[2]))
    name = "gen/wall" if axis != Z else "gen/floor" if side == 0 else "gen/ceil"
    return b.polygon(axis, dist, side, corners, ti=b.tex(name, axis), styles=UNLIT, lightofs=-1)


def _faces(box: Box) -> list[Face]:
    """the box's faces that face into the room (a face on the floor or a wall is left out): axis, dist, side, and the
    face's extent"""
    lo, hi = box
    room = ((0, 0, 0), (LENGTH, WIDTH, HEIGHT))
    out: list[Face] = []
    for axis in range(3):
        for side, dist in ((0, hi[axis]), (1, lo[axis])):
            if room[0][axis] < dist < room[1][axis]:
                out.append((axis, dist, side, box))
    return out


def _cuts(region: Box, box: Box) -> list[tuple[int, float]]:
    """the box's face planes that cut the region in two"""
    ends = ((axis, d) for axis in range(3) for d in (box[0][axis], box[1][axis]))
    return [(axis, d) for axis, d in ends if region[0][axis] < d < region[1][axis]]


def _inside(region: Box, box: Box) -> bool:
    return all(box[0][i] <= region[0][i] and region[1][i] <= box[1][i] for i in range(3))


def _overlaps(region: Box, box: Box) -> bool:
    return all(box[0][i] < region[1][i] and region[0][i] < box[1][i] for i in range(3))


def _split(b: Bsp, region: Box, boxes: Sequence[Box], planes: dict[tuple[int, float], int]) -> int:
    """the tree of the region: a node on the first box face plane that cuts it (in the boxes' order, each node's front
    the side above its plane), down to empty leaves (cluster 0, area 1; their faces are set later) and the solid leaf
    0 where a box holds the region; returns a node, or -(leaf + 1). planes: the first node of each plane"""
    near = [box for box in boxes if _overlaps(region, box)]
    if not near:
        return -(b.leaf(0, 0, 1, region[0], region[1], faces=[]) + 1)
    if any(_inside(region, box) for box in near):
        return -1
    axis, dist = next(cut for box in near for cut in _cuts(region, box))
    node = b.node(axis, dist, (0, 0, 0), (LENGTH, WIDTH, HEIGHT), [])
    planes.setdefault((axis, dist), node)
    above = list(region[0]), list(region[1])
    below = list(region[0]), list(region[1])
    above[0][axis] = below[1][axis] = dist
    front = _split(b, (tuple(above[0]), tuple(above[1])), near, planes)
    back = _split(b, (tuple(below[0]), tuple(below[1])), near, planes)
    b.nodes[node].children = [front, back]
    return node


def kerb_map(*, qbsp: bool = False) -> bytes:
    """the file (qbsp: in the QBSP map layout, Bsp.pack). The tree: the room's five walls and its floor (each a node
    with the room in front of it or behind it), then the room's inside split by the obstacles' faces. Every face is
    unlit and is on the first node of its plane; every empty leaf sees every face. One cluster; the player start at
    START."""
    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (LENGTH, WIDTH, HEIGHT), faces=[])
    room: Box = ((0, 0, 0), (LENGTH, WIDTH, HEIGHT))
    solids: list[Box] = [
        ((0, 0, -THICK), (LENGTH, WIDTH, 0)),
        ((0, 0, HEIGHT), (LENGTH, WIDTH, HEIGHT + THICK)),
        ((-THICK, 0, -THICK), (0, WIDTH, HEIGHT + THICK)),
        ((LENGTH, 0, -THICK), (LENGTH + THICK, WIDTH, HEIGHT + THICK)),
        ((-THICK, -THICK, -THICK), (LENGTH + THICK, 0, HEIGHT + THICK)),
        ((-THICK, WIDTH, -THICK), (LENGTH + THICK, WIDTH + THICK, HEIGHT + THICK)),
    ]
    b.leaf_brushes[0] = [b.brush(lo, hi) for lo, hi in solids + obstacles()]

    # the room's walls, ceiling and floor first, so that the root is node 0; the room is in front of a wall whose
    # plane faces into it
    walls: list[tuple[int, float, bool]] = [(Z, HEIGHT, False), (1, 0, True), (1, WIDTH, False), (0, 0, True)]
    walls += [(0, LENGTH, False), (Z, 0, True)]
    chain = [b.node(axis, dist, room[0], room[1], []) for axis, dist, _ in walls]
    for k in range(len(chain) - 1):
        b.nodes[chain[k]].children = [chain[k + 1], -1] if walls[k][2] else [-1, chain[k + 1]]
    planes = {(axis, dist): node for (axis, dist, _), node in zip(walls, chain, strict=True)}
    b.nodes[chain[-1]].children = [_split(b, room, obstacles(), planes), -1]

    # the faces, node by node (a node's faces are consecutive): the room's own on its walls' nodes, the obstacles' on
    # the first node of each of their planes
    faces: dict[int, list[Face]] = {node: [] for node in planes.values()}
    for (axis, dist, inward), node in zip(walls, chain, strict=True):
        faces[node].append((axis, dist, 0 if inward else 1, room))
    for face in (face for box in obstacles() for face in _faces(box)):
        faces[planes[face[0], face[1]]].append(face)
    for node in sorted(faces):
        made = [_face(b, face) for face in faces[node]]
        b.nodes[node] = Node(b.nodes[node].plane, b.nodes[node].children, room[0], room[1], made)

    # every empty leaf sees every face: one range of leaf faces shared by all of them
    first = len(b.leaffaces)
    b.leaffaces += list(range(len(b.faces)))
    for k, (contents, cluster, area, lo, hi, _, _) in enumerate(b.leafs):
        if contents == 0:
            b.leafs[k] = (contents, cluster, area, lo, hi, first, len(b.faces))
    b.models = [(room[0], room[1], (0, 0, 0), chain[0], 0, len(b.faces))]
    world = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n'
    return b.pack(world + START, ONE_CLUSTER, [(0, 0), (0, 0)], (), qbsp=qbsp)


def maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the kerb's map by file name; qbsp: in the QBSP map layout"""
    return {"gen_kerb": kerb_map(qbsp=qbsp)}
