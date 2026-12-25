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
"""bspxlight.py: the BSPX lighting lumps a map compiler writes after a map's lumps (ref_gl/gl_bspx.h), encoded from
their layout: LIGHTGRID_OCTREE, the map's light at the points of a 3D grid, and DECOUPLED_LM, a second, finer lightmap
for each face. The one encoder of the lumps, for the scenes' maps and the loader cases; maps() are the maps the
light-grid and fine-lightmap scenes play on."""

import math
import struct
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass

from gen import bsp
from gen.formats import RGB, Point

LGRID_NAME = b"LIGHTGRID_OCTREE"
LGRID_HEADER_SIZE = 41  # dist, size, mins, num_styles, root
OCCLUDED = 0x40000000  # a child (or the root) that is an occluded block
LEAF = 0x80000000  # a child (or the root) that is a leaf: the leaf's index with this bit
POINT_OCCLUDED = 0xFF
CHILDREN = 8

Int3 = tuple[int, int, int]
Vec3 = tuple[float, float, float]
Pair = tuple[int, int, int, int]  # a light style and its colour: style, r, g, b (0 to 255)
GridPoint = Sequence[Pair] | None  # None: occluded
GridNode = tuple[Int3, Sequence[int]]  # the division point (in grid points), the eight children
GridLeaf = tuple[Int3, Int3, Sequence[GridPoint]]  # mins, size (in grid points), the points: x fastest, then y, then z
PointAt = Callable[[int, int, int], GridPoint]  # a point's light by its place in the grid


def point_bytes(p: GridPoint) -> bytes:
    """a grid point: POINT_OCCLUDED, or its count of pairs and the pairs (any count: a case may write a bad one)"""
    if p is None:
        return bytes([POINT_OCCLUDED])
    return bytes([len(p)]) + b"".join(bytes(pair) for pair in p)


def lightgrid_octree(  # noqa: PLR0917 (the lump's fields, in its order)
    dist: Vec3,
    size: Int3,
    mins: Vec3,
    root: int,
    nodes: Sequence[GridNode],
    leafs: Sequence[GridLeaf],
    *,
    num_styles: int = 0,
    tail: bytes = b"",
) -> bytes:
    """a LIGHTGRID_OCTREE lump: the header (grid point (x, y, z) is at mins + (x, y, z) * dist; size in grid points;
    num_styles, which the renderer does not read; the root), the nodes and the leaves with their counts, then tail.
    root and children: a node's index, LEAF | a leaf's index, or OCCLUDED. Nothing is checked, so a case can write
    any damage"""
    out = struct.pack("<3f3i3fBI", *dist, *size, *mins, num_styles, root)
    out += struct.pack("<I", len(nodes))
    for division, children in nodes:
        out += struct.pack(f"<3i{len(children)}I", *division, *children)
    out += struct.pack("<I", len(leafs))
    for leaf_mins, leaf_size, points in leafs:
        out += struct.pack("<3i3i", *leaf_mins, *leaf_size) + b"".join(point_bytes(p) for p in points)
    return out + tail


def block(mins: Int3, size: Int3, point: PointAt) -> GridLeaf:
    """a leaf of the grid points from mins, size of them on each axis, each lit as point says"""
    x0, y0, z0 = mins
    points = [point(x0 + x, y0 + y, z0 + z) for z in range(size[2]) for y in range(size[1]) for x in range(size[0])]
    return mins, size, points


def one_leaf(dist: Vec3, size: Int3, mins: Vec3, point: PointAt) -> bytes:
    """a grid that is one leaf, its root, holding every point"""
    return lightgrid_octree(dist, size, mins, LEAF, [], [block((0, 0, 0), size, point)])


def octants(size: Int3, division: Int3) -> list[tuple[Int3, Int3]]:
    """the eight blocks (mins, size) a node at division cuts a grid of this size into, in the order of its children:
    child k holds the points at or past the division on x when k & 4, on y when k & 2, on z when k & 1"""
    out = []
    for k in range(CHILDREN):
        past = (k & 4, k & 2, k & 1)
        lo = tuple(d if p else 0 for d, p in zip(division, past, strict=True))
        n = tuple(s - d if p else d for s, d, p in zip(size, division, past, strict=True))
        out.append(((lo[0], lo[1], lo[2]), (n[0], n[1], n[2])))
    return out


def eight_leaves(
    dist: Vec3, size: Int3, mins: Vec3, division: Int3, point: PointAt, *, occluded: Sequence[int] = ()
) -> bytes:
    """a grid whose root is one node at division over a leaf for each of its eight blocks (octants()); the children
    named in occluded are occluded blocks instead of leaves"""
    children: list[int] = []
    leafs: list[GridLeaf] = []
    for k, (lo, n) in enumerate(octants(size, division)):
        if k in occluded:
            children.append(OCCLUDED)
        else:
            children.append(LEAF | len(leafs))
            leafs.append(block(lo, n, point))
    return lightgrid_octree(dist, size, mins, 0, [(division, children)], leafs)


# ---- the maps of the light-grid scenes (scenes/world/world_lightgrid.py) ----

DARK: RGB = (40, 40, 40)  # the light of every face of the scenes' maps
MODEL = (160, 128, 0)  # where the scenes stand the model in room A: grid point AT_MODEL of ROOM_GRID
# room A's grid: a point every 32 units over the room, from 64 units under its floor
ROOM_GRID: tuple[Vec3, Int3, Vec3] = ((32.0, 32.0, 32.0), (9, 9, 7), (0.0, 0.0, -64.0))
AT_MODEL = (5, 4, 2)  # the node's division: the model and the seven grid points past it are in its child 7
BRIGHT: RGB = (192, 192, 192)
# the mix: two rows of grid points 128 units apart on y, blue at y 64 and red at y 192, on x 160 and z 0 (and 64 units
# past them); the scenes stand models at y 64, 128 and 192
MIX_GRID: tuple[Vec3, Int3, Vec3] = ((64.0, 128.0, 64.0), (2, 2, 2), (160.0, 64.0, 0.0))
MIX_Y = (64, 128, 192)
BLUE: RGB = (40, 60, 220)
RED: RGB = (220, 50, 40)


def _bright(_x: int, _y: int, _z: int) -> GridPoint:
    return [(0, *BRIGHT)]


def _two_rows(_x: int, y: int, _z: int) -> GridPoint:
    return [(0, *(RED if y else BLUE))]


def grids() -> dict[str, bytes]:
    """the light grids of the scenes' maps, by map name: gen_lgrid bright at the model (a node over eight leaves, all
    bright), gen_lgrid_occl the same with the model's block occluded, gen_lgrid_mix one leaf of a blue and a red row"""
    dist, size, mins = ROOM_GRID
    return {
        "gen_lgrid": eight_leaves(dist, size, mins, AT_MODEL, _bright),
        "gen_lgrid_occl": eight_leaves(dist, size, mins, AT_MODEL, _bright, occluded=(CHILDREN - 1,)),
        "gen_lgrid_mix": one_leaf(*MIX_GRID, _two_rows),
    }


def grid_maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the light-grid scenes' maps by name, each the two-room map lit DARK with one light style on room A's floor, and
    no water or sky (nothing in view that changes with the time, so two frames of two of these maps can be equal), with
    its BSPX lumps: those of grids(), and gen_lgrid_none without any. qbsp: in the QBSP map layout"""
    lumps: dict[str, list[tuple[bytes, bytes]]] = {name: [(LGRID_NAME, lump)] for name, lump in grids().items()}
    lumps["gen_lgrid_none"] = []
    one_style = (0, bsp.STYLE_NONE, bsp.STYLE_NONE, bsp.STYLE_NONE)
    return {
        name: bsp.two_rooms("gen", DARK, one_style, sky=False, water=False, qbsp=qbsp, bspx=bspx)
        for name, bspx in lumps.items()
    }


# ---- DECOUPLED_LM: a second, finer lightmap for each face ----

DLM_NAME = b"DECOUPLED_LM"
DLM_NONE = -1  # a record's offset: the face has no fine lightmap
Axis = Sequence[float]  # a direction in the world
Row = tuple[float, float, float, float]  # a world point p is at lightmap position row . (p, 1) on this row's axis
FineRecord = tuple[int, int, int, tuple[Row, Row]]  # width, height (luxels), offset into the lighting lump, the rows
NO_FINE: FineRecord = (0, 0, DLM_NONE, ((0.0, 0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 0.0)))


def decoupled_lm(records: Sequence[FineRecord]) -> bytes:
    """a DECOUPLED_LM lump: one record for each face, in face order: width and height (uint16), the offset of its
    samples in the lighting lump (int32), the two rows (float). Nothing is checked, so a case can write any damage"""
    return b"".join(struct.pack("<2Hi8f", w, h, ofs, *rows[0], *rows[1]) for w, h, ofs, rows in records)


def luxel_frame(
    points: Sequence[Sequence[float]], axes: tuple[Axis, Axis], luxel: float
) -> tuple[int, int, tuple[Row, Row]]:
    """the lightmap of a face with these vertices whose luxels are `luxel` units apart along each of two axes (unit
    world axes, as a compiler lays a fine lightmap out; or a texture's axes, whose lightmap at luxel 16 is the face's
    16-unit one): its width, its height and the rows that put the vertices inside [0, width - 1] x [0, height - 1],
    luxel 0 at the lowest whole luxel position on each axis"""
    sizes: list[int] = []
    rows: list[Row] = []
    for axis in axes:
        at = [sum(p[k] * axis[k] for k in range(3)) / luxel for p in points]
        low = math.floor(min(at))
        sizes.append(math.ceil(max(at)) - low + 1)
        rows.append((axis[0] / luxel, axis[1] / luxel, axis[2] / luxel, float(-low)))
    return sizes[0], sizes[1], (rows[0], rows[1])


def world_axes(axis: int) -> tuple[Axis, Axis]:
    """the two world axes of a face across `axis` (the axis of its normal), in their order, as a compiler takes a fine
    lightmap's axes from the face's dominant axis"""
    a, b = (k for k in range(3) if k != axis)
    unit = ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))
    return unit[a], unit[b]


LuxelAt = Callable[[int, int], RGB]  # a lightmap's colour at luxel (column, row)


@dataclass(frozen=True)
class FineLight:
    """a fine lightmap: its axes (None: the face's texture axes), the units between luxels, its colours"""

    axes: tuple[Axis, Axis] | None
    luxel: float
    colour: LuxelAt


@dataclass(frozen=True)
class FaceLight:
    """the light of a face: its 16-unit lightmap's colours, and its fine lightmap (None: no fine lightmap)"""

    coarse: LuxelAt
    fine: FineLight | None = None


def luxels(width: int, height: int, colour: LuxelAt) -> bytes:
    """a lightmap of one style: width * height RGB luxels, row by row"""
    return b"".join(bytes(colour(i, j)) for j in range(height) for i in range(width))


GREY: RGB = (128, 128, 128)  # every 16-unit lightmap a fine one replaces, and every face lit_room is given no light for
ROOM_TEXTURES = {"floor": "gen/floor", "ceil": "gen/ceil"}  # the other faces of lit_room are gen/wall


def flat(colour: RGB) -> LuxelAt:
    return lambda _i, _j: colour


def _corners(axis: int, dist: float) -> list[Point]:
    """the corners of a room face on the plane coordinate[axis] = dist: the room's square on the floor and the ceiling,
    its full height on a wall"""
    a, b = (k for k in range(3) if k != axis)
    top = {0: bsp.ROOM_SIZE, 1: bsp.ROOM_SIZE, 2: bsp.ROOM_HEIGHT}
    corners: list[Point] = []
    for u, v in ((0, 0), (top[a], 0), (top[a], top[b]), (0, top[b])):
        p = [0.0, 0.0, 0.0]
        p[axis], p[a], p[b] = dist, u, v
        corners.append((p[0], p[1], p[2]))
    return corners


def lit_room(lights: Mapping[str, FaceLight], *, lump: bool = True, qbsp: bool = False) -> bytes:
    """a box room, x and y 0 .. bsp.ROOM_SIZE and z 0 .. bsp.ROOM_HEIGHT, each wall one face with one light style and
    the texture axes of one texel a unit (bsp.Bsp.tex), lit as `lights` says by the wall's name (bsp.ROOM_WALLS; a
    wall it leaves out is flat GREY): every face's 16-unit lightmap, then every fine lightmap after them in the lighting
    lump, and a DECOUPLED_LM lump of a record for each face (NO_FINE for a face without a fine lightmap); lump False:
    the same lighting, no BSPX directory. The player start in the room, one cluster; qbsp: the QBSP map layout"""
    b = bsp.Bsp()
    solid = b.leaf(bsp.CONTENTS_SOLID, -1, 0, (0, 0, 0), (0, 0, 0), faces=[])
    b.leaf_brushes[solid] = [b.brush((0, 0, -16), (bsp.ROOM_SIZE, bsp.ROOM_SIZE, 0))]
    dist = {"floor": 0, "ceil": bsp.ROOM_HEIGHT, "x0": 0, "x1": bsp.ROOM_SIZE, "y0": 0, "y1": bsp.ROOM_SIZE}
    fine: list[tuple[list[Point], tuple[Axis, Axis], FineLight | None]] = []
    for name, (axis, front) in bsp.ROOM_WALLS.items():
        light = lights.get(name, FaceLight(flat(GREY)))
        corners = _corners(axis, dist[name])
        ti = b.tex(ROOM_TEXTURES.get(name, "gen/wall"), axis)
        tex_axes = (b.texinfo[ti][0], b.texinfo[ti][1])
        w, h, _ = luxel_frame(corners, tex_axes, 16)
        lightofs = len(b.lighting)
        b.lighting += luxels(w, h, light.coarse)
        b.polygon(axis, dist[name], 0 if front else 1, corners, ti=ti, styles=bsp.LIT, lightofs=lightofs)
        fine.append((corners, tex_axes, light.fine))
    records: list[FineRecord] = []
    for corners, tex_axes, f in fine:
        if f is None:
            records.append(NO_FINE)
            continue
        w, h, rows = luxel_frame(corners, f.axes or tex_axes, f.luxel)
        records.append((w, h, len(b.lighting), rows))
        b.lighting += luxels(w, h, f.colour)
    faces = list(range(len(b.faces)))
    box: tuple[Point, Point] = ((0, 0, 0), (bsp.ROOM_SIZE, bsp.ROOM_SIZE, bsp.ROOM_HEIGHT))
    leaf = b.leaf(0, 0, 1, *box, faces=faces)
    nodes = [b.node(axis, dist[name], *box, [face]) for face, (name, (axis, _)) in enumerate(bsp.ROOM_WALLS.items())]
    for k, (_, front) in enumerate(bsp.ROOM_WALLS.values()):
        inside = nodes[k + 1] if k + 1 < len(nodes) else -(leaf + 1)
        b.nodes[nodes[k]].children = [inside, -(solid + 1)] if front else [-(solid + 1), inside]
    b.models = [(*box, (0, 0, 0), nodes[0], 0, len(faces))]
    world = '{\n"classname" "worldspawn"\n}\n' + bsp.START
    bspx = [(DLM_NAME, decoupled_lm(records))] if lump else []
    return b.pack(world, bsp.ONE_CLUSTER, [(0, 0), (0, 0)], [], qbsp=qbsp, bspx=bspx)


# ---- the maps of the fine-lightmap scene (scenes/world/world_finelightmaps.py) ----

FINE_WALL, FINE_FLOOR = "x1", "floor"  # the wall in front of the scene's view (EYE) and the floor, by lit_room's names
CHECKER: tuple[RGB, RGB] = ((60, 200, 80), (200, 60, 200))
WALL_LUXEL = 4.0  # gen_finelm's wall: a fine luxel every 4 units, each a square of the checkerboard
FLOOR_LUXEL = 8.0  # gen_finelm's floor
HALF = bsp.ROOM_SIZE // 2  # the floor is RED where y >= HALF, BLUE elsewhere
FINE_MODELS: tuple[Point, Point] = ((160, 192, 0), (160, 64, 0))  # a model on the red half, one on the blue half


def _checker(i: int, j: int) -> RGB:
    return CHECKER[(i + j) % 2]


def _halves_world(_i: int, j: int) -> RGB:
    """the floor's colours on world axes x and y from the room's corner, FLOOR_LUXEL units a luxel"""
    return RED if j * FLOOR_LUXEL >= HALF else BLUE


def _halves_texture(_i: int, j: int) -> RGB:
    """the floor's colours on its texture axes (s = x, t = -y, from y = ROOM_SIZE), 16 units a luxel"""
    return RED if bsp.ROOM_SIZE - 16 * j >= HALF else BLUE


def fine_maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the fine-lightmap scene's maps by name, each a lit_room whose faces other than the wall in front and the floor
    are flat GREY with no fine lightmap: gen_finelm, the wall's fine lightmap a checkerboard of 4-unit luxels and the
    floor's RED and BLUE halves of 8-unit luxels, both on world axes as a compiler lays them out, over flat GREY 16-unit
    lightmaps; gen_finelm_none, the same file without the lump (its lighting the same); and the twins:
    gen_finelm_twin_a, 16-unit lightmaps of a luxel checkerboard on the wall and the two halves on the floor, no lump,
    and gen_finelm_twin_b, its 16-unit lightmaps flat GREY and fine lightmaps of twin a's samples on the texture axes
    at 16 units a luxel, so that luxel (i, j) lies where it lies in twin a. qbsp: the QBSP map layout"""
    finelm = {
        FINE_WALL: FaceLight(flat(GREY), FineLight(world_axes(0), WALL_LUXEL, _checker)),
        FINE_FLOOR: FaceLight(flat(GREY), FineLight(world_axes(2), FLOOR_LUXEL, _halves_world)),
    }
    twin_a = {FINE_WALL: FaceLight(_checker), FINE_FLOOR: FaceLight(_halves_texture)}
    twin_b = {
        FINE_WALL: FaceLight(flat(GREY), FineLight(None, 16, _checker)),
        FINE_FLOOR: FaceLight(flat(GREY), FineLight(None, 16, _halves_texture)),
    }
    return {
        "gen_finelm": lit_room(finelm, qbsp=qbsp),
        "gen_finelm_none": lit_room(finelm, lump=False, qbsp=qbsp),
        "gen_finelm_twin_a": lit_room(twin_a, lump=False, qbsp=qbsp),
        "gen_finelm_twin_b": lit_room(twin_b, qbsp=qbsp),
    }


def maps(*, qbsp: bool = False) -> dict[str, bytes]:
    """the maps of the scenes of the BSPX lighting lumps by name: grid_maps() and fine_maps(). qbsp: in the QBSP map
    layout (the loader tests compare these with the maps' QBSP twins)"""
    return grid_maps(qbsp=qbsp) | fine_maps(qbsp=qbsp)
