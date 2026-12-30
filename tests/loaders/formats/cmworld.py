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
"""cmworld.py: maps for the collision tests (tests/README.md, "The loader tests"), built from the records of bsp.py so
that a person can work out what a query must answer from the description alone.

The method: empty space is the one shared empty leaf (leaf 1; leaf 0 is the solid leaf outside the map, with no
brushes, as in compiled maps). A brush is a chain of nodes on its own planes in the order of its sides, each node
having the empty leaf outside the plane and the next node inside it; the last node leads to the brush's leaf, which
lists the brush and has its contents. (The engine reads an axial plane as the one that points to +x, +y or +z, so a
node on a plane that points the other way is stored as that plane with its sides swapped.) Brushes that do not overlap
sit under axial separator nodes between them. Every brush side has its own texinfo, named for its brush and side
(`t2/s_nx`: brush `s`, its side facing -x), so the surface name of a hit says which face was hit. A box brush has its
six sides in the order +x, -x, +y, -y, +z, -z."""

import math
from collections.abc import Sequence
from dataclasses import dataclass

from loaders.formats import bsp
from loaders.formats.common import FormatError, f32

SIDES = ("px", "nx", "py", "ny", "pz", "nz")  # the order of a box brush's sides
SOLID, SURF_SPECULAR, SURF_METAL = bsp.CONTENTS_SOLID, bsp.SURF_SPECULAR, bsp.SURF_METAL
WATER, ALPHA = 32, 128
PLAYERCLIP, MONSTERCLIP, CURRENT_90, LADDER = 0x10000, 0x20000, 0x80000, 0x20000000
BIT31 = 0x80000000
SURF_WOOD = 0x8000000

EMPTY = -2  # the child that is the empty leaf (leaf 1)
VOID = -1  # and the solid leaf outside the map (leaf 0)


def signed(x: int) -> int:
    """a 32-bit pattern as the signed value the file holds"""
    return x - (1 << 32) if x >= 1 << 31 else x


@dataclass
class Side:
    """a brush side's surface: the texinfo's texture name (None: texinfo -1, the null surface), flags and value"""

    name: str | None
    flags: int = 0
    value: int = 0


@dataclass
class BrushDef:
    """a brush: its planes as (normal, distance), its sides in the same order, its contents"""

    planes: list[tuple[tuple[float, float, float], float]]
    sides: list[Side]
    contents: int


def box_brush(
    mins: Sequence[float], maxs: Sequence[float], contents: int, tag: str, sides: dict[str, Side] | None = None
) -> BrushDef:
    """the box mins..maxs: the planes +x, -x, +y, -y, +z, -z. Each side is named f"t2/{tag}_{side}" unless `sides` (by
    the names px, nx, py, ny, pz, nz) gives it another surface"""
    planes: list[tuple[tuple[float, float, float], float]] = []
    for axis in range(3):
        unit = [0.0, 0.0, 0.0]
        unit[axis] = 1.0
        planes.append(((unit[0], unit[1], unit[2]), float(maxs[axis])))
        unit[axis] = -1.0
        planes.append(((unit[0], unit[1], unit[2]), 0.0 - float(mins[axis])))
    surfaces = [(sides or {}).get(s, Side(f"t2/{tag}_{s}")) for s in SIDES]
    return BrushDef(planes, surfaces, contents)


class World:
    """a collision map being built (see the module's description)"""

    def __init__(self) -> None:
        self.b = bsp.Bsp(entities=b'{\n"classname" "worldspawn"\n}\n\0')
        self.b.areas = [bsp.Area(0, 0)]
        self.b.leafs = [bsp.leaf(SOLID), bsp.leaf(0)]
        self.planes: dict[tuple[float | int | None, ...], int] = {}
        self.texinfos: dict[tuple[str, int, int], int] = {}

    def plane(self, normal: tuple[float, float, float], dist: float, ptype: int | None = None) -> int:
        """the plane's number (made on its first use); its type is the axis of an axial normal, else 3 + the axis it is
        nearest to, unless ptype says another"""
        key = (*normal, dist, ptype)
        if key not in self.planes:
            axial = [i for i in range(3) if abs(normal[i]) == 1.0]
            if ptype is None:
                ptype = axial[0] if axial else 3 + max(range(3), key=lambda i: abs(normal[i]))
            self.planes[key] = len(self.b.planes)
            self.b.planes.append(bsp.Plane(list(normal), dist, ptype))
        return self.planes[key]

    def texinfo(self, side: Side) -> int:
        """the texinfo of a side (-1 for no surface)"""
        if side.name is None:
            return -1
        key = (side.name, side.flags, side.value)
        if key not in self.texinfos:
            self.texinfos[key] = len(self.b.texinfo)
            self.b.texinfo.append(
                bsp.Texinfo(
                    [[1.0, 0.0, 0.0, 0.0], [0.0, -1.0, 0.0, 0.0]], side.flags, side.value, bsp.texname(side.name), -1
                )
            )
        return self.texinfos[key]

    def brush(self, bd: BrushDef) -> int:
        """the brush's number: its sides are added"""
        if len(bd.planes) != len(bd.sides):
            msg = "a brush has a surface for each plane"
            raise FormatError(msg)
        first = len(self.b.brushsides)
        for (normal, dist), side in zip(bd.planes, bd.sides, strict=True):
            self.b.brushsides.append(bsp.Brushside(self.plane(normal, dist), self.texinfo(side)))
        self.b.brushes.append(bsp.Brush(first, len(bd.planes), signed(bd.contents)))
        return len(self.b.brushes) - 1

    def leaf(self, contents: int, brushes: Sequence[int]) -> int:
        """a leaf with these contents listing these brushes: the child that is it"""
        first = len(self.b.leafbrushes)
        self.b.leafbrushes += brushes
        leaf = bsp.leaf(signed(contents))
        leaf.firstleafbrush, leaf.numleafbrushes = first, len(brushes)
        self.b.leafs.append(leaf)
        return -1 - (len(self.b.leafs) - 1)

    def node(
        self, normal: tuple[float, float, float], dist: float, front: int, back: int, ptype: int | None = None
    ) -> int:
        """a node on the plane normal.p = dist: the child that is it. The engine finds the side of an axial plane from
        the coordinate along its axis alone, so a plane whose normal points to -x, -y or -z is made the plane that
        points the other way (the sides swap), as the map compilers do"""
        axial = [i for i in range(3) if abs(normal[i]) == 1.0]
        if axial and normal[axial[0]] < 0:
            normal, dist, front, back = (-normal[0], -normal[1], -normal[2]), -dist, back, front
            normal = (normal[0] + 0.0, normal[1] + 0.0, normal[2] + 0.0)  # no negative zeros
            dist += 0.0
        self.b.nodes.append(bsp.Node(self.plane(normal, dist, ptype), [front, back], [0, 0, 0], [0, 0, 0], 0, 0))
        return len(self.b.nodes) - 1

    def chain(self, planes: Sequence[tuple[tuple[float, float, float], float]], leaf: int, front: int = EMPTY) -> int:
        """nodes on these planes (normal, distance) in order, each with `front` (the empty leaf) in front and the next
        behind, the last one with `leaf` behind: the first node"""
        ref = leaf
        for normal, dist in reversed(planes):
            ref = self.node(normal, dist, front, ref)
        return ref

    def solid(self, bd: BrushDef) -> int:
        """a brush as a chain of its own planes ending in its leaf: the first node (or the leaf, with no planes)"""
        number = self.brush(bd)
        return self.chain(bd.planes, self.leaf(bd.contents, [number]))

    def separator(self, axis: int, dist: float, front: int, back: int) -> int:
        """an axial node: what is at least `dist` along the axis is in front"""
        unit = [0.0, 0.0, 0.0]
        unit[axis] = 1.0
        return self.node((unit[0], unit[1], unit[2]), dist, front, back)

    def filler(self) -> None:
        """what a map must have though it uses none: a surface, and a brush that has no sides in the leaf brush list
        (the loader refuses a map with no list)"""
        self.texinfo(Side("t2/none"))
        self.b.brushes.append(bsp.Brush(len(self.b.brushsides), 0, SOLID))
        self.b.leafbrushes.append(len(self.b.brushes) - 1)

    def renumber(self, first: int) -> None:
        """the nodes in the order a walk from `first` meets them (the world's head node is node 0, as the engine's point
        lookups assume), then the nodes of the other models; the models' head nodes follow"""
        order: list[int] = []
        seen: set[int] = set()
        stack = [first]
        while stack:
            ref = stack.pop()
            if ref >= 0 and ref not in seen:
                seen.add(ref)
                order.append(ref)
                stack += [self.b.nodes[ref].children[1], self.b.nodes[ref].children[0]]
        order += [i for i in range(len(self.b.nodes)) if i not in seen]
        new = {old: i for i, old in enumerate(order)}
        nodes = [self.b.nodes[old] for old in order]
        for n in nodes:
            n.children = [new[c] if c >= 0 else c for c in n.children]
        self.b.nodes = nodes
        for m in self.b.models:
            if m.headnode >= 0:
                m.headnode = new[m.headnode]

    def model(self, head: int, mins: Sequence[float], maxs: Sequence[float]) -> None:
        """a model with this head node (a node, or a leaf as -1 - leaf)"""
        self.b.models.append(bsp.Model(list(map(float, mins)), list(map(float, maxs)), [0.0, 0.0, 0.0], head, 0, 0))


def box_planes(mins: Sequence[float], maxs: Sequence[float]) -> list[tuple[tuple[float, float, float], float]]:
    """the six planes of a box in a box brush's order (the planes of a group of brushes' bounds)"""
    return box_brush(mins, maxs, 0, "").planes


def room() -> bsp.Bsp:
    """cmw_room: a room, x, y and z from -512 to 512, inside a shell of six 64-unit brushes (floor and ceiling over
    the whole 576 square, the four walls between them), with solid leaf 0 outside. Inside, along the x axis at
    y = z = 0, between x = -384 and 384, seven brushes of 128 by 128 in y and z, from -x to +x:

        w  water + current_90 (0x80020)  x -384..-256       l  solid + ladder (0x20000001)    x -224..-208
        p  playerclip (0x10000)          x -128..-112       m  monsterclip (0x20000)          x -64..-48
        x  solid + bit 31 (0x80000001)   x 32..48           a  alpha (0x80)                   x 128..144
        s  solid (1)                     x 256..384

    s has surfaces: +x metal, value 7; -x wood; +y specular, value 100; -y none; +z metal + specular, value 3; -z
    texinfo -1. n (solid) is x -32..32, y 128..192, z -64..64, its sides' texture names 16, 15, 32, 31 characters long
    (+x, -x, +y, -y).
    q1 (solid) x 0..64, y 256..320 and q2 (playerclip) y 320..384, both z -64..64, are in one leaf that lists both.
    Models: *1 the door d (solid, x -32..32, y -8..8, z -64..64, with a node chain of its own), *2 a model whose head
    node is a leaf that lists a solid cube of 32 around the origin (c)."""
    w = World()
    big = 576.0
    shell = [
        box_brush((-big, -big, -big), (big, big, -512), SOLID, "fl"),
        box_brush((-big, -big, 512), (big, big, big), SOLID, "ce"),
        box_brush((-big, -big, -512), (-512, big, 512), SOLID, "wnx"),
        box_brush((512, -big, -512), (big, big, 512), SOLID, "wpx"),
        box_brush((-512, -big, -512), (512, -512, 512), SOLID, "wny"),
        box_brush((-512, 512, -512), (512, big, 512), SOLID, "wpy"),
    ]
    fl, ce, wnx, wpx, wny, wpy = (w.solid(b) for b in shell)

    lane = (-64, 64)

    def slab(x0: float, x1: float, contents: int, tag: str, sides: dict[str, Side] | None = None) -> BrushDef:
        return box_brush((x0, lane[0], lane[0]), (x1, lane[1], lane[1]), contents, tag, sides)

    s_sides = {
        "px": Side("t2/s_px", SURF_METAL, 7),
        "nx": Side("t2/s_nx", SURF_WOOD),
        "py": Side("t2/s_py", SURF_SPECULAR, 100),
        "pz": Side("t2/s_pz", SURF_METAL | SURF_SPECULAR, 3),
        "nz": Side(None),
    }
    along_x = [
        (-384, -256, WATER | CURRENT_90, "w", None),
        (-224, -208, SOLID | LADDER, "l", None),
        (-128, -112, PLAYERCLIP, "p", None),
        (-64, -48, MONSTERCLIP, "m", None),
        (32, 48, SOLID | BIT31, "x", None),
        (128, 144, ALPHA, "a", None),
        (256, 384, SOLID, "s", s_sides),
    ]
    chains = [w.solid(slab(x0, x1, c, tag, sides)) for x0, x1, c, tag, sides in along_x]
    lane_tree = chains[-1]
    for i in range(len(along_x) - 2, -1, -1):
        middle = (along_x[i][1] + along_x[i + 1][0]) / 2  # between brush i and the next
        lane_tree = w.separator(0, middle, lane_tree, chains[i])

    names = {
        "px": Side(f"t2/n_px_{'a' * 8}"),  # 16 characters
        "nx": Side(f"t2/n_nx_{'a' * 7}"),  # 15
        "py": Side(f"t2/n_py_{'a' * 24}"),  # 32
        "ny": Side(f"t2/n_ny_{'a' * 23}"),  # 31
    }
    for side, want in (("px", 16), ("nx", 15), ("py", 32), ("ny", 31)):
        if len(names[side].name or "") != want:
            msg = f"the name of side {side} is not {want} characters"
            raise FormatError(msg)
    n = w.solid(box_brush((-32, 128, -64), (32, 192, 64), SOLID, "n", names))

    q1 = w.brush(box_brush((0, 256, -64), (64, 320, 64), SOLID, "q1"))
    q2 = w.brush(box_brush((0, 320, -64), (64, 384, 64), PLAYERCLIP, "q2"))
    pair = w.chain(box_planes((0, 256, -64), (64, 384, 64)), w.leaf(SOLID | PLAYERCLIP, [q1, q2]))

    # inside the room: y below 96 is the lane, up to 224 n, then the pair
    inner = w.separator(1, 96, w.separator(1, 224, pair, n), lane_tree)
    # the shell: below the floor top, above the ceiling bottom, the walls beside, then the room
    walls = w.separator(
        0, -512, w.separator(0, 512, wpx, w.separator(1, -512, w.separator(1, 512, wpy, inner), wny)), wnx
    )
    tree = w.separator(2, -512, w.separator(2, 512, ce, walls), fl)
    # outside the shell is leaf 0: the six planes of the outer box, each with the void in front
    ref = w.chain(box_planes((-big,) * 3, (big,) * 3), tree, VOID)
    w.model(ref, (-big,) * 3, (big,) * 3)
    w.model(w.solid(box_brush((-32, -8, -64), (32, 8, 64), SOLID, "d")), (-32, -8, -64), (32, 8, 64))
    cube = w.brush(box_brush((-16, -16, -16), (16, 16, 16), SOLID, "c"))
    w.model(w.leaf(SOLID, [cube]), (-16, -16, -16), (16, 16, 16))
    w.renumber(ref)
    return w.b


def wedge() -> bsp.Bsp:
    """cmw_wedge: two models of a wedge, the triangle x >= 0, z >= 0, 0.6 x + 0.8 z <= 76.8 (corners (0, 0), (128, 0),
    (0, 96)) extruded 64 either way in y. *1 has the five planes of the wedge (x = 0, z = 0, y = +-64 and the slanted
    one, whose normal 0.6 0 0.8 is not exact in a float); *2 has a sixth, x = 128, which cuts nothing of the wedge but
    moves the box's contact away from the corner: a box swept at the wedge touches the slanted plane's offset where no
    part of the wedge is without it. The world has no brush (one node)."""
    w = World()
    slant = ((0.6, 0.0, 0.8), 76.8)
    flat = [((-1.0, 0.0, 0.0), 0.0), ((0.0, 0.0, -1.0), 0.0), ((0.0, 1.0, 0.0), 64.0), ((0.0, -1.0, 0.0), 64.0)]
    w.model(w.separator(0, 1000, EMPTY, EMPTY), (-64, -64, -64), (1000, 64, 128))
    for tag, extra in (("wd", []), ("wb", [((1.0, 0.0, 0.0), 128.0)])):
        planes = [*flat, slant, *extra]
        names = ["nx", "nz", "py", "ny", "sl"] + ["px"] * len(extra)
        sides = [Side(f"t2/{tag}_{n}") for n in names]
        w.model(w.solid(BrushDef(planes, sides, SOLID)), (0, -64, 0), (128, 64, 96))
    w.renumber(w.b.models[0].headnode)
    return w.b


def ramp() -> bsp.Bsp:
    """cmw_ramp: a ramp up onto a platform, two solid brushes whose crest is an edge of both, in a world with no walls.
    The wedge r is x 0..128, y -64..64, z from 0 up to the slope 0.8 z = 0.6 x: the slope rises 3 in 4 (36.87 degrees)
    from the line x = 0, z = 0 to the crest x = 128, z = 96. Its sides: z = 0 (-z), y = 64 (+y), y = -64 (-y),
    x = 128 (+x) and the slope (the normal -0.6 0 0.8, which is not exact in a float, at distance 0). The platform p
    is the box x 128..384, y -64..64, z 0..96 (sides in a box brush's order): its top is level with the crest and its
    -x face is the wedge's +x face, so the crest, x = 128, z = 96, is an edge of both brushes and neither has a plane
    that runs on past it. Each brush is a chain of its own planes; the node x = 128 has the platform in front and the
    wedge behind."""
    w = World()
    slope = ((-0.6, 0.0, 0.8), 0.0)
    planes = [
        ((0.0, 0.0, -1.0), 0.0),
        ((0.0, 1.0, 0.0), 64.0),
        ((0.0, -1.0, 0.0), 64.0),
        ((1.0, 0.0, 0.0), 128.0),
        slope,
    ]
    sides = [Side(f"t2/r_{n}") for n in ("nz", "py", "ny", "px", "sl")]
    wedge_ref = w.solid(BrushDef(planes, sides, SOLID))
    platform_ref = w.solid(box_brush((128, -64, 0), (384, 64, 96), SOLID, "pf"))
    root = w.separator(0, 128, platform_ref, wedge_ref)
    w.model(root, (0, -64, 0), (384, 64, 96))
    w.renumber(root)
    return w.b


def gem() -> bsp.Bsp:
    """cmw_gem: one solid brush g with slanted faces, in a world with no walls: the eight planes |x| + |y| + |z| = 112
    (normals +-1 +-1 +-1 over sqrt 3, which are not exact in a float, at distance 112 / sqrt 3) cut by the caps
    |x| <= 64, |y| <= 64 and |z| <= 48. Its sides are named t2/g_0 to t2/g_13 in that order (the slanted ones by the
    signs of x, y and z, minus where bit 0, 1, 2 of their number is set; then +x, -x, +y, -y, +z, -z)."""
    w = World()
    root3 = 3**0.5
    planes: list[tuple[tuple[float, float, float], float]] = []
    for k in range(8):
        n = tuple((-1.0 if k >> i & 1 else 1.0) / root3 for i in range(3))
        planes.append(((n[0], n[1], n[2]), 112 / root3))
    planes += box_planes((-64, -64, -48), (64, 64, 48))
    sides = [Side(f"t2/g_{k}") for k in range(len(planes))]
    root = w.solid(BrushDef(planes, sides, SOLID))
    w.model(root, (-64, -64, -48), (64, 64, 48))
    w.renumber(root)
    return w.b


def turned_step(yaw: float, at: tuple[float, float], tag: str) -> BrushDef:
    """the step 256 long, 256 wide and 32 high whose -x face's middle is at `at` on the floor, turned by yaw degrees
    about z: the planes -u, +u, -v, +v, +z, -z (u along its length, v across it), each normal and distance rounded to a
    float as the map holds them"""
    a = math.radians(yaw)
    u, v = (math.cos(a), math.sin(a)), (-math.sin(a), math.cos(a))
    across = u[0] * at[0] + u[1] * at[1]
    side = v[0] * at[0] + v[1] * at[1]
    flat = [
        ((-u[0], -u[1]), -across),
        ((u[0], u[1]), across + 256),
        ((-v[0], -v[1]), -side + 128),
        ((v[0], v[1]), side + 128),
    ]
    planes = [((f32(n[0]) + 0.0, f32(n[1]) + 0.0, 0.0), f32(d)) for n, d in flat]
    planes += [((0.0, 0.0, 1.0), 32.0), ((0.0, 0.0, -1.0), 0.0)]
    sides = [Side(f"t2/{tag}_{n}") for n in ("nu", "pu", "nv", "pv", "pz", "nz")]
    return BrushDef(planes, sides, SOLID)


def course() -> bsp.Bsp:
    """cmw_course: a floor and the things a rolling or flying sphere meets, in a world with no walls. The floor is two
    solid brushes, f1 x -4096..0 and f2 x 0..4096 (y -4096..4096, z -64..0), whose tops lie on the one plane z = 0 and
    meet at the seam x = 0. On it, along x at y -128..128:
      k  a step x 256..512, z 0..32: its top edge x = 256, z = 32 runs along y
      b  a beam x 1024..1088, z 96..128, its underside 96 above the floor
      t  a wall 1 unit thick, x 1536..1537, z 0..256
      h  a wall x 2048..2112, y -512..512, z 0..512, whose outer corner x = 2048, y = -512 is an upright edge
      c  a ceiling x 2560..3072, y -512..512, z 640..704
    and the step k turned about z by 30 degrees (k30, its -x face's middle at x 256, y 1024) and by 45 degrees (k45, at
    x 256, y 2048), each 256 long, 256 wide and 32 high (turned_step). Every box brush has its sides in a box brush's
    order; each brush is a chain of its own planes, the floor below the plane z = 0, the brushes on it parted by the
    planes y = 640 and y = 1600 and, in the row along x, x = 768, 1300, 1792 and 2336."""
    w = World()
    half = 4096.0
    f1 = w.solid(box_brush((-half, -half, -64), (0, half, 0), SOLID, "f1"))
    f2 = w.solid(box_brush((0, -half, -64), (half, half, 0), SOLID, "f2"))
    k = w.solid(box_brush((256, -128, 0), (512, 128, 32), SOLID, "k"))
    beam = w.solid(box_brush((1024, -128, 96), (1088, 128, 128), SOLID, "b"))
    thin = w.solid(box_brush((1536, -128, 0), (1537, 128, 256), SOLID, "t"))
    wall = w.solid(box_brush((2048, -512, 0), (2112, 512, 512), SOLID, "h"))
    ceiling = w.solid(box_brush((2560, -512, 640), (3072, 512, 704), SOLID, "c"))
    k30 = w.solid(turned_step(30, (256, 1024), "k30"))
    k45 = w.solid(turned_step(45, (256, 2048), "k45"))
    far = w.separator(0, 1792, w.separator(0, 2336, ceiling, wall), thin)
    row = w.separator(0, 768, w.separator(0, 1300, far, beam), k)
    above = w.separator(1, 640, w.separator(1, 1600, k45, k30), row)
    root = w.separator(2, 0, above, w.separator(0, 0, f2, f1))
    w.model(root, (-half, -half, -64), (half, half, 512))
    w.renumber(root)
    return w.b


def split() -> bsp.Bsp:
    """cmw_split: groups of brushes in shared leaves, along the x axis, in a world with no walls. A group is a chain of
    nodes on the planes of its bounds and one leaf listing its brushes in the order given:
      g1  b1 solid x 0..64, y 0..64 and b2 playerclip x 0..64, y 64..128 (z -32..32), listed b1, b2
      g2  b3 solid x 200..264, y 0..64 and b4 playerclip x 200..264, y 64..128, listed b4, b3
      g3  o1 solid x 400..464 and o2 playerclip x 432..496 (y 0..64, z -32..32), overlapping, listed o1, o2
      g4  o3 solid x 600..664 and o4 playerclip x 632..696, overlapping, listed o4, o3
      g5  t solid x -332..-268, y and z -32..32, split by the plane x = -300 into two leaves that both list it
      g6  u solid x -532..-468, y and z -32..32, in one leaf that lists it twice"""
    w = World()
    z = (-32, 32)

    def group(bounds: tuple[Sequence[float], Sequence[float]], listed: list[int], contents: int) -> int:
        return w.chain(box_planes(*bounds), w.leaf(contents, listed))

    b1 = w.brush(box_brush((0, 0, z[0]), (64, 64, z[1]), SOLID, "b1"))
    b2 = w.brush(box_brush((0, 64, z[0]), (64, 128, z[1]), PLAYERCLIP, "b2"))
    b3 = w.brush(box_brush((200, 0, z[0]), (264, 64, z[1]), SOLID, "b3"))
    b4 = w.brush(box_brush((200, 64, z[0]), (264, 128, z[1]), PLAYERCLIP, "b4"))
    o1 = w.brush(box_brush((400, 0, z[0]), (464, 64, z[1]), SOLID, "o1"))
    o2 = w.brush(box_brush((432, 0, z[0]), (496, 64, z[1]), PLAYERCLIP, "o2"))
    o3 = w.brush(box_brush((600, 0, z[0]), (664, 64, z[1]), SOLID, "o3"))
    o4 = w.brush(box_brush((632, 0, z[0]), (696, 64, z[1]), PLAYERCLIP, "o4"))
    t_def = box_brush((-332, -32, z[0]), (-268, 32, z[1]), SOLID, "t")
    t = w.brush(t_def)
    u_def = box_brush((-532, -32, z[0]), (-468, 32, z[1]), SOLID, "u")
    u = w.brush(u_def)
    both = SOLID | PLAYERCLIP
    g1 = group(((0, 0, z[0]), (64, 128, z[1])), [b1, b2], both)
    g2 = group(((200, 0, z[0]), (264, 128, z[1])), [b4, b3], both)
    g3 = group(((400, 0, z[0]), (496, 64, z[1])), [o1, o2], both)
    g4 = group(((600, 0, z[0]), (696, 64, z[1])), [o4, o3], both)
    # t is in two leaves: the chain of its planes twice, in front of and behind the plane x = -300
    g5 = w.separator(0, -300, w.chain(t_def.planes, w.leaf(SOLID, [t])), w.chain(t_def.planes, w.leaf(SOLID, [t])))
    g6 = w.chain(u_def.planes, w.leaf(SOLID, [u, u]))
    # from -x to +x: g6, g5, g1, g2, g3, g4 with a separator between each pair
    order = [g6, g5, g1, g2, g3, g4]
    cuts = [-400, -150, 100, 300, 550]
    tree = order[-1]
    for i in range(len(cuts) - 1, -1, -1):
        tree = w.separator(0, cuts[i], tree, order[i])
    w.model(tree, (-600, -64, -64), (800, 160, 64))
    w.renumber(tree)
    return w.b


def quirk() -> bsp.Bsp:
    """cmw_quirk: one model for each oddity of the collision map's own reading of a map. The world is a node on the
    plane with the normal 0 1 0 and distance 0 whose type says 0 (x), with leaf 2 in front and leaf 3 behind (for the
    point lookups, which start at node 0); the models are
      *1  a box x 0..64, y 0..64, z -32..32 whose leaf has the contents playerclip and lists a solid brush (q) of it
      *2  the same box, whose leaf (solid) lists a brush with no sides
      *3, *4, *5  a node on the plane x = 0 (y = 0, z = 0) whose type says 3 (4, 5), so the engine takes the side from
          the dot product; in front a leaf of contents playerclip, behind the empty leaf
      *6  a node on the plane with the normal 0 1 0 and distance 0 whose type says 0 (x): the engine takes the side from
          the x coordinate and ignores the normal; in front a leaf of contents playerclip, behind a leaf of water"""
    w = World()
    # the world: the plane with the normal 0 1 0 whose type says x, leaf 2 in front and leaf 3 behind (tests of the
    # point lookup, which starts at node 0)
    w.model(w.node((0.0, 1.0, 0.0), 0.0, w.leaf(0, []), w.leaf(0, []), 0), (-64, -64, -64), (1000, 64, 64))
    box = ((0, 0, -32), (64, 64, 32))
    q = w.brush(box_brush(*box, SOLID, "q"))
    w.model(w.chain(box_planes(*box), w.leaf(PLAYERCLIP, [q])), *box)
    none = w.brush(BrushDef([], [], SOLID))
    w.model(w.chain(box_planes(*box), w.leaf(SOLID, [none])), *box)
    for axis in range(3):
        unit = [0.0, 0.0, 0.0]
        unit[axis] = 1.0
        head = w.node((unit[0], unit[1], unit[2]), 0.0, w.leaf(PLAYERCLIP, []), EMPTY, 3 + axis)
        w.model(head, (-64,) * 3, (64,) * 3)
    w.model(w.node((0.0, 1.0, 0.0), 0.0, w.leaf(PLAYERCLIP, []), w.leaf(WATER, []), 0), (-64,) * 3, (64,) * 3)
    w.renumber(w.b.models[0].headnode)
    return w.b


def many(slot: int) -> bsp.Bsp:
    """cmw_many: 1,100 leaves in a row along x, each 8 units thick, from x = 8800 down to 0 (the plane x = 8800 - 8 k
    has leaf k in front of it), all but one the empty leaf; leaf `slot` (0 based, in the order a walk of the tree lists
    them, which is k) is a solid brush that fills it, y and z -8..8. The world has no other brush."""
    w = World()
    count, top = 1100, 8800.0
    brush = w.brush(box_brush((top - 8 * (slot + 1), -8, -8), (top - 8 * slot, 8, 8), SOLID, "m"))
    ref = EMPTY  # behind the last plane (x < 8)
    for k in range(count - 1, -1, -1):
        leaf = w.leaf(SOLID, [brush]) if k == slot else EMPTY
        ref = w.separator(0, top - 8 * k, leaf, ref)
    w.model(ref, (0, -8, -8), (top, 8, 8))
    w.renumber(ref)
    return w.b


def regions(w: World, refs: Sequence[int]) -> int:
    """the first node of a row of regions along x, 1,000 wide, region k from x = 1000 k to 1000 (k + 1) (the first
    reaching down to minus infinity, the last up to plus infinity), each reached through axial nodes only"""
    tree = refs[-1]
    for i in range(len(refs) - 2, -1, -1):
        tree = w.separator(0, 1000.0 * (i + 1), tree, refs[i])
    return tree


def octants() -> bsp.Bsp:
    """cmw_octants: eight regions along x, each with one node on a slanted plane whose normal is 0.5, 0.25, 0.125 with
    the signs of the region's number's bits (bit 0 for x, 1 for y, 2 for z, so the plane's sign bits are the number)
    through the point (1000 k + 500, 0, 0); in front of it leaf 2 + 2 k, behind it leaf 3 + 2 k, both empty. All the
    numbers are exact in a float, so a box's side of a plane is exact too."""
    w = World()
    w.filler()
    refs = []
    for k in range(8):
        normal = (-0.5 if k & 1 else 0.5, -0.25 if k & 2 else 0.25, -0.125 if k & 4 else 0.125)
        dist = normal[0] * (1000 * k + 500)
        refs.append(w.node(normal, dist, w.leaf(0, []), w.leaf(0, [])))
    root = regions(w, refs)
    w.model(root, (-1000, -1000, -1000), (9000, 1000, 1000))
    w.renumber(root)
    return w.b


def edge_planes(planes: Sequence[tuple[tuple[float, float, float], float]]) -> bsp.Bsp:
    """cmw_edge: regions along x as cmw_octants', region k with one node on the plane planes[k] (normal, distance), leaf
    2 + 2 k in front of it, leaf 3 + 2 k behind"""
    w = World()
    w.filler()
    refs = [w.node(normal, dist, w.leaf(0, []), w.leaf(0, [])) for normal, dist in planes]
    root = regions(w, refs)
    w.model(root, (-1000, -1000, -1000), (1000.0 * len(planes) + 1000, 1000, 1000))
    w.renumber(root)
    return w.b


def balanced(w: World, refs: Sequence[int]) -> int:
    """a balanced tree of axial nodes over these children, the first child behind every plane and the last in front of
    every plane (each node's plane is x = half its children's count: only the tree's shape and the children's order
    count)"""
    if len(refs) == 1:
        return refs[0]
    half = len(refs) // 2
    return w.separator(0, float(half), balanced(w, refs[half:]), balanced(w, refs[:half]))


def visibility(
    clusters: Sequence[int],
    lump: bytes = b"",
    *,
    models: Sequence[Sequence[int]] = (),
) -> bsp.Bsp:
    """cmv_*: a world of leaves with cluster clusters[k] for leaf 2 + k, in a balanced tree (the tree's planes are not
    where the leaves are: only its shape, the leaves' order, matters to what the tests ask), and the visibility lump
    given. models: for each, the clusters of the leaves of a tree of its own (its leaves are numbered after the
    world's)"""
    w = World()
    w.filler()
    leaves = [w.leaf(0, []) for _ in clusters]
    for ref, cluster in zip(leaves, clusters, strict=True):
        w.b.leafs[-1 - ref].cluster = cluster
    root = balanced(w, leaves)
    w.model(root, (0, -1, -1), (len(clusters), 1, 1))
    for model in models:
        refs = []
        for cluster in model:
            ref = w.leaf(0, [])
            w.b.leafs[-1 - ref].cluster = cluster
            refs.append(ref)
        w.model(balanced(w, refs), (0, -1, -1), (len(model), 1, 1))
    w.renumber(root)
    w.b.visibility = lump
    return w.b


def both(edges: Sequence[tuple[int, int, int]]) -> dict[int, list[tuple[int, int]]]:
    """the portal records of area portals joining two areas: for each (number, a, b), the record in each area's list"""
    records: dict[int, list[tuple[int, int]]] = {}
    for number, a, b in edges:
        records.setdefault(a, []).append((number, b))
        records.setdefault(b, []).append((number, a))
    return records


def areas(count: int, records: dict[int, list[tuple[int, int]]] | None = None) -> bsp.Bsp:
    """cma_*: a map of `count` areas (the world has one empty leaf in area 0 and nothing else) with the area portal
    records given for each area: (the portal's number, the area it leads to), in each area's own list"""
    w = World()
    w.filler()
    w.model(w.separator(0, 1000, EMPTY, EMPTY), (-64, -64, -64), (1000, 64, 64))
    w.renumber(w.b.models[0].headnode)
    w.b.areas = []
    for area in range(count):
        mine = (records or {}).get(area, [])
        w.b.areas.append(bsp.Area(len(mine), len(w.b.areaportals)))
        w.b.areaportals += [bsp.Areaportal(number, other) for number, other in mine]
    return w.b
