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
"""bsp_collision.py: every lump of a map in the collision map loader (and the collision side
of the lumps the renderer reads too): the counts at their limits (and at the box hull's room), brushes and their sides,
brush side planes and texinfo, areas and area portals, the contents bits of a leaf, leaf 0 and the empty leaf, leaf
brushes, then the nodes, the visibility lump and the models. These run on the collision loader only (the headless
host, outside Windows)."""

import struct
from collections.abc import Callable, Iterator
from dataclasses import replace

from loaders.cases import Case, Drop, Ok
from loaders.formats import bsp

INT_MAX, INT_MIN = 0x7FFFFFFF, -0x80000000
MASK32 = 0xFFFFFFFF


def loads(name: str, part: str, doc: str, b: bsp.Bsp, *, fields: dict[str, str] | None = None) -> Case:
    """a map the collision loader takes, with the values the map says it has (and the values the case names)"""
    return Case(name, part, doc, b.build(), None, "accept", engine=Ok(fields or {}), bsp=b)


def loads_past(name: str, part: str, doc: str, b: bsp.Bsp) -> Case:
    """a map past what Kingpin 1.21's collision loader takes, which this one takes (its arrays are sized from the
    file)"""
    return replace(loads(name, part, doc, b), was="drop")


def refuses(name: str, part: str, doc: str, b: bsp.Bsp, msg: str, *, was: str = "accept-unsafe") -> Case:
    """a map the collision loader refuses, with a message that matches msg"""
    return Case(name, part, doc, b.build(), None, was, engine=Drop(msg), bsp=b)


# ---- the counts at their limits (BSP-CM-01) ----


def grow_texinfo(b: bsp.Bsp, n: int) -> None:
    b.texinfo = [b.texinfo[0]] * n


def grow_planes(b: bsp.Bsp, n: int) -> None:
    b.planes = [b.planes[0]] * n


def grow_nodes(b: bsp.Bsp, n: int) -> None:
    b.nodes = [b.nodes[0]] + [replace(b.nodes[0], numfaces=0)] * (n - 1)  # the face belongs to the first


def grow_brushes(b: bsp.Bsp, n: int) -> None:
    b.brushes = [b.brushes[0]] * n


def grow_leafbrushes(b: bsp.Bsp, n: int) -> None:
    b.leafbrushes = [0] * n


def grow_brushsides(b: bsp.Bsp, n: int) -> None:
    b.brushsides = [bsp.Brushside(0, 0)] * n


def grow_leafs(b: bsp.Bsp, n: int) -> None:
    b.leafs = b.leafs[:2] + [b.leafs[1]] * (n - 2)


def grow_areaportals(b: bsp.Bsp, n: int) -> None:
    b.areaportals = [bsp.Areaportal(0, 0)] * n


def grow_areas(b: bsp.Bsp, n: int) -> None:
    b.areas = [bsp.Area(0, 0)] * n


def grow_models(b: bsp.Bsp, n: int) -> None:
    b.models = [b.models[0]] * n


def grow_visibility(b: bsp.Bsp, n: int) -> None:
    b.visibility = struct.pack("<i", 0) + bytes(n - 4)


# lump: Kingpin 1.21's limit, the most its collision map held and still had room for the box hull (6 nodes, 1 brush,
# 6 brush sides, 12 planes, 1 leaf and 1 leaf brush), and how the count is made. This loader sizes its arrays from the
# file, with the box hull's room after them.
LIMITS: tuple[tuple[str, int, int, Callable[[bsp.Bsp, int], None]], ...] = (
    ("texinfo", bsp.MAX_MAP_TEXINFO, bsp.MAX_MAP_TEXINFO, grow_texinfo),
    ("planes", bsp.MAX_MAP_PLANES, bsp.MAX_MAP_PLANES - 12, grow_planes),
    ("nodes", bsp.MAX_MAP_NODES, bsp.MAX_MAP_NODES - 6, grow_nodes),
    ("brushes", bsp.MAX_MAP_BRUSHES, bsp.MAX_MAP_BRUSHES - 1, grow_brushes),
    ("leafbrushes", bsp.MAX_MAP_LEAFBRUSHES, bsp.MAX_MAP_LEAFBRUSHES - 1, grow_leafbrushes),
    ("brushsides", bsp.MAX_MAP_BRUSHSIDES, bsp.MAX_MAP_BRUSHSIDES - 6, grow_brushsides),
    ("leafs", bsp.MAX_MAP_LEAFS, bsp.MAX_MAP_LEAFS - 1, grow_leafs),
    ("areaportals", bsp.MAX_MAP_AREAPORTALS, bsp.MAX_MAP_AREAPORTALS, grow_areaportals),
    ("areas", bsp.MAX_MAP_AREAS, bsp.MAX_MAP_AREAS, grow_areas),
    ("models", bsp.MAX_MAP_MODELS, bsp.MAX_MAP_MODELS, grow_models),
    ("visibility", bsp.MAX_MAP_VISIBILITY, bsp.MAX_MAP_VISIBILITY, grow_visibility),
)


def limit_cases() -> Iterator[Case]:
    for lump, limit, fits, grow in LIMITS:
        counts = {"largest": fits, "box_tree": fits + 1, "at_limit": limit, "over": limit + 1}
        unit = "bytes" if lump == "visibility" else lump
        for label, n in counts.items():
            if label == "box_tree" and limit == fits:
                continue  # the limit is the room: the next count is over it
            if label == "at_limit" and limit <= fits + 1:
                continue  # the same count as "largest" or "box_tree"
            b = bsp.minimal()
            grow(b, n)
            name = f"bsp.cm.{lump}_{label}"
            if label == "largest":
                yield loads(name, "BSP-CM-01", f"{n} {unit}, the most Kingpin 1.21's collision map holds", b)
            elif lump == "models" and label == "over":
                yield refuses(name, "BSP-CM-01", f"{n} {unit}, one over the limit", b, r"too many models", was="drop")
            elif label == "over":
                yield loads_past(name, "BSP-CM-01", f"{n} {unit}, one over Kingpin 1.21's limit", b)
            else:
                yield loads_past(name, "BSP-CM-01", f"{n} {unit}: past the room Kingpin 1.21 left for the box hull", b)


def qbsp_wide() -> bsp.Bsp:
    """minimal() in the QBSP layout with a number above 65,535 in each field that widens: 70,001 planes, brushes and
    areas; the node on plane 70,000; leaf 1 in cluster 70,000 (the visibility lump has 70,001 clusters) and area
    70,000; leaf 0's one leaf brush at 70,000, naming brush 70,000, whose one side is on plane 70,000"""
    b = bsp.parse(bsp.twin(bsp.minimal().build()))
    b.planes = b.planes + [b.planes[0]] * (70001 - len(b.planes))
    b.nodes[0].planenum = 70000
    b.areas = [bsp.Area(0, 0)] * 70001
    b.visibility = bsp.visibility(70001)
    b.leafs[1].cluster, b.leafs[1].area = 70000, 70000
    b.leafbrushes = [0] * 70000 + [70000]
    b.leafs[0].firstleafbrush = 70000
    b.brushsides = [bsp.QBrushside(70000, -1)]
    b.brushes = [b.brushes[0]] * 70000 + [bsp.Brush(0, 1, bsp.CONTENTS_SOLID)]
    return b


def qbsp_cases() -> Iterator[Case]:
    doc = "a QBSP map with a number above 65,535 in each widened field"
    yield loads_past("bsp.cm.qbsp_wide", "BSP-CM-01", doc, qbsp_wide())
    b = bsp.parse(bsp.twin(bsp.minimal().build()))
    b.leafs[1].cluster = INT_MAX - 31
    doc = "a QBSP leaf in cluster INT_MAX - 31: the cluster count would pass INT_MAX - 31, past what a row can hold"
    yield refuses("bsp.cm.qbsp_cluster_count", "BSP-CM-01", doc, b, r"Map leaf 1 has a bad cluster, area or brushes")


# ---- brushes and their sides (BSP-CM-02) ----


def with_sides(sides: int, *brushes: tuple[int, int]) -> bsp.Bsp:
    """a map with `sides` brush sides and the brushes given as (first side, number of sides)"""
    b = bsp.minimal()
    b.brushsides = [bsp.Brushside(0, 0) for _ in range(sides)]
    b.brushes = [bsp.Brush(first, num, bsp.CONTENTS_SOLID) for first, num in brushes]
    return b


def brush_cases() -> Iterator[Case]:
    for label, sides, brush in (
        ("fill_the_sides", 3, (0, 3)),
        ("middle", 3, (1, 2)),
        ("none_at_the_end", 3, (3, 0)),
        ("none_without_sides", 0, (0, 0)),
    ):
        yield loads(
            f"bsp.cm.brush_sides_{label}",
            "BSP-CM-02",
            f"a brush of sides {brush[0]} to {brush[0] + brush[1]} of {sides}",
            with_sides(sides, brush),
        )
    for label, sides, brush in (
        ("one_past", 3, (0, 4)),
        ("first_past", 3, (4, 0)),
        ("first_negative", 3, (-1, 1)),
        ("num_negative", 3, (0, -1)),
        ("first_int_max", 3, (INT_MAX, 1)),
        ("num_int_max", 3, (1, INT_MAX)),
        ("num_int_min", 3, (0, INT_MIN)),
        ("one_past_without_sides", 0, (0, 1)),
    ):
        yield refuses(
            f"bsp.cm.brush_sides_{label}",
            "BSP-CM-02",
            f"a brush of {brush[1]} sides from {brush[0]}, of {sides} sides in the map",
            with_sides(sides, brush),
            r"Map brush 0 has bad sides",
        )
    many = bsp.minimal()
    many.brushes = [bsp.Brush(0, 0, c) for c in (0, bsp.CONTENTS_SOLID, MASK32 - (1 << 31), -1)]
    yield loads("bsp.cm.brushes_with_any_contents", "BSP-CM-02", "brushes with any contents", many)
    none = bsp.minimal()
    none.brushes = []
    yield refuses(
        "bsp.cm.brushes_none",
        "BSP-CM-02",
        "no brushes: the leaf brush of the map is not a brush",
        none,
        r"Map leaf brush 0 is not a brush",
    )


# ---- brush side plane and texinfo (BSP-CM-03) ----


def side_map(plane: int, texinfo: int) -> bsp.Bsp:
    b = with_sides(1, (0, 1))
    b.brushsides[0] = bsp.Brushside(plane, texinfo)
    return b


def side_cases() -> Iterator[Case]:
    for label, plane, texinfo in (
        ("plane_first", 0, 0),
        ("plane_last", 1, 0),
        ("texinfo_none", 0, -1),
        ("texinfo_last", 0, 0),
        ("texinfo_below_none", 0, -2),
        ("texinfo_most_negative", 0, -0x8000),
    ):
        yield loads(
            f"bsp.cm.side_{label}",
            "BSP-CM-03",
            f"a brush side on plane {plane} of 2, texinfo {texinfo} of 1",
            side_map(plane, texinfo),
        )
    for label, plane in (("plane_count", 2), ("plane_far", 40000), ("plane_65535", 0xFFFF)):
        yield refuses(
            f"bsp.cm.side_{label}",
            "BSP-CM-03",
            f"a brush side on plane {plane} of 2",
            side_map(plane, 0),
            r"Map brush side 0 has a bad plane",
        )
    for label, texinfo in (("count", 1), ("far", 0x7FFF)):
        yield refuses(
            f"bsp.cm.side_texinfo_{label}",
            "BSP-CM-03",
            f"a brush side of texinfo {texinfo} of 1",
            side_map(0, texinfo),
            r"Bad brushside texinfo",
            was="drop",
        )


# ---- areas and area portals (BSP-CM-04) ----


def area_map(areas: int, portals: list[tuple[int, int]], ranges: list[tuple[int, int]] | None = None) -> bsp.Bsp:
    """a map of `areas` areas (leaf 1 in the last), the area portals given as (portal number, other area), and the
    portals each area holds as (number, first) (none by default: the first area holds them all)"""
    b = bsp.minimal()
    b.areas = [bsp.Area(0, 0) for _ in range(areas)]
    b.areaportals = [bsp.Areaportal(*p) for p in portals]
    if ranges:
        for area, (num, first) in zip(b.areas, ranges, strict=False):
            area.numareaportals, area.firstareaportal = num, first
    elif b.areas:
        b.areas[0].numareaportals = len(portals)
    b.leafs[1].area = max(areas - 1, 0)
    return b


def area_cases() -> Iterator[Case]:
    for n in (1, 2, 8, 9, 37, 255, bsp.MAX_MAP_AREAS):
        yield loads(f"bsp.cm.areas_{n}", "BSP-CM-04", f"{n} areas, a leaf in the last", area_map(n, []))
    yield refuses(
        "bsp.cm.areas_none",
        "BSP-CM-04",
        "no areas: no leaf has an area it is in",
        area_map(0, []),
        r"Map leaf 0 has a bad cluster, area or brushes",
    )
    yield loads("bsp.cm.portals_one", "BSP-CM-04", "an area with a portal to the other", area_map(2, [(1, 1)]))
    yield loads(
        "bsp.cm.portal_number_last",
        "BSP-CM-04",
        "an area portal numbered 1023, the last the engine tracks",
        area_map(2, [(bsp.MAX_MAP_AREAPORTALS - 1, 1)]),
    )
    yield loads(
        "bsp.cm.portals_split",
        "BSP-CM-04",
        "two areas with a portal each, ranges that end at the portals' end",
        area_map(2, [(1, 1), (2, 0)], [(1, 0), (1, 1)]),
    )
    yield loads(
        "bsp.cm.portals_none_at_the_end",
        "BSP-CM-04",
        "an area whose portals are none, starting at the portals' end",
        area_map(2, [(1, 1)], [(1, 0), (0, 1)]),
    )
    for label, portal in (
        ("number_limit", (bsp.MAX_MAP_AREAPORTALS, 1)),
        ("number_negative", (-1, 1)),
        ("number_int_max", (INT_MAX, 1)),
    ):
        yield refuses(
            f"bsp.cm.portal_{label}",
            "BSP-CM-04",
            f"an area portal numbered {portal[0]}",
            area_map(2, [portal]),
            r"Map area portal 0 has a bad number",
        )
    for label, other in (("area_count", 2), ("area_negative", -1), ("area_int_max", INT_MAX)):
        yield refuses(
            f"bsp.cm.portal_{label}",
            "BSP-CM-04",
            f"an area portal to area {other} of 2",
            area_map(2, [(1, other)]),
            r"Map area portal 0 has a bad area",
        )
    for label, ranges in (
        ("one_past", [(2, 0)]),
        ("first_past", [(0, 2)]),
        ("first_negative", [(1, -1)]),
        ("num_negative", [(-1, 0)]),
        ("first_int_max", [(1, INT_MAX)]),
        ("num_int_min", [(INT_MIN, 0)]),
    ):
        yield refuses(
            f"bsp.cm.area_portals_{label}",
            "BSP-CM-04",
            f"an area of {ranges[0][0]} portals from {ranges[0][1]}, of 1 portal in the map",
            area_map(1, [(1, 0)], ranges),
            r"Map area 0 has bad area portals",
        )
    for label, leaf_area in (("count", 1), ("negative", -1), ("far", 0x7FFF)):
        b = bsp.minimal()
        b.leafs[1].area = leaf_area
        yield refuses(
            f"bsp.cm.leaf_area_{label}",
            "BSP-LEAF-02",
            f"a leaf in area {leaf_area} of 1",
            b,
            r"Map leaf 1 has a bad cluster, area or brushes",
        )


# ---- the contents bits of a leaf (BSP-CM-05), leaf 0 and the empty leaf (BSP-CM-06) ----


def contents_map(value: int) -> bsp.Bsp:
    """a map whose head node has the empty leaf in front and a third leaf of this contents behind"""
    b = bsp.minimal()
    b.leafs.append(bsp.leaf(value if value < 1 << 31 else value - (1 << 32)))
    b.nodes[0].children = [-2, -3]
    return b


def contents_cases() -> Iterator[Case]:
    values = {f"bit_{i}": 1 << i for i in range(32)} | {
        "none": 0,
        "all": MASK32,
        "all_but_the_sign": INT_MAX,
        "several": 0x80C00A31,
    }
    for label, value in values.items():
        c = loads(
            f"bsp.cm.contents_{label}",
            "BSP-CM-05",
            f"a leaf of contents {value:#x}, passed through unchanged",
            contents_map(value),
            fields={"contents_above": "0", "contents_below": f"{value:x}"},
        )
        if value == MASK32:
            # the renderer's walks of the node tree take a leaf of contents -1 for an inner node
            c = replace(
                c,
                ref=Drop(r"Mod_LoadLeafs: bad contents of leaf 2 in "),
                was="accept-unsafe",
                why="a leaf of contents -1 is walked as a node, and the tree walk then writes through its fields",
            )
        yield c


def leaf_cases() -> Iterator[Case]:
    for label, contents in (("none", 0), ("window", 3), ("sign_bit", -0x7FFFFFFF), ("lava", 8)):
        b = bsp.minimal()
        b.leafs[0].contents = contents
        yield refuses(
            f"bsp.cm.leaf_0_{label}",
            "BSP-CM-06",
            f"leaf 0 of contents {contents & MASK32:#x}: not exactly solid",
            b,
            r"Map leaf 0 is not CONTENTS_SOLID",
            was="drop",
        )
    only = bsp.minimal()
    only.leafs = only.leafs[:1]
    only.nodes[0].children = [-1, -1]
    yield refuses(
        "bsp.cm.leaf_empty_none_one_leaf",
        "BSP-CM-06",
        "a map of leaf 0 alone: no empty leaf",
        only,
        r"Map does not have an empty leaf",
        was="drop",
    )
    solid = bsp.minimal()
    solid.leafs[1].contents = bsp.CONTENTS_SOLID
    yield refuses(
        "bsp.cm.leaf_empty_none_all_solid",
        "BSP-CM-06",
        "two solid leaves: no empty leaf",
        solid,
        r"Map does not have an empty leaf",
        was="drop",
    )
    late = bsp.minimal()
    late.leafs[1].contents = 8
    late.leafs += [bsp.leaf(8) for _ in range(5)] + [bsp.leaf(0)]
    yield loads("bsp.cm.leaf_empty_last", "BSP-CM-06", "the only empty leaf is the last of eight", late)
    for label, cluster in (("minus_2", -2), ("int_min", -0x8000)):
        b = bsp.minimal()
        b.leafs[1].cluster = cluster
        yield refuses(
            f"bsp.cm.leaf_cluster_{label}",
            "BSP-LEAF-01",
            f"a leaf in cluster {cluster}",
            b,
            r"Map leaf 1 has a bad cluster, area or brushes",
        )
    last = bsp.minimal()
    last.visibility = b""
    last.leafs[1].cluster = len(last.leafs) - 1
    yield loads(
        "bsp.cm.leaf_cluster_last_without_visibility",
        "BSP-LEAF-01",
        f"a leaf in cluster {len(last.leafs) - 1}, one below the leaf count, no visibility",
        last,
    )
    far = bsp.minimal()
    far.visibility = b""
    far.leafs[1].cluster = len(far.leafs)
    yield refuses(
        "bsp.cm.leaf_cluster_far_without_visibility",
        "BSP-LEAF-01",
        f"a leaf in cluster {len(far.leafs)}, the leaf count, no visibility",
        far,
        r"Map leaf 1 has a bad cluster, area or brushes",
    )


# ---- leaf brushes (BSP-CM-07) ----


def leaf_brush_map(first: int, num: int, indexes: list[int] | None = None) -> bsp.Bsp:
    b = bsp.minimal()
    if indexes is not None:
        b.leafbrushes = indexes
    b.leafs[1].firstleafbrush, b.leafs[1].numleafbrushes = first, num
    return b


def leaf_brush_cases() -> Iterator[Case]:
    yield loads("bsp.cm.leafbrush_first", "BSP-CM-07", "a leaf brush that is the first brush", leaf_brush_map(0, 1))
    b = leaf_brush_map(0, 1, [0, 0, 0])
    b.leafs[1].firstleafbrush, b.leafs[1].numleafbrushes = 3, 0
    yield loads("bsp.cm.leafbrush_range_none_at_the_end", "BSP-CM-07", "a leaf with no brushes at the end of 3", b)
    yield loads(
        "bsp.cm.leafbrush_range_fill",
        "BSP-CM-07",
        "a leaf whose brushes are leaf brushes 1 to 3 of 3",
        leaf_brush_map(1, 2, [0, 0, 0]),
    )
    for label, indexes in (("count", [1]), ("far", [40000]), ("last", [0xFFFF]), ("second", [0, 1])):
        yield refuses(
            f"bsp.cm.leafbrush_index_{label}",
            "BSP-CM-07",
            f"a leaf brush {indexes[-1]} of 1 brush",
            leaf_brush_map(0, 1, indexes),
            r"Map leaf brush \d+ is not a brush",
        )
    none = bsp.minimal()
    none.leafbrushes = []
    none.leafs[0].numleafbrushes = none.leafs[1].numleafbrushes = 0
    yield refuses(
        "bsp.cm.leafbrush_none",
        "BSP-CM-07",
        "no leaf brushes at all",
        none,
        r"Map with no planes",
        was="drop",
    )
    for label, first, num in (
        ("one_past", 0, 2),
        ("first_past", 2, 0),
        ("sum_over_65535", 0xFFFF, 1),
        ("far", 0xFFFF, 0xFFFF),
    ):
        yield refuses(
            f"bsp.cm.leafbrush_range_{label}",
            "BSP-CM-07",
            f"a leaf of leaf brushes {first} to {first + num} of 1",
            leaf_brush_map(first, num),
            r"Map leaf 1 has a bad cluster, area or brushes",
        )


# ---- nodes, visibility and models, as the collision loader sees them ----


def node_cases() -> Iterator[Case]:
    for label, value in (
        ("minus_1", -1),
        ("count", 2),
        ("minus_64350", -64350),
        ("int_max", INT_MAX),
        ("int_min", INT_MIN),
    ):
        b = bsp.minimal()
        b.nodes[0].planenum = value
        yield refuses(
            f"bsp.cm.node_plane_{label}",
            "BSP-NODE-01",
            f"a node on plane {value} of 2",
            b,
            r"Map node 0 has a bad plane",
        )
    last = bsp.minimal()
    last.nodes[0].planenum = 1
    yield loads("bsp.cm.node_plane_last", "BSP-NODE-01", "a node on the last plane", last)
    for n in (2, 64):
        b = bsp.minimal()
        bsp.node_chain(b, n)
        yield loads(f"bsp.cm.node_chain_{n}", "BSP-NODE-02", f"{n} nodes in a line, each with a leaf", b)
    deep = bsp.minimal()
    bsp.node_chain(deep, bsp.MAX_NODE_DEPTH + 1)
    yield loads("bsp.cm.node_depth_limit", "BSP-NODE-02", f"a node with {bsp.MAX_NODE_DEPTH} ancestors, the most", deep)
    deeper = bsp.minimal()
    bsp.node_chain(deeper, bsp.MAX_NODE_DEPTH + 2)
    doc = f"a node with {bsp.MAX_NODE_DEPTH + 1} ancestors (the tree's depth has no limit)"
    yield loads_past("bsp.cm.node_depth_over", "BSP-NODE-02", doc, deeper)
    shapes = {
        "child_is_count": ("a node child that is the node count", [[1, -1]], r"Map node 0 has a bad child"),
        "child_far": ("a node child of 40000", [[40000, -1]], r"Map node 0 has a bad child"),
        "leaf_is_count": ("a leaf child that is the leaf count", [[-3, -1]], r"Map node 0 has a bad child"),
        "leaf_int_min": ("a leaf child of INT_MIN", [[INT_MIN, -1]], r"Map node 0 has a bad child"),
        "two_parents": (
            "a node that is the child of two nodes",
            [[1, 1], [-1, -2]],
            r"Map node 1 has two parents",
        ),
        "cycle": (
            "two nodes that are each other's child, below no root",
            [[-1, -2], [2, -1], [1, -1]],
            r"Map nodes are not a tree",
        ),
        "self_child": ("a node that is its own child", [[0, -1]], r"Map nodes are not a tree"),
    }
    for label, (doc, children, msg) in shapes.items():
        b = bsp.minimal()
        b.nodes = [bsp.Node(0, c, [0, 0, 0], [64, 64, 0], 0, 0) for c in children]
        yield refuses(f"bsp.cm.node_{label}", "BSP-NODE-02", doc, b, msg)


def visibility_cases() -> Iterator[Case]:
    def vis(data: bytes) -> bsp.Bsp:
        b = bsp.minimal()
        b.visibility = data
        return b

    yield loads("bsp.cm.vis_none", "BSP-VIS-01", "no visibility lump", vis(b""))
    yield loads(
        "bsp.cm.vis_no_clusters",
        "BSP-VIS-01",
        "a visibility lump of 4 bytes: no clusters",
        vis(bsp.visibility(0, data=b"")),
    )
    b = vis(bsp.visibility(2))
    b.leafs[1].cluster = 1
    yield loads("bsp.cm.vis_two_clusters", "BSP-VIS-01", "two clusters, a leaf in the second", b)
    for n in (1, 2, 3):
        yield refuses(
            f"bsp.cm.vis_bytes_{n}",
            "BSP-VIS-01",
            f"a visibility lump of {n} bytes",
            vis(bytes(n)),
            r"Map has a funny visibility lump",
        )
    for label, count in (("negative", -1), ("one_over", 2), ("int_max", INT_MAX)):
        data = struct.pack("<i", count) + struct.pack("<2i", 12, 12) + b"\xff"
        yield refuses(
            f"bsp.cm.vis_clusters_{label}",
            "BSP-VIS-01",
            f"a visibility lump of 13 bytes that says it has {count} clusters",
            vis(data),
            r"Map has a bad cluster count in its visibility lump",
        )
    for label, offsets in (
        ("negative", (-1, 12)),
        ("phs_negative", (12, -1)),
        ("past_the_end", (12, 13)),
        ("int_max", (INT_MAX, 12)),
    ):
        yield refuses(
            f"bsp.cm.vis_offset_{label}",
            "BSP-VIS-01",
            f"a visibility lump whose offsets are {offsets}",
            vis(bsp.visibility(1, offsets=[offsets])),
            r"Map has a bad offset in its visibility lump",
        )
    used = vis(bsp.visibility(1))
    used.leafs[1].cluster = 1
    yield refuses(
        "bsp.cm.vis_leaf_cluster_over",
        "BSP-LEAF-01",
        "a leaf in cluster 1 of 1",
        used,
        r"Map leaves use more clusters than its visibility has",
    )


def model_cases() -> Iterator[Case]:
    for n in (2, 64, 65, 200, 201):
        b = bsp.minimal()
        grow_models(b, n)
        yield loads(f"bsp.cm.models_{n}", "BSP-MOD-01", f"{n} models, all the world's", b)
    none = bsp.minimal()
    none.models = []
    yield refuses("bsp.cm.models_none", "BSP-MOD-01", "no models", none, r"Map with no models", was="drop")
    chain = bsp.minimal()
    bsp.node_chain(chain, 3)
    nodes = len(chain.nodes)
    for label, head in (("node_0", 0), ("last_node", nodes - 1)):
        m = bsp.minimal()
        bsp.node_chain(m, 3)
        m.models[0].headnode = head
        yield loads(f"bsp.cm.model_headnode_{label}", "BSP-MOD-02", f"a model whose head is node {head} of {nodes}", m)
    for label, head in (("count", nodes), ("int_max", INT_MAX)):
        m = bsp.minimal()
        bsp.node_chain(m, 3)
        m.models[0].headnode = head
        yield refuses(
            f"bsp.cm.model_headnode_{label}",
            "BSP-MOD-02",
            f"a model whose head node is {head} of {nodes}",
            m,
            r"Map model 0 has a bad headnode",
        )


def cases() -> Iterator[Case]:
    for part in (
        limit_cases,
        brush_cases,
        side_cases,
        area_cases,
        contents_cases,
        leaf_cases,
        leaf_brush_cases,
        node_cases,
        visibility_cases,
        model_cases,
        qbsp_cases,
    ):
        yield from part()
