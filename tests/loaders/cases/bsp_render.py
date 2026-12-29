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
"""bsp_render.py: every lump of a map in the renderer's map loader:
vertexes, edges, surfedges, lighting, planes, texinfo, faces (edges, plane, extents, styles, light offsets), leaf
faces, visibility, leafs, nodes, models, the BSPX light grid and fine lightmaps, each at the boundaries of its values.
The collision loader is not run on these maps (tests/README.md, "The loader tests")."""

import dataclasses
import math
import struct
from collections.abc import Callable, Iterator, Mapping

from gen import bsp as gen_bsp
from gen import bspxlight
from gen import formats as gen_formats
from loaders.cases import Case, Drop, Ok
from loaders.cases.bsp_header import base, overlay_for
from loaders.formats import bsp, bspx

NAME = r"maps/c\d+\.bsp"  # the renderer's messages name the file
INT_MAX, INT_MIN = 0x7FFFFFFF, -0x80000000


def loads(
    name: str,
    part: str,
    doc: str,
    b: bsp.Bsp,
    *,
    was: str = "accept",
    cvars: Mapping[str, str] | None = None,
) -> Case:
    """a map the renderer takes, with the values the map says it has"""
    return Case(name, part, doc, b.build(), Ok(), was, bsp=b, cvars=cvars or {})


def refuses(
    name: str,
    part: str,
    doc: str,
    b: bsp.Bsp,
    msg: str,
    *,
    was: str,
    why: str = "",
    known: str = "",
) -> Case:
    """a map the renderer refuses with a message that matches msg"""
    return Case(name, part, doc, b.build(), Drop(msg), was, bsp=b, why=why, known=known)


def pad(b: bsp.Bsp, lump: int, count: int, item: bytes) -> None:
    """a lump of `count` records: its own, then copies of `item` (the lists keep the records the faces use)"""
    have = b.lump_bytes(lump)
    b.raw[lump] = have + item * (count - len(have) // len(item))


def seq(a: int, b: int) -> Iterator[int]:
    return iter(range(a, b))


# ---- vertexes, edges, surfedges (BSP-VERT-01, BSP-EDGE-01, BSP-EDGE-02, BSP-SE-01, BSP-SE-02) ----

ZERO_VERTEX = struct.pack("<3f", 0.0, 0.0, 0.0)


def vertex_cases() -> Iterator[Case]:
    one = base()
    one.vertexes = [bsp.Vertex([0.0, 0.0, 0.0])]
    one.edges = [bsp.Edge([0, 0]) for _ in one.edges]
    yield loads("bsp.vert.count_1", "BSP-VERT-01", "one vertex: every edge and the face use it", one)
    most = base()
    pad(most, bsp.LUMP_VERTEXES, bsp.MAX_MAP_VERTS, ZERO_VERTEX)
    yield loads("bsp.vert.count_max", "BSP-VERT-01", f"{bsp.MAX_MAP_VERTS} vertexes, the most", most)
    over = base()
    pad(over, bsp.LUMP_VERTEXES, bsp.MAX_MAP_VERTS + 1, ZERO_VERTEX)
    yield loads(
        "bsp.vert.count_over", "BSP-VERT-01", f"{bsp.MAX_MAP_VERTS + 1} vertexes, one more than Quake II's limit", over
    )


def edge_cases() -> Iterator[Case]:
    most = base()
    pad(most, bsp.LUMP_EDGES, bsp.MAX_MAP_EDGES, struct.pack("<2H", 0, 0))
    yield loads("bsp.edge.count_max", "BSP-EDGE-01", f"{bsp.MAX_MAP_EDGES} edges, the most", most)
    over = base()
    pad(over, bsp.LUMP_EDGES, bsp.MAX_MAP_EDGES + 1, struct.pack("<2H", 0, 0))
    yield loads(
        "bsp.edge.count_over", "BSP-EDGE-01", f"{bsp.MAX_MAP_EDGES + 1} edges, one more than Quake II's limit", over
    )
    none = base()
    none.edges, none.surfedges = [], [0]
    none.faces = none.faces[:0]
    none.leaffaces, none.leafs[1].numleaffaces, none.nodes[0].numfaces, none.models[0].numfaces = [], 0, 0, 0
    none.lighting = b""
    yield refuses(
        "bsp.edge.none",
        "BSP-EDGE-01",
        "no edges: the one surfedge is not an edge number",
        none,
        rf"bad edge number 0 in {NAME}",
        was="accept-unsafe",
    )
    # BSP-EDGE-02: the vertex numbers of an edge are below the vertex count
    last = base()
    last.edges[0] = bsp.Edge([len(last.vertexes) - 1, len(last.vertexes) - 1])
    yield loads("bsp.edge.vertex_last", "BSP-EDGE-02", "an edge between the last vertex and itself", last)
    full = base()
    full.vertexes += [bsp.Vertex([0.0, 0.0, 0.0]) for _ in range(bsp.MAX_MAP_VERTS - len(full.vertexes))]
    full.edges[0] = bsp.Edge([bsp.MAX_MAP_VERTS - 1, 0])
    yield loads("bsp.edge.vertex_65535", "BSP-EDGE-02", "an edge to vertex 65535 of 65536", full)
    for label, ends, doc in (
        ("first_is_count", lambda n: [n, 0], "an edge whose first vertex is the vertex count"),
        ("second_is_count", lambda n: [0, n], "an edge whose second vertex is the vertex count"),
        ("65535_of_few", lambda _n: [0xFFFF, 0], "an edge to vertex 65535 of 4"),
    ):
        b = base()
        b.edges[0] = bsp.Edge(ends(len(b.vertexes)))
        yield refuses(
            f"bsp.edge.vertex_{label}",
            "BSP-EDGE-02",
            doc,
            b,
            rf"bad vertex number in edge 0 of {NAME}",
            was="accept-unsafe",
        )


def surfedge_cases() -> Iterator[Case]:
    most = base()
    pad(most, bsp.LUMP_SURFEDGES, bsp.MAX_MAP_SURFEDGES - 1, struct.pack("<i", 1))
    yield loads("bsp.se.count_max", "BSP-SE-01", f"{bsp.MAX_MAP_SURFEDGES - 1} surfedges, the most", most)
    over = base()
    pad(over, bsp.LUMP_SURFEDGES, bsp.MAX_MAP_SURFEDGES, struct.pack("<i", 1))
    yield loads(
        "bsp.se.count_limit", "BSP-SE-01", f"{bsp.MAX_MAP_SURFEDGES} surfedges, Quake II's limit", over, was="drop"
    )
    none = bsp.bare()
    none.surfedges = []
    yield refuses(
        "bsp.se.none",
        "BSP-SE-01",
        "no surfedges",
        none,
        rf"bad surfedges count in {NAME}: 0",
        was="drop",
    )
    b = base()
    edges = len(b.edges)
    b.surfedges += [-(edges - 1), edges - 1, 0, 1, -1]
    yield loads("bsp.se.values_in_range", "BSP-SE-02", "surfedges from -(edges - 1) to edges - 1, and 0", b)
    for label, value in (
        ("count", edges),
        ("minus_count", -edges),
        ("int_min", INT_MIN),
        ("int_max", INT_MAX),
    ):
        b = base()
        b.surfedges.append(value)
        yield refuses(
            f"bsp.se.value_{label}",
            "BSP-SE-02",
            f"a surfedge of {value} with {edges} edges",
            b,
            rf"bad edge number {value} in {NAME}",
            was="accept-unsafe",
        )


# ---- lighting (BSP-LIT-01, BSP-LIT-02) ----


def lighting_cases() -> Iterator[Case]:
    one = base()
    one.faces[0].lightofs = -1
    one.lighting = b"\x80"
    yield loads("bsp.lit.size_1", "BSP-LIT-01", "one byte of lighting, no face has a lightmap in it", one)
    for label, size in (("limit", bsp.MAX_MAP_LIGHTING), ("four_limits", 4 * bsp.MAX_MAP_LIGHTING)):
        b = base()
        b.lighting = b"\x80" * size
        yield loads(f"bsp.lit.size_{label}", "BSP-LIT-01", f"{size} bytes of lighting (the face uses 3 of them)", b)
    over = base()
    over.lighting = b"\x80" * (4 * bsp.MAX_MAP_LIGHTING + 1)
    yield loads("bsp.lit.size_over", "BSP-LIT-01", "one byte more than four times Quake II's lighting limit", over)


def unlit_cases() -> Iterator[Case]:
    """a map without lighting: no face has samples, whatever its offset (BSP-LIT-02)"""
    for label, ofs in (("offset_0", 0), ("offset_positive", 5000), ("offset_minus_1", -1)):
        b = base()
        b.lighting = b""
        b.faces[0].lightofs = ofs
        yield loads(f"bsp.lit.unlit_{label}", "BSP-LIT-02", f"no lighting, a lit face with offset {ofs}", b)
    for flag, kind in ((bsp.SURF_SKY, "sky"), (bsp.SURF_WARP, "warp")):
        for label, ofs in (("offset_0", 0), ("offset_positive", 77), ("offset_minus_1", -1)):
            b = base()
            b.lighting = b""
            tex = bsp.add_texinfo(b, f"gen/{kind}", flags=flag)
            bsp.add_quad(b, 4, 4, texinfo=tex, lightofs=ofs)
            b.faces[0].lightofs = 0
            yield loads(
                f"bsp.lit.unlit_{kind}_{label}", "BSP-LIT-02", f"no lighting, a {kind} face with offset {ofs}", b
            )


# ---- planes (BSP-PLANE-01, BSP-PLANE-02) ----


def plane_cases() -> Iterator[Case]:
    one = base()
    one.planes = one.planes[:1]
    yield loads("bsp.plane.count_1", "BSP-PLANE-01", "one plane, the one the face and the node use", one)
    most = base()
    most.planes += [bsp.Plane([0.0, 0.0, 1.0], float(i), bsp.PLANE_Z) for i in range(bsp.MAX_MAP_PLANES - 2)]
    yield loads("bsp.plane.count_max", "BSP-PLANE-01", f"{bsp.MAX_MAP_PLANES} planes, the most", most)
    over = base()
    over.planes += [bsp.Plane([0.0, 0.0, 1.0], float(i), bsp.PLANE_Z) for i in range(bsp.MAX_MAP_PLANES - 1)]
    yield loads("bsp.plane.count_over", "BSP-PLANE-01", f"{bsp.MAX_MAP_PLANES + 1} planes", over)
    none = base()
    none.planes = []
    yield refuses(
        "bsp.plane.none",
        "BSP-PLANE-01",
        "no planes",
        none,
        rf"no planes in {NAME}",
        was="accept-unsafe",
    )
    nan, inf = float("nan"), float("inf")
    sets: dict[str, tuple[str, list[bsp.Plane]]] = {
        "axial": (
            "axial planes of each type, facing both ways",
            [bsp.Plane([float(a == i) * s for a in range(3)], 8.0 * s, i) for i in range(3) for s in (1.0, -1.0)],
        ),
        "nonaxial": (
            "planes that are not axial, of types 3 to 5",
            [
                bsp.Plane([0.6, 0.8, 0.0], 1.0, 3),
                bsp.Plane([-0.6, 0.0, -0.8], -2.5, 4),
                bsp.Plane([0.0, -0.6, 0.8], 0.0, 5),
            ],
        ),
        "odd_types": (
            "planes whose type is not one the engine uses",
            [bsp.Plane([0.0, 0.0, 1.0], 0.0, t) for t in (6, -1, INT_MAX, INT_MIN)],
        ),
        "nan_normal": ("a plane whose normal is not a number", [bsp.Plane([nan, 0.0, 1.0], 0.0, 3)]),
        "inf_normal": (
            "planes with an infinite normal",
            [bsp.Plane([inf, 0.0, 0.0], 0.0, 0), bsp.Plane([0.0, -inf, 0.0], 0.0, 1)],
        ),
        "odd_distance": (
            "planes whose distance is not a number, infinite or very large",
            [bsp.Plane([0.0, 0.0, 1.0], d, 2) for d in (nan, inf, -inf, 3.0e38, -0.0)],
        ),
    }
    for label, (doc, planes) in sets.items():
        b = base()
        b.planes += planes
        yield loads(f"bsp.plane.values_{label}", "BSP-PLANE-02", doc, b)


# ---- texinfo (BSP-TI-01 to BSP-TI-04) ----


def texinfo_count_cases() -> Iterator[Case]:
    yield loads("bsp.texinfo.count_none", "BSP-TI-01", "no texinfo and no face", bsp.bare())
    yield loads("bsp.texinfo.count_1", "BSP-TI-01", "one texinfo", base())
    most = base()
    for _ in range(bsp.MAX_MAP_TEXINFO - 1):
        bsp.add_texinfo(most)
    yield loads("bsp.texinfo.count_max", "BSP-TI-01", f"{bsp.MAX_MAP_TEXINFO} texinfo, the most", most)
    over = base()
    for _ in range(bsp.MAX_MAP_TEXINFO):
        bsp.add_texinfo(over)
    yield loads("bsp.texinfo.count_over", "BSP-TI-01", f"{bsp.MAX_MAP_TEXINFO + 1} texinfo", over)


def texinfo_flag_cases() -> Iterator[Case]:
    """each bit of the flags on its own, then all of them: the flags the renderer keeps, and the material they give"""
    for bit in range(32):
        value = 1 << bit
        b = base()
        bsp.add_texinfo(b, "gen/flags", flags=value - (1 << 32) if bit == 31 else value)  # noqa: PLR2004 (the sign bit)
        yield loads(f"bsp.texinfo.flag_{value:08x}", "BSP-TI-02", f"a texinfo with flag {value:#x}", b)
    for label, value in (("all", -1), ("none", 0)):
        b = base()
        bsp.add_texinfo(b, "gen/flags", flags=value)
        yield loads(f"bsp.texinfo.flags_{label}", "BSP-TI-02", f"a texinfo with flags {value:#x}", b)
    # faces on translucent and see-through textures, lit and not
    for label, flags in (("trans33", bsp.SURF_TRANS33), ("trans66", bsp.SURF_TRANS66), ("alpha", bsp.SURF_ALPHA)):
        for lit in (True, False):
            b = base()
            tex = bsp.add_texinfo(b, f"gen/{label}", flags=flags)
            bsp.add_quad(b, 3, 3, texinfo=tex)
            bsp.pack_lighting(b, [0, 1] if lit else [0])
            if not lit:
                b.faces[1].lightofs = -1
            kind = "lit" if lit else "unlit"
            yield loads(f"bsp.texinfo.face_{label}_{kind}", "BSP-TI-02", f"a {kind} face on a {label} texture", b)


def specular_cases() -> Iterator[Case]:
    """gl_test_specular's levels on textures named and flagged to be chosen or not"""
    for level in range(1, 6):
        b = base()
        for name, flags in (
            ("bricks/b_sr_v26", 0),
            ("wood/wd_st_m3x", 0),
            ("metals/plate", 0),
            ("gen/plain", 0),
            ("gen/metal", bsp.SURF_METAL),
            ("gen/metal_glass", bsp.SURF_METAL | bsp.SURF_TRANS33),
            ("metals/glass", bsp.SURF_ALPHA),
            ("metals/sky", bsp.SURF_SKY),
            ("gen/water", bsp.SURF_WARP),
        ):
            bsp.add_texinfo(b, name, flags=flags)
        yield loads(
            f"bsp.texinfo.specular_level_{level}",
            "BSP-TI-02",
            f"gl_test_specular {level} on textures by name and by flag",
            b,
            cvars={"gl_test_specular": str(level)},
        )


def chain_cases() -> Iterator[Case]:
    yield loads("bsp.chain.none", "BSP-TI-03", "texinfo that are not chained (-1)", base())
    for label, size in (("2", 2), ("3", 3), ("8", 8), ("9", 9), ("43", 43), ("80", 80)):
        b = base()
        first = len(b.texinfo)
        for i in range(size):
            bsp.add_texinfo(b, f"gen/frame{i}", chain=first + (i + 1) % size)
        yield loads(f"bsp.chain.loop_{label}", "BSP-TI-03", f"a closed loop of {size} texinfo", b)
    b = base()
    bsp.add_texinfo(b, "gen/self", chain=len(b.texinfo))
    yield loads("bsp.chain.loop_self", "BSP-TI-03", "a texinfo that is its own next", b)
    b = base()
    first = len(b.texinfo)
    for i in range(3):
        bsp.add_texinfo(b, f"gen/open{i}", chain=first + i + 1 if i < 2 else -1)  # noqa: PLR2004 (the last of three)
    yield loads("bsp.chain.open", "BSP-TI-03", "a chain of 3 that ends at -1", b)
    b = base()
    first = len(b.texinfo)
    bsp.add_texinfo(b, "gen/to0a", chain=first + 1)
    bsp.add_texinfo(b, "gen/to0b", chain=0)
    yield loads("bsp.chain.to_zero", "BSP-TI-03", "a chain that ends with a link to 0, which is not a link", b)
    for label, value in (("minus_2", -2), ("int_min", INT_MIN)):
        b = base()
        bsp.add_texinfo(b, "gen/negative", chain=value)
        yield loads(f"bsp.chain.negative_{label}", "BSP-TI-03", f"a next of {value}, which ends the chain", b)
    for label, extra in (("count", 0), ("count_plus_1", 1), ("int_max", None)):
        b = base()
        bsp.add_texinfo(b, "gen/far", chain=INT_MAX if extra is None else len(b.texinfo) + 1 + extra)
        value = b.texinfo[-1].nexttexinfo
        yield refuses(
            f"bsp.chain.index_{label}",
            "BSP-TI-03",
            f"a next of {value} with {len(b.texinfo)} texinfo",
            b,
            rf"bad texinfo chain number {value} in {NAME}",
            was="accept-unsafe",
        )
    b = base()
    first = len(b.texinfo)
    for target in (first + 1, first + 2, first + 1):  # 1 -> 2 -> 3 -> 2: never back to the start
        bsp.add_texinfo(b, "gen/rho", chain=target)
    yield refuses(
        "bsp.chain.rho",
        "BSP-TI-03",
        "a chain that runs into a loop that does not include its start",
        b,
        rf"texinfo chain {first} does not end in {NAME}",
        was="hang",
    )


def name_cases() -> Iterator[Case]:
    names = {
        "one_part": "floor",
        "two_parts": "gen/floor",
        "three_parts": "gen/deep/floor",
        "upper_case": "Gen/FLOOR",
        "backslash": "gen\\floor",
        "empty": "",
        "len_31": "g" * 31,
    }
    for label, name in names.items():
        b = base()
        bsp.add_texinfo(b, name)
        yield loads(f"bsp.texname.{label}", "BSP-TI-04", f"a texture named {name!r}", b)
    b = base()
    bsp.add_texinfo(b, "a" * 32)
    bsp.add_texinfo(b, "gen/other")
    yield loads("bsp.texname.len_32", "BSP-TI-04", "a 32-character name with no zero after it", b)


# ---- faces (BSP-FACE-01 to BSP-FACE-06) ----


def face_edge_cases() -> Iterator[Case]:
    for n in (3, 5, 16, 17, 64):
        b = base()
        bsp.add_ngon(b, n, lightofs=0)
        bsp.pack_lighting(b)
        yield loads(f"bsp.face.edges_{n}", "BSP-FACE-01", f"a face of {n} edges", b)
    last = base()
    first = len(last.surfedges) - 4
    last.faces[0].firstedge = first
    yield loads("bsp.face.edges_end_the_lump", "BSP-FACE-01", "a face whose edges end with the surfedges", last)
    surfedges = len(base().surfedges)
    # 1.21 gives a face of -1 edges a lightmap of hundreds of luxels: the fatal "Consecutive calls to LM_AllocBlock"
    for label, numedges, firstedge, doc, was in (
        ("negative", -1, 0, "a face of -1 edges", "fatal"),
        ("first_negative", 4, -1, "a face whose first edge is -1", "accept-unsafe"),
        ("one_past", 4, surfedges - 3, "a face whose edges end one past the surfedges", "accept-unsafe"),
        ("first_far", 4, INT_MAX, "a face whose first edge is INT_MAX", "accept-unsafe"),
    ):
        b = base()
        b.faces[0].numedges, b.faces[0].firstedge = numedges, firstedge
        yield refuses(
            f"bsp.face.edges_{label}",
            "BSP-FACE-01",
            doc,
            b,
            rf"bad edges of face 0 in {NAME}",
            was=was,
        )


def face_plane_cases() -> Iterator[Case]:
    for side in (0, 1, 2, -1, 32767, -32768):
        b = base()
        b.faces[0].side = side
        yield loads(
            f"bsp.face.side_{'minus' if side < 0 else ''}{abs(side)}", "BSP-FACE-02", f"a face of side {side}", b
        )
    last = base()
    last.faces[0].planenum = len(last.planes) - 1
    yield loads("bsp.face.plane_last", "BSP-FACE-02", "a face on the last plane", last)
    for label, edit in (("count", lambda n: n), ("65535", lambda _n: 0xFFFF)):
        b = base()
        b.faces[0].planenum = edit(len(b.planes))
        yield refuses(
            f"bsp.face.plane_{label}",
            "BSP-FACE-02",
            f"a face on plane {b.faces[0].planenum} of {len(b.planes)}",
            b,
            rf"bad plane number {b.faces[0].planenum} of face 0 in {NAME}",
            was="accept-unsafe",
        )
    two = base()
    bsp.add_texinfo(two, "gen/second")
    two.faces[0].texinfo = 1
    yield loads("bsp.face.texinfo_last", "BSP-FACE-02", "a face on the last of two texinfo", two)
    for label, value in (("count", 1), ("minus_1", -1), ("32767", 32767)):
        b = base()
        b.faces[0].texinfo = value
        yield refuses(
            f"bsp.face.texinfo_{label}",
            "BSP-FACE-02",
            f"a face on texinfo {value} of 1",
            b,
            "bad texinfo number",
            was="drop",
        )


def lit_quad_map(s: int, t: int) -> bsp.Bsp:
    """base() with one more face of s by t luxels, and the lighting for both"""
    b = base()
    bsp.add_quad(b, s, t, lightofs=0)
    bsp.pack_lighting(b)
    return b


def extent_cases() -> Iterator[Case]:
    # the original game's page: a lightmap is at most BLOCK_WIDTH - 1 luxels wide and BLOCK_HEIGHT high, and at most
    # MAX_LIGHTMAP_LUXELS in all, which is what its light map builder holds
    wide, tall, most = bsp.BLOCK_WIDTH - 1, bsp.BLOCK_HEIGHT, bsp.MAX_LIGHTMAP_LUXELS
    for s, t, label in (
        (1, 1, "1x1"),
        (wide, 1, "widest"),
        (wide, most // wide, "widest_and_tallest_that_fits"),
        (1, tall, "tallest"),
        (most // tall, tall, "tallest_and_widest_that_fits"),
        (most // 17, 17, "all_luxels_wide"),
        (17, most // 17, "all_luxels_tall"),
    ):
        yield loads(f"bsp.extents.fits_{label}", "BSP-FACE-03", f"a lightmap of {s} by {t} luxels", lit_quad_map(s, t))
    # The renderer has no limit of its own on a lightmap (its pages and light block are sized from the map): these
    # are the lightmaps 1.21 refuses, with the fatal "Consecutive calls to LM_AllocBlock" or "Bad s_blocklights size"
    for s, t, label, was in (
        (wide + 1, 1, "too_wide", "fatal"),
        (1, tall + 1, "too_tall", "fatal"),
        (wide + 1, tall + 1, "too_big", "fatal"),
        (wide, tall, "over_luxels_page_fit", "drop"),
        (wide, most // wide + 1, "over_luxels_widest_one_row_more", "drop"),
        (most // tall + 1, tall, "over_luxels_tallest_one_column_more", "drop"),
        (most // 17 + 1, 17, "over_luxels_one_luxel_more", "drop"),
    ):
        yield loads(
            f"bsp.extents.{label}",
            "BSP-FACE-03",
            f"a lightmap of {s} by {t} = {s * t} luxels: more than the original game's page or light block holds",
            lit_quad_map(s, t),
            was=was,
        )
    # large faces, lit and with no lighting offset: the pages grow to a power of two that holds them
    for s, t, label in (
        (300, 300, "300x300"),
        (2047, 2, "2047x2"),
        (2, 2048, "2x2048"),
        (bsp.MAX_DRIVER_TEXTURE - 1, 1, "widest_the_driver_takes"),
        (1, bsp.MAX_DRIVER_TEXTURE, "tallest_the_driver_takes"),
    ):
        doc = f"a lit lightmap of {s} by {t} luxels"
        yield loads(f"bsp.extents.large_{label}", "BSP-FACE-03", doc, lit_quad_map(s, t), was="fatal")
    unlit = base()
    bsp.add_quad(unlit, 300, 300, lightofs=-1)
    doc = "a lightmap of 300 by 300 luxels with no lighting offset"
    yield loads("bsp.extents.large_unlit_300x300", "BSP-FACE-03", doc, unlit, was="fatal")
    # the lighting a large lightmap needs ends at the lighting lump's end, or one byte past it
    short = lit_quad_map(300, 300)
    short.lighting = short.lighting[:-1]
    yield refuses(
        "bsp.extents.large_lighting_one_byte_short",
        "BSP-FACE-03",
        "a lit lightmap of 300 by 300 luxels whose last sample is not in the lighting",
        short,
        rf"bad lighting offset \d+ of face 1 in {NAME}",
        was="fatal",
    )
    # a translucent face of that size is given its neutral lightmap in the lighting lump
    trans = base()
    tex = bsp.add_texinfo(trans, "gen/glass", flags=bsp.SURF_TRANS33)
    bsp.add_quad(trans, 300, 300, texinfo=tex, lightofs=0)
    bsp.pack_lighting(trans)
    doc = "a translucent lightmap of 300 by 300 luxels"
    yield loads("bsp.extents.large_translucent_300x300", "BSP-FACE-03", doc, trans, was="fatal")
    # a lightmap larger than the video driver's textures is refused before anything is uploaded
    most = bsp.MAX_DRIVER_TEXTURE
    for s, t, label in ((most, 1, "too_wide_for_driver"), (1, most + 1, "too_tall_for_driver")):
        yield refuses(
            f"bsp.extents.{label}",
            "BSP-FACE-03",
            f"a lightmap of {s} by {t} luxels: more than the video driver's textures hold",
            lit_quad_map(s, t),
            rf"the lightmap of face 1 in {NAME} is {s} by {t} luxels, "
            rf"more than the video driver's textures hold \({most}\)",
            was="fatal",
        )
    # after a map with large pages the next map has the smallest again
    yield loads(
        "bsp.extents.large_then_base", "BSP-FACE-03", "a map after one with 300 by 300 luxels", base(), was="accept"
    )


def extent_shape_cases() -> Iterator[Case]:
    # a face without edges, or without a number for a coordinate: no extents
    bad_extents = rf"Bad surface extents of face 1 in {NAME}"
    nan, inf = float("nan"), float("inf")

    def no_edges(b: bsp.Bsp) -> None:
        b.faces[1].numedges = 0

    def axes(s: list[float], t: list[float]) -> Callable[[bsp.Bsp], None]:
        def edit(b: bsp.Bsp) -> None:
            b.texinfo[0].vecs = [s, t]

        return edit

    def points(value: float, count: int) -> Callable[[bsp.Bsp], None]:
        def edit(b: bsp.Bsp) -> None:
            for v in b.vertexes[-count:]:
                v.point = [value, 0.0, 0.0]

        return edit

    shapes: dict[str, Callable[[bsp.Bsp], None]] = {
        "no_edges": no_edges,
        "nan_axis_s": axes([nan, 0.0, 0.0, 0.0], [0.0, -1.0, 0.0, 0.0]),
        "nan_axis_t": axes([1.0, 0.0, 0.0, 0.0], [0.0, nan, 0.0, 0.0]),
        "nan_offset": axes([1.0, 0.0, 0.0, nan], [0.0, -1.0, 0.0, 0.0]),
        "nan_all_vertices": points(nan, 4),
        "inf_vertex": points(inf, 1),
        "huge_vertex": points(-3.0e9, 1),
    }
    # In 1.21 a coordinate that is not a number takes the place of the lowest value of its axis and never of the
    # highest, and a conversion of one, or of an infinite one, to int gives INT_MIN (undefined in C). Each shape but an
    # infinite vertex leaves a lightmap of hundreds of luxels, with or without a lightmap offset, which no page takes:
    # the fatal "Consecutive calls to LM_AllocBlock". An infinite vertex leaves a lightmap of 1 by 1 luxels.
    for label, edit in shapes.items():
        was = "accept" if label == "inf_vertex" else "fatal"
        why = "1.21's lightmap of 1 by 1 luxels comes from an undefined conversion" if was == "accept" else ""
        # the face is the second: the first, on texinfo 0 too, would show a changed axis; so it gets texinfo 1
        b = base()
        bsp.add_texinfo(b, "gen/fine")
        b.faces[0].texinfo = 1
        bsp.add_quad(b, 3, 3, lightofs=0)
        bsp.pack_lighting(b)
        edit(b)
        b.faces[0].lightofs = -1  # keep the first face out of it
        yield refuses(
            f"bsp.extents.lit_{label}",
            "BSP-FACE-03",
            f"a lit face with {label.replace('_', ' ')}",
            b,
            bad_extents,
            was=was,
            why=why,
        )
        # with no lightmap offset the face has no samples, but it still gets a place on a lightmap page
        u = base()
        bsp.add_texinfo(u, "gen/fine")
        u.faces[0].texinfo = 1
        bsp.add_quad(u, 3, 3, lightofs=-1)
        edit(u)
        u.faces[0].lightofs = -1
        yield refuses(
            f"bsp.extents.unlit_{label}",
            "BSP-FACE-03",
            f"a face with no lightmap offset and {label.replace('_', ' ')}",
            u,
            bad_extents,
            was=was,
            why=why,
        )
    # a lightmap wider than 1.21's page with no height has no extents and is refused; one with a height loads (in 1.21
    # neither has a place on a page: the axis that is not a number gives hundreds of luxels)
    wide = bsp.BLOCK_WIDTH + 32
    for label, t_axis in (
        ("no_height", [0.0, nan, 0.0, 0.0]),
        ("tall_enough", [0.0, -1.0, 0.0, 0.0]),
    ):
        b = base()
        tex = bsp.add_texinfo(b, "gen/wide", vecs=[[wide / 64.0 * 16.0, 0.0, 0.0, 0.0], t_axis])
        bsp.add_polygon(
            b, [[0.0, 0.0, 0.0], [0.0, 64.0, 0.0], [64.0, 64.0, 0.0], [64.0, 0.0, 0.0]], texinfo=tex, lightofs=-1
        )
        if label == "no_height":
            yield refuses(
                f"bsp.extents.unlit_wide_{label}",
                "BSP-FACE-03",
                f"a face with no lightmap offset and a lightmap {wide + 1} luxels wide ({label.replace('_', ' ')})",
                b,
                bad_extents,
                was="fatal",
            )
        else:
            yield loads(
                f"bsp.extents.unlit_wide_{label}",
                "BSP-FACE-03",
                f"a face with no lightmap offset and a lightmap {wide + 1} luxels wide ({label.replace('_', ' ')})",
                b,
                was="fatal",
            )
    # one coordinate that is not a number among finite ones: no extents, so the lit face is refused
    skip = lit_quad_map(3, 3)
    skip.vertexes[-1].point = [nan, 0.0, 0.0]
    yield refuses(
        "bsp.extents.nan_vertex_refused",
        "BSP-FACE-03",
        "a lit face with one vertex that is NaN among finite ones",
        skip,
        bad_extents,
        was="fatal",
    )
    # every S coordinate below -100,000 texels: the extents are those of the face's size
    low = base()
    tex = bsp.add_texinfo(low, "gen/fine", vecs=[[1.0, 0.0, 0.0, -200000.0], [0.0, -1.0, 0.0, 0.0]])
    bsp.add_quad(low, 3, 3, texinfo=tex, lightofs=0)
    bsp.pack_lighting(low)
    yield loads("bsp.extents.below_100000", "BSP-FACE-03", "a lit face of 3 by 3 luxels with S below -100,000", low)


def extent_exempt_cases() -> Iterator[Case]:
    # a sky or warp face has no lightmap, whatever its size
    for flag, kind in ((bsp.SURF_SKY, "sky"), (bsp.SURF_WARP, "warp")):
        b = base()
        tex = bsp.add_texinfo(b, f"gen/{kind}", flags=flag)
        bsp.add_quad(b, 300, 300, texinfo=tex, lightofs=0)
        yield loads(f"bsp.extents.{kind}_large", "BSP-FACE-03", f"a {kind} face of 300 by 300 luxels", b)
        b = base()
        tex = bsp.add_texinfo(b, f"gen/{kind}", flags=flag)
        bsp.add_quad(b, 3, 3, texinfo=tex, lightofs=0)
        b.faces[1].numedges = 0
        yield loads(f"bsp.extents.{kind}_no_edges", "BSP-FACE-03", f"a {kind} face without edges", b)
    # a sky face without edges on a picture with alpha: the fence fit has no vertex to read
    # (a face with a lightmap and no edges is refused for its extents: no_edges)
    b = base()
    tex = bsp.add_texinfo(b, "gen/fence", flags=bsp.SURF_SKY | bsp.SURF_ALPHA)
    bsp.add_quad(b, 3, 3, texinfo=tex, lightofs=0)
    b.faces[1].numedges = 0
    case = loads("bsp.extents.sky_alpha_no_edges", "BSP-FACE-03", "a sky face without edges on a picture with alpha", b)
    fence = gen_formats.tga(4, 4, [(255, 255, 255, 128)] * 16)
    yield dataclasses.replace(case, files={"textures/gen/fence.tga": fence})


def style_cases() -> Iterator[Case]:
    none = bsp.STYLE_NONE
    sets = {
        "one": [0, none, none, none],
        "two": [0, 1, none, none],
        "three": [0, 1, 2, none],
        "four": [0, 1, 2, 3],
        "zero_not_first": [5, 0, none, none],
        "no_zero": [3, none, none, none],
        "ends_early": [0, none, 7, 9],
        "animated": [1, 31, none, none],
        "switchable": [32, 62, none, none],
        "high": [63, 254, none, none],
        "highest": [254, 254, 254, 254],
    }
    for label, styles in sets.items():
        b = base()
        bsp.add_quad(b, 3, 2, styles=styles, lightofs=0)
        bsp.pack_lighting(b)
        yield loads(f"bsp.styles.{label}", "BSP-FACE-04", f"a face with styles {styles}", b)
    b = base()
    bsp.add_quad(b, 3, 2, styles=[none] * 4, lightofs=-1)
    yield loads("bsp.styles.none", "BSP-FACE-04", "a face with no style and no light", b)


def light_offset_cases() -> Iterator[Case]:
    """one face of 3 by 2 luxels with four styles, in a lighting lump of the size of its lightmaps"""

    def one(styles: int, ofs: int, *, lighting: int | None = None) -> bsp.Bsp:
        b = bsp.bare()
        bsp.add_texinfo(b)
        b.faces = []
        b.leaffaces, b.leafs[1].numleaffaces, b.nodes[0].numfaces, b.models[0].numfaces = [0], 1, 1, 1
        face = bsp.add_quad(b, 3, 2, styles=[0, 1, 2, 3][:styles] + [bsp.STYLE_NONE] * (4 - styles), lightofs=0)
        need = b.face_lightmap_bytes(face)
        b.lighting = b"\x80" * (need if lighting is None else lighting)
        b.faces[face].lightofs = ofs
        return b

    need = one(4, 0).count(bsp.LUMP_LIGHTING)
    spare = 5
    for label, ofs in (("minus_1", -1), ("zero", 0)):
        yield loads(
            f"bsp.lightofs.{label}", "BSP-FACE-05", f"light offset {ofs} with room for the four styles", one(4, ofs)
        )
    b = one(4, spare, lighting=need + spare)
    yield loads("bsp.lightofs.last_that_fits", "BSP-FACE-05", f"the last offset ({spare}) that fits four styles", b)
    yield refuses(
        "bsp.lightofs.one_past",
        "BSP-FACE-05",
        "one more than the last offset that fits four styles",
        one(4, spare + 1, lighting=need + spare),
        rf"bad lighting offset {spare + 1} of face 0 in {NAME}",
        was="accept-unsafe",
    )
    for label, ofs in (("minus_2", -2), ("int_min", INT_MIN), ("int_max", INT_MAX)):
        yield refuses(
            f"bsp.lightofs.{label}",
            "BSP-FACE-05",
            f"light offset {ofs}",
            one(4, ofs),
            rf"bad lighting offset {ofs} of face 0 in {NAME}",
            was="accept-unsafe",
        )
    per_style = need // 4
    yield loads(
        "bsp.lightofs.one_style_fits",
        "BSP-FACE-05",
        "a face of one style at the offset that leaves room for one style",
        one(1, 0, lighting=per_style),
    )
    yield refuses(
        "bsp.lightofs.four_styles_do_not",
        "BSP-FACE-05",
        "a face of four styles at the offset that leaves room for one style",
        one(4, 0, lighting=per_style),
        rf"bad lighting offset 0 of face 0 in {NAME}",
        was="accept-unsafe",
    )
    shared = base()
    bsp.add_quad(shared, 1, 1, lightofs=0)
    shared.faces[0].lightofs = 0
    yield loads("bsp.lightofs.shared", "BSP-FACE-05", "two faces with the same light offset", shared)


def unlit_face_offset_cases() -> Iterator[Case]:
    """a sky or warp face has samples when its offset is inside the lighting (or at its end), and none otherwise"""
    for flag, kind in ((bsp.SURF_SKY, "sky"), (bsp.SURF_WARP, "warp")):
        probe = base()
        size = len(probe.lighting)
        for label, ofs in (
            ("minus_1", -1),
            ("minus_2", -2),
            ("zero", 0),
            ("inside", size - 1),
            ("at_the_end", size),
            ("past_the_end", size + 1),
            ("int_max", INT_MAX),
            ("int_min", INT_MIN),
        ):
            b = base()
            tex = bsp.add_texinfo(b, f"gen/{kind}", flags=flag)
            face = bsp.add_quad(b, 4, 4, texinfo=tex, lightofs=ofs)
            yield loads(
                f"bsp.lightofs.{kind}_{label}",
                "BSP-FACE-06",
                f"a {kind} face with light offset {ofs} in {size} bytes of lighting (face {face})",
                b,
            )


# ---- leaf faces, visibility, leafs (BSP-LF-01, BSP-VIS-01, BSP-LEAF-01 to -03) ----


def leaf_face_cases() -> Iterator[Case]:
    none = base()
    none.leaffaces, none.leafs[1].numleaffaces = [], 0
    yield loads("bsp.leafface.count_none", "BSP-LF-01", "no leaf faces", none)
    most = base()
    most.leaffaces = [0] * bsp.MAX_MAP_LEAFFACES
    yield loads("bsp.leafface.count_max", "BSP-LF-01", f"{bsp.MAX_MAP_LEAFFACES} leaf faces", most)
    over = base()
    over.leaffaces = [0] * (bsp.MAX_MAP_LEAFFACES + 1)
    yield loads("bsp.leafface.count_over", "BSP-LF-01", f"{bsp.MAX_MAP_LEAFFACES + 1} leaf faces", over)
    last = base()
    bsp.add_quad(last, 2, 2, lightofs=0)
    bsp.pack_lighting(last)
    last.leaffaces = [len(last.faces) - 1]
    yield loads("bsp.leafface.index_last", "BSP-LF-01", "a leaf face that is the last face", last)
    for label, index in (("count", 1), ("32768", 32768), ("65535", 0xFFFF)):
        b = base()
        b.leaffaces = [index]
        yield refuses(
            f"bsp.leafface.index_{label}",
            "BSP-LF-01",
            f"a leaf face {index} of 1 face",
            b,
            "bad surface number",
            was="drop",
        )


def leaf_range_cases() -> Iterator[Case]:
    for label, first, num, ok in (
        ("fills_the_lump", 2, 1, True),
        ("empty_at_the_end", 3, 0, True),
        ("one_past", 2, 2, False),
        ("past_far", 0xFFFF, 1, False),
    ):
        b = base()
        b.leaffaces = [0, 0, 0]
        b.leafs[1].firstleafface, b.leafs[1].numleaffaces = first, num
        doc = f"a leaf of faces {first} to {first + num} of 3"
        if ok:
            yield loads(f"bsp.leaf.faces_{label}", "BSP-LEAF-03", doc, b)
        else:
            yield refuses(
                f"bsp.leaf.faces_{label}",
                "BSP-LEAF-03",
                doc,
                b,
                rf"bad firstleafface number {first} \({num} faces\) in {NAME}",
                was="accept-unsafe",
            )


def visibility_cases() -> Iterator[Case]:
    empty = base()
    empty.visibility = b""
    yield loads("bsp.vis.empty", "BSP-VIS-01", "no visibility", empty)
    zero = base()
    zero.visibility = bsp.visibility(0, data=b"")
    yield loads("bsp.vis.no_clusters", "BSP-VIS-01", "a visibility lump of 4 bytes and no clusters", zero)
    for n in (1, 3, 100):
        b = base()
        b.visibility = bsp.visibility(n)
        yield loads(f"bsp.vis.clusters_{n}", "BSP-VIS-01", f"{n} clusters with their rows after the table", b)
    most = base()
    most.visibility = bsp.visibility(bsp.MAX_MAP_LEAFS)
    yield loads("bsp.vis.clusters_max", "BSP-VIS-01", f"{bsp.MAX_MAP_LEAFS} clusters", most)
    full = base()
    table = 4 + 8
    full.visibility = bsp.visibility(1, data=b"\xff" * (bsp.MAX_MAP_VISIBILITY - table))
    yield loads("bsp.vis.size_limit", "BSP-VIS-01", f"{bsp.MAX_MAP_VISIBILITY} bytes of visibility", full)
    big = base()
    big.visibility = bsp.visibility(1, data=b"\xff" * (bsp.MAX_MAP_VISIBILITY - table + 1))
    yield loads("bsp.vis.size_over", "BSP-VIS-01", f"{bsp.MAX_MAP_VISIBILITY + 1} bytes of visibility", big)
    over = base()
    over.visibility = bsp.visibility(bsp.MAX_MAP_LEAFS + 1)
    yield loads("bsp.vis.count_over_max", "BSP-VIS-01", f"{bsp.MAX_MAP_LEAFS + 1} clusters", over)
    for n in (1, 2, 3):
        b = base()
        b.visibility = b"\0" * n
        yield refuses(
            f"bsp.vis.bytes_{n}",
            "BSP-VIS-01",
            f"a visibility lump of {n} bytes: less than the count",
            b,
            rf"funny visibility lump in {NAME}",
            was="accept-unsafe",
        )
    size = len(bsp.visibility(2, data=b"\xff"))
    for label, count, raw in (
        ("negative", -1, struct.pack("<i", -1) + b"\xff" * 8),
        ("more_than_fit", 2, struct.pack("<i", 2) + struct.pack("<2i", 12, 12) + b"\xff"),
    ):
        b = base()
        b.visibility = raw
        yield refuses(
            f"bsp.vis.count_{label}",
            "BSP-VIS-01",
            f"a cluster count of {count} in a lump of {len(raw)} bytes",
            b,
            rf"bad cluster count {count} in {NAME}",
            was="accept-unsafe",
        )
    ok = base()
    ok.visibility = bsp.visibility(2, offsets=[(size - 1, size - 1), (0, size - 1)])
    yield loads("bsp.vis.offset_last_byte", "BSP-VIS-01", "offsets of 0 and of the last byte of the lump", ok)
    for label, value in (("size", size), ("minus_1", -1), ("int_max", INT_MAX), ("int_min", INT_MIN)):
        for which in (0, 1):
            pair = (value, 0) if which == 0 else (0, value)
            b = base()
            b.visibility = bsp.visibility(2, offsets=[pair, (0, 0)])
            yield refuses(
                f"bsp.vis.offset_{label}_{'pvs' if which == 0 else 'phs'}",
                "BSP-VIS-01",
                f"a cluster's {'first' if which == 0 else 'second'} offset of {value} in a lump of {size} bytes",
                b,
                rf"bad visibility offset {value} in {NAME}",
                was="accept-unsafe",
            )


def leaf_cluster_cases() -> Iterator[Case]:
    for label, cluster in (("minus_1", -1), ("first", 0), ("last", 2)):
        b = base()
        b.visibility = bsp.visibility(3)
        b.leafs[1].cluster = cluster
        yield loads(f"bsp.leaf.cluster_{label}", "BSP-LEAF-01", f"a leaf in cluster {cluster} of 3", b)
    for cluster in (0, 100, 32767):
        b = base()
        b.visibility = b""
        b.leafs[1].cluster = cluster
        yield loads(
            f"bsp.leaf.cluster_{cluster}_without_visibility", "BSP-LEAF-01", f"cluster {cluster}, no visibility", b
        )
    for label, cluster in (("count", 3), ("32767", 32767), ("minus_2", -2), ("int16_min", -32768)):
        b = base()
        b.visibility = bsp.visibility(3)
        b.leafs[1].cluster = cluster
        yield refuses(
            f"bsp.leaf.cluster_{label}",
            "BSP-LEAF-01",
            f"a leaf in cluster {cluster}, with 3 clusters",
            b,
            rf"bad cluster number {cluster} in {NAME}",
            was="accept-unsafe",
        )
    nov = base()
    nov.visibility = b""
    nov.leafs[1].cluster = -2
    yield refuses(
        "bsp.leaf.cluster_minus_2_without_visibility",
        "BSP-LEAF-01",
        "cluster -2, no visibility",
        nov,
        rf"bad cluster number -2 in {NAME}",
        was="accept-unsafe",
    )


def leaf_area_cases() -> Iterator[Case]:
    """a leaf's area is one of the map's areas (below the areas lump's count), as the collision loader has it"""
    for area in (0, 1, bsp.MAX_MAP_AREAS - 1, bsp.MAX_MAP_AREAS + 44):
        b = base()
        b.areas = [bsp.Area(0, 0)] * (area + 1)
        b.leafs[1].area = area
        yield loads(f"bsp.leaf.area_{area}", "BSP-LEAF-02", f"a leaf in area {area} of {area + 1}", b)
    for label, area, was in (
        ("count", 1, "accept"),
        ("max", bsp.MAX_MAP_AREAS, "accept-unsafe"),
        ("32767", 32767, "accept-unsafe"),
        ("minus_1", -1, "accept-unsafe"),
        ("int16_min", -32768, "accept-unsafe"),
    ):
        b = base()
        b.leafs[1].area = area
        yield refuses(
            f"bsp.leaf.area_{label}",
            "BSP-LEAF-02",
            f"a leaf in area {area} of 1",
            b,
            rf"bad area number {area} of leaf 1 in {NAME}",
            was=was,
            why="an area the map does not have, which the collision loader refuses too" if was == "accept" else "",
        )


# ---- nodes and models (BSP-NODE-01 to -03, BSP-MOD-01, BSP-MOD-02) ----


def node_plane_cases() -> Iterator[Case]:
    last = base()
    last.nodes[0].planenum = len(last.planes) - 1
    yield loads("bsp.node.plane_last", "BSP-NODE-01", "a node on the last plane", last)
    for label, value in (
        ("count", 2),
        ("minus_1", -1),
        ("minus_64350", -64350),
        ("int_max", INT_MAX),
        ("int_min", INT_MIN),
    ):
        b = base()
        b.nodes[0].planenum = value
        yield refuses(
            f"bsp.node.plane_{label}",
            "BSP-NODE-01",
            f"a node on plane {value} of 2",
            b,
            rf"bad plane number {value} of node 0 in {NAME}",
            was="accept-unsafe",
        )


def node_tree_cases() -> Iterator[Case]:
    for n in (2, 5, 64):
        b = base()
        bsp.node_chain(b, n)
        yield loads(f"bsp.node.chain_{n}", "BSP-NODE-02", f"{n} nodes in a line, each with a leaf", b)
    deep = base()
    bsp.node_chain(deep, bsp.MAX_NODE_DEPTH + 1)
    yield loads(
        "bsp.node.depth_limit",
        "BSP-NODE-02",
        f"a node with {bsp.MAX_NODE_DEPTH} ancestors",
        deep,
    )
    deeper = base()
    bsp.node_chain(deeper, bsp.MAX_NODE_DEPTH + 2)
    yield loads(
        "bsp.node.depth_over",
        "BSP-NODE-02",
        f"a node with {bsp.MAX_NODE_DEPTH + 1} ancestors: the tree's depth has no limit",
        deeper,
        was="accept-unsafe",
    )
    shapes = {
        "child_is_count": ("a node child that is the node count", [[1, -1]], rf"bad child 1 of node 0 in {NAME}"),
        "child_far": ("a node child of 40000", [[40000, -1]], rf"bad child 40000 of node 0 in {NAME}"),
        "leaf_is_count": ("a leaf child that is the leaf count", [[-3, -1]], rf"bad leaf 2 of node 0 in {NAME}"),
        "leaf_far": ("a leaf child of -40001", [[-40001, -1]], rf"bad leaf 40000 of node 0 in {NAME}"),
        "leaf_int_min": ("a leaf child of INT_MIN", [[INT_MIN, -1]], rf"bad leaf {INT_MAX} of node 0 in {NAME}"),
        "two_parents": (
            "a node that is the child of two nodes",
            [[1, 1], [-1, -2]],
            rf"bad child 1 of node 0 in {NAME}",
        ),
        "cycle": (
            "two nodes that are each other's child, below no root",
            [[-1, -2], [2, -1], [1, -1]],
            rf"the nodes of {NAME} are not a tree",
        ),
        "root_cycle": (
            "the root and a node that are each other's child",
            [[1, -1], [0, -1]],
            rf"the nodes of {NAME} are not a tree",
        ),
        "root_as_child": (
            "the root as the child of a node that is not below it",
            [[-1, -2], [0, -1]],
            rf"the root node of {NAME} has a parent",
        ),
        "self_child": ("a node that is its own child", [[0, -1]], rf"the nodes of {NAME} are not a tree"),
    }
    for label, (doc, children, msg) in shapes.items():
        b = base()
        b.nodes = [bsp.Node(0, c, [0, 0, 0], [64, 64, 0], 0, 1 if i == 0 else 0) for i, c in enumerate(children)]
        yield refuses(f"bsp.node.{label}", "BSP-NODE-02", doc, b, msg, was="accept-unsafe")


def tree_depth(b: bsp.Bsp) -> int:
    """the most nodes on a path from node 0 down to a leaf (a loop: deep trees are deeper than Python's stack)"""
    depth, pending = 0, [(0, 1)]
    while pending:
        node, d = pending.pop()
        depth = max(depth, d)
        pending += [(c, d + 1) for c in b.nodes[node].children if c >= 0]
    return depth


def walked(name: str, doc: str, b: bsp.Bsp) -> Case:
    """a map the renderer takes, with the depth of its tree; the parents its loader gives every node and leaf are the
    recursive walk's (the harness's oracle)"""
    return Case(
        name, "BSP-NODE-02", doc, b.build(), Ok({"nodedepth": str(tree_depth(b)), "parents": "ok"}), "accept", bsp=b
    )


def walk_cases() -> Iterator[Case]:
    """the walks of the node tree: a tree deep enough for their stack to matter, and a leaf that two nodes hold"""
    yield walked(
        "bsp.node.walk_chain_1500",
        "a room cut by 1500 planes in a chain: a tree 1506 nodes deep",
        bsp.parse(gen_bsp.deep_chain(1500)),
    )
    shared = base()
    shared.nodes = [
        bsp.Node(0, [1, -2], [0, 0, 0], [64, 64, 0], 0, 1),
        bsp.Node(0, [-2, -1], [0, 0, 0], [64, 64, 0], 0, 0),
    ]
    yield walked(
        "bsp.node.walk_shared_leaf", "a leaf that two nodes hold: its parent is the last in the walk's order", shared
    )


def node_face_cases() -> Iterator[Case]:
    for label, first, num, ok in (
        ("fill_the_faces", 1, 1, True),
        ("none_at_the_end", 2, 0, True),
        ("one_past", 1, 2, False),
        ("first_far", 0xFFFF, 1, False),
        ("num_far", 0, 0xFFFF, False),
    ):
        b = lit_quad_map(2, 2)
        b.nodes[0].firstface, b.nodes[0].numfaces = first, num
        doc = f"a node of faces {first} to {first + num} of 2"
        if ok:
            yield loads(f"bsp.node.faces_{label}", "BSP-NODE-03", doc, b)
        else:
            yield refuses(
                f"bsp.node.faces_{label}",
                "BSP-NODE-03",
                doc,
                b,
                rf"bad faces of node 0 in {NAME}",
                was="accept-unsafe",
            )


def ngon_points(n: int, radius: float = 64.0, at: tuple[float, float] = (0.0, 0.0)) -> list[list[float]]:
    return [
        [at[0] + radius * math.cos(2 * math.pi * i / n), at[1] + radius * math.sin(2 * math.pi * i / n), 0.0]
        for i in range(n)
    ]


def zigzag_points(n: int) -> list[list[float]]:
    """n vertexes (n even) on the plane z = 0, on alternate sides of the line x = 64 and climbing in y: every edge but
    the last crosses the line, which is where a warped face this wide is cut first"""
    return [[10.0 if i % 2 == 0 else 118.0, 8.0 * i, 0.0] for i in range(n)]


# a face of a community map: 20 vertexes whose distances to the line y = 384 its first cut is at zigzag (the x
# extent keeps it from being cut on x first)
GALLEON_POINTS = [
    [10.0 + 2 * i, 384.0 + d, 0.0]
    for i, d in enumerate((-16, 6, -16, -16, 6, 8, 8, -14, 8, 8, -14, 8, 8, -14, 8, 8, -14, -16, -16, 6))
]
# 16 vertexes on alternate sides of x = 64, at heights that make the halves of the cut on x zigzag about y = 64
TWO_AXES_POINTS = [
    [10.0 if i % 2 == 0 else 118.0, y, 0.0]
    for i, y in enumerate((10, 90, 10, 10, 10, 10, 118, 10, 90, 40, 90, 10, 40, 90, 90, 10))
]


def huge_warp_map(faces: int) -> bsp.Bsp:
    """base() with a warped square 32000 units across, which GL_SubdivideSurface cuts into 250,000 pieces of 64 units,
    held by `faces` faces"""
    b = base()
    tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
    face = bsp.add_polygon(
        b,
        [[-16000.0, -16000.0, 0.0], [-16000.0, 16000.0, 0.0], [16000.0, 16000.0, 0.0], [16000.0, -16000.0, 0.0]],
        texinfo=tex,
    )
    b.faces += [b.faces[face]] * (faces - 1)
    return b


def warp_cases() -> Iterator[Case]:
    """a warped face is cut into pieces of 64 units: how many edges it may have (BSP-WARP-01), where its vertexes may be
    (BSP-WARP-02)"""
    for n, was in (
        (3, "accept"),
        (60, "accept"),
        (61, "drop"),
        (64, "drop"),
        (65, "accept-unsafe"),
        (1000, "accept-unsafe"),
    ):
        b = base()
        tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
        bsp.add_polygon(b, ngon_points(n), texinfo=tex)
        yield loads(f"bsp.warp.edges_{n}", "BSP-WARP-01", f"a warped face of {n} edges: no limit", b, was=was)
    for name, doc, points in (
        ("not_convex", "12 vertexes on alternate sides of the line it is cut at first", zigzag_points(12)),
        ("galleon", "20 vertexes whose first cut gives a half of 23", GALLEON_POINTS),
        (
            "two_axes",
            "16 vertexes whose cuts on x, then on y, each give a half of more than one vertex more",
            TWO_AXES_POINTS,
        ),
    ):
        b = base()
        tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
        bsp.add_polygon(b, points, texinfo=tex)
        yield loads(f"bsp.warp.{name}", "BSP-WARP-01", f"a warped face that is not convex: {doc}", b)
    for label, centre, ok in (
        ("near", 100.0, True),
        ("beyond_9999", 12000.0, True),
        ("beyond_9999_negative", -12000.0, True),
        ("limit", 16300.0, True),
        ("past_the_limit", 20000.0, False),
        ("far", 1.0e9, False),
    ):
        b = base()
        tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
        bsp.add_polygon(b, ngon_points(4, 16.0, (centre, 0.0)), texinfo=tex)
        doc = f"a warped face of 32 units across around x = {centre:g}"
        if ok:
            yield loads(
                f"bsp.warp.where_{label}", "BSP-WARP-02", doc, b, was="hang" if label.startswith("beyond") else "accept"
            )
        else:
            yield refuses(
                f"bsp.warp.where_{label}",
                "BSP-WARP-02",
                doc,
                b,
                rf"GL_SubdivideSurface: a vertex of a warped face is out of range in {NAME}",
                was="hang",
            )
    for label, value in (("infinity", math.inf), ("minus_infinity", -math.inf), ("nan", math.nan)):
        b = base()
        tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
        points = ngon_points(4, 16.0)
        points[1][0] = value
        bsp.add_polygon(b, points, texinfo=tex)
        yield refuses(
            f"bsp.warp.where_{label}",
            "BSP-WARP-02",
            f"a warped face with a vertex at x = {label.replace('_', ' ')}",
            b,
            rf"GL_SubdivideSurface: a vertex of a warped face is out of range in {NAME}",
            was="hang",
        )


def warp_range_cases() -> Iterator[Case]:
    """a warped face whose vertexes visit the corners of the whole range is cut into a piece for every 64-unit cell:
    its pieces are counted only until the map is past the memory it may take"""
    r = 16384.0
    corners = [[-r, -r, -r], [r, -r, -r], [r, r, -r], [-r, r, -r], [-r, r, r], [r, r, r], [r, -r, r], [-r, -r, r]]
    b = base()
    tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
    bsp.add_polygon(b, corners, texinfo=tex)
    yield refuses(
        "bsp.warp.fills_range",
        "BSP-WARP-02",
        "a warped face of 8 vertexes at the corners of the cube from -16384 to 16384",
        b,
        rf"not enough memory for map {NAME}",
        was="hang",
    )
    yield from warp_bounds_cases()


FLT_MAX = 3.4028234663852886e38


def warp_bounds_case(bounds: tuple[list[float], list[float]], points: list[list[float]]) -> bsp.Bsp:
    """base() in the QBSP layout (whose node bounds are floats) with node 0's bounds set and one warped face"""
    b = base()
    tex = bsp.add_texinfo(b, "gen/warp", flags=bsp.SURF_WARP)
    bsp.add_polygon(b, points, texinfo=tex)
    q = bsp.widen(b)
    q.nodes[0].mins, q.nodes[0].maxs = bounds
    return q


def warp_bounds_cases() -> Iterator[Case]:
    """the range a warped face's vertexes may lie in is node 0's bounds and 64 units more on each axis, at least 16,384:
    bounds that are not finite numbers are left out, and bounds at the largest float make a range with room for a face
    whose pieces are counted only until the map is past the memory it may take"""
    far = ([0.0, 0.0, 0.0], [30000.0, 64.0, 64.0])
    refused = rf"GL_SubdivideSurface: a vertex of a warped face is out of range in {NAME}"
    for label, centre, ok in (("inside", 30000.0, True), ("past", 30200.0, False)):
        doc = f"node 0's bounds to x = 30,000 and a warped face of 32 units across around x = {centre:g}"
        b = warp_bounds_case(far, ngon_points(4, 16.0, (centre, 0.0)))
        if ok:
            yield loads(f"bsp.warp.bounds_{label}", "BSP-WARP-02", doc, b, was="drop")
        else:
            yield refuses(f"bsp.warp.bounds_{label}", "BSP-WARP-02", doc, b, refused, was="drop")
    for label, value in (("infinity", math.inf), ("minus_infinity", -math.inf), ("nan", math.nan)):
        doc = f"node 0's bounds at x = {label.replace('_', ' ')} and a warped face around x = 100"
        b = warp_bounds_case(([value, 0.0, 0.0], [value, 64.0, 64.0]), ngon_points(4, 16.0, (100.0, 0.0)))
        yield loads(f"bsp.warp.bounds_{label}", "BSP-WARP-02", doc, b, was="drop")
    doc = "node 0's bounds at x = nan and a warped face around x = 20,000, past the least range"
    b = warp_bounds_case(([math.nan, 0.0, 0.0], [math.nan, 64.0, 64.0]), ngon_points(4, 16.0, (20000.0, 0.0)))
    yield refuses("bsp.warp.bounds_nan_past", "BSP-WARP-02", doc, b, refused, was="drop")
    r = 1.0e30
    corners = [[-r, -r, -r], [r, -r, -r], [r, r, -r], [-r, r, -r], [-r, r, r], [r, r, r], [r, -r, r], [-r, -r, r]]
    doc = "node 0's bounds at the largest float and a warped face of 8 vertexes at the corners of the cube of 1e30"
    b = warp_bounds_case(([-FLT_MAX] * 3, [FLT_MAX] * 3), corners)
    yield refuses("bsp.warp.bounds_largest", "BSP-WARP-02", doc, b, rf"not enough memory for map {NAME}", was="drop")


def qbsp_cases() -> Iterator[Case]:
    """the QBSP layout: a map loads as its IBSP form does, and counts past 65,535 that only its 32-bit fields number"""
    yield loads("bsp.qbsp.base", "BSP-HDR-01", "base() in the QBSP layout", bsp.widen(base()))
    many = bsp.widen(bsp.minimal())
    bsp.fill(many, bsp.LUMP_FACES, 70000)
    many.leaffaces = [69999]
    yield loads("bsp.qbsp.faces_70000", "BSP-LF-01", "70,000 faces, a leaf's face the last of them", many)
    for label, flags in (("plain", 0), ("warped", bsp.SURF_WARP), ("sky", bsp.SURF_SKY)):
        b = bsp.widen(base())
        b.faces[0].texinfo = bsp.add_texinfo(b, "gen/edges", flags=flags)
        b.faces[0].numedges = INT_MAX
        yield refuses(
            f"bsp.qbsp.face_edges_int_max_{label}",
            "BSP-FACE-01",
            f"a {label} face of {INT_MAX} edges in the QBSP layout",
            b,
            rf"bad edges of face 0 in {NAME}",
            was="n/a",
        )
    yield walked(
        "bsp.qbsp.walk_chain_1500",
        "a room cut by 1500 planes in a chain, in the QBSP layout",
        bsp.parse(gen_bsp.deep_chain(1500, qbsp=True)),
    )


def bspx_cases() -> Iterator[Case]:
    """the lumps LMSHIFT and FACENORMALS of a BSPX directory after the lumps are not read (the lighting lumps are:
    lightgrid_cases): a map with them, or with a damaged directory, is the map without them"""
    good = base()
    good.bspx = [(b"LMSHIFT", bytes([4]) * 8), (b"FACENORMALS", bytes(16))]
    yield loads("bsp.bspx.good", "BSP-LUMP-06", "a map with a BSPX directory of two lumps", good)
    plain = base()
    data = plain.build()
    data += bytes(-len(data) % 4) + b"BSPX" + struct.pack("<i", 1000)
    yield Case(
        "bsp.bspx.damaged",
        "BSP-LUMP-06",
        "a BSPX directory of 1000 entries in 4 bytes",
        data,
        Ok(),
        "accept",
        bsp=plain,
    )


# ---- the BSPX light grid, LIGHTGRID_OCTREE (BSP-BSPX-01): each map loads, with the grid or without it ----

GRID_DIST = (32.0, 32.0, 32.0)
GRID_MINS = (-64.0, -64.0, 0.0)
PAIRS_CYCLE = 6  # styled(): 0 to 4 pairs, then an occluded point
LEAVES = [bspxlight.LEAF | k for k in range(bspxlight.CHILDREN)]  # tree(): leaf k as child k


def styled(x: int, y: int, z: int) -> bspxlight.GridPoint:
    """a point of 0 to 4 pairs of the styles 0, 1, 32 and 255 (which the lookup skips), or an occluded point"""
    n = (x + 2 * y + 3 * z) % PAIRS_CYCLE
    if n == PAIRS_CYCLE - 1:
        return None
    return [((0, 1, 32, 255)[k], 60 * k, 200 - 40 * k, 90) for k in range(n)]


def tree(nodes: list[list[int]]) -> bytes:
    """a grid of 2 x 2 x 2 points whose root is node 0, of nodes at (1, 1, 1) with these children, over eight leaves of
    one point, leaf k the point of a node's child k (LEAVES)"""
    size = (2, 2, 2)
    leafs = [bspxlight.block(lo, n, styled) for lo, n in bspxlight.octants(size, (1, 1, 1))]
    return bspxlight.lightgrid_octree(GRID_DIST, size, GRID_MINS, 0, [((1, 1, 1), c) for c in nodes], leafs)


def one_point(pairs: int, *, tail: bytes = b"") -> bytes:
    """a grid of one point of `pairs` pairs, its one leaf the root, and tail after it"""
    leaf = ((0, 0, 0), (1, 1, 1), [[(0, 200, 180, 160)] * pairs])
    return bspxlight.lightgrid_octree(GRID_DIST, (1, 1, 1), GRID_MINS, bspxlight.LEAF, [], [leaf], tail=tail)


def with_bspx(*lumps: tuple[bytes, bytes]) -> bsp.Bsp:
    b = base()
    b.bspx = list(lumps)
    return b


def grid_lumps(good: bytes) -> Iterator[tuple[str, str, bytes]]:
    """(name, what, lump): grids the renderer keeps and grids it ignores"""
    count_at = bspxlight.LGRID_HEADER_SIZE
    some, occluded = LEAVES[1:], [bspxlight.OCCLUDED] * (bspxlight.CHILDREN - 1)
    chain = [[k + 1, *some] for k in range(999)] + [LEAVES]
    past = bspxlight.block((1, 0, 0), (2, 2, 2), styled)
    yield "good", "a node over eight leaves: points of 0 to 4 pairs of mixed styles, and occluded ones", good
    one = bspxlight.one_leaf(GRID_DIST, (3, 2, 1), GRID_MINS, styled)
    yield "one_leaf", "one leaf of 3 x 2 x 1 points, the root", one
    yield "header_cut", "the header cut short: 40 of its 41 bytes", good[: count_at - 1]
    yield "nodes_int_max", f"{INT_MAX} nodes", good[:count_at] + struct.pack("<I", INT_MAX) + good[count_at + 4 :]
    yield "child_past_nodes", "a child that is node 1 of 1", tree([[1, *some]])
    yield "child_past_leafs", "a child that is leaf 8 of 8", tree([[bspxlight.LEAF | 8, *some]])
    yield "root_own_child", "the root node its own child: ignored", tree([[0, *some]])
    yield "reached_own_child", "a node the root reaches that is its own child: ignored", tree([[1, *some]] * 2)
    yield "unreached_own_child", "a node the root never reaches, its own child: kept", tree([LEAVES, [1, *occluded]])
    yield (
        "unreached_names_reached",
        "a node the root never reaches whose child is node 1, which the root reaches: two parents, ignored",
        tree([[1, *some], LEAVES, [1, *occluded]]),
    )
    yield "chain_1000", "a chain of 1000 nodes from the root, deeper than any depth cap: kept", tree(chain)
    yield (
        "leaf_past_grid",
        "a leaf of 2 x 2 x 2 points from x 1 in a grid of 2 x 2 x 2",
        bspxlight.lightgrid_octree(GRID_DIST, (2, 2, 2), GRID_MINS, bspxlight.LEAF, [], [past]),
    )
    yield "point_of_5", "a point of 5 pairs", one_point(5)
    yield (
        "occluded_root",
        "an occluded root and no nodes or leaves: kept, a grid with no sample anywhere",
        bspxlight.lightgrid_octree(GRID_DIST, (1, 1, 1), GRID_MINS, bspxlight.OCCLUDED, [], []),
    )
    yield "bytes_after", "9 bytes after the last leaf: kept", one_point(4, tail=b"\x07" * 9)


def lightgrid_cases() -> Iterator[Case]:
    """the light grid of a map's BSPX directory: a damaged grid, or one the directory does not hold whole, is ignored
    and the map loads without it; the first entry of the name is the lump; the other lumps beside it are not read"""
    good = bspxlight.eight_leaves(GRID_DIST, (4, 4, 4), GRID_MINS, (2, 2, 2), styled)
    name = bspxlight.LGRID_NAME
    for label, what, lump in grid_lumps(good):
        yield loads(f"bsp.lightgrid.{label}", "BSP-BSPX-01", what, with_bspx((name, lump)))
    others = ((b"LMSHIFT", bytes([4]) * 8), (b"FACENORMALS", bytes(16)))
    beside = with_bspx(*others, (name, good))
    yield loads("bsp.lightgrid.beside_others", "BSP-BSPX-01", "the grid after LMSHIFT and FACENORMALS", beside)
    yield loads(
        "bsp.lightgrid.first_entry_damaged",
        "BSP-BSPX-01",
        "two entries of the name: the first, a damaged grid, is the lump",
        with_bspx((name, good[:40]), (name, good)),
    )
    plain = base()
    data = plain.build()
    start = len(data) + -len(data) % 4
    at = start + 8 + bsp.BSPX_NAMELEN + 8  # the lump, after a directory of one entry
    for label, what, count, length in (
        ("entry_past_file", "a directory entry whose lump runs 4 bytes past the end of the file", 1, len(good) + 4),
        ("directory_damaged", "a directory of 1000 entries in the room of one, the first a good grid", 1000, len(good)),
    ):
        entry = name.ljust(bsp.BSPX_NAMELEN, b"\0") + struct.pack("<ii", at, length)
        damaged = data + bytes(start - len(data)) + b"BSPX" + struct.pack("<i", count) + entry + good
        yield Case(f"bsp.lightgrid.{label}", "BSP-BSPX-01", what, damaged, Ok(), "accept", bsp=plain)


# ---- the BSPX fine lightmaps, DECOUPLED_LM (BSP-BSPX-02): each map loads, and each face takes its fine lightmap or
# keeps its 16-unit one ----

FINE_LUXEL = 8.0  # fine_room()'s fine lightmaps: a luxel every 8 units on the world axes x and y
FINE_AXES = bspxlight.world_axes(2)
SECOND_FACE = [[64.0, 0.0, 0.0], [64.0, 64.0, 0.0], [128.0, 64.0, 0.0], [128.0, 0.0, 0.0]]
FINE_SAMPLE = 200  # the level of every fine luxel (the 16-unit ones are 128)
Rec = bspxlight.FineRecord


def fine_samples(b: bsp.Bsp, face: int, width: int, height: int) -> int:
    """a fine lightmap of width x height luxels for each of the face's styles, appended to the lighting; its offset"""
    offset = len(b.lighting)
    b.lighting += bytes([FINE_SAMPLE]) * (b.face_styles(face) * width * height * 3)
    return offset


def fine_record(b: bsp.Bsp, face: int, luxel: float = FINE_LUXEL) -> Rec:
    """a fine lightmap of the face (on the plane z = 0) on the world axes x and y, `luxel` units a luxel, as a compiler
    lays it out: its samples appended to the lighting, and its record"""
    w, h, rows = bspxlight.luxel_frame(b.face_vertices(face), FINE_AXES, luxel)
    return w, h, fine_samples(b, face, w, h), rows


def fine_room() -> tuple[bsp.Bsp, list[Rec]]:
    """base()'s floor face and a second one beside it (x 64 to 128), each with a 16-unit lightmap of 5 x 5 luxels, then
    after both a fine lightmap of 9 x 9 for each in the lighting; and the two faces' records"""
    b = base()
    bsp.add_polygon(b, SECOND_FACE)
    bsp.pack_lighting(b)
    return b, [fine_record(b, 0), fine_record(b, 1)]


def changed(
    rec: Rec, *, size: tuple[int, int] | None = None, offset: int | None = None, row0: bspxlight.Row | None = None
) -> Rec:
    """the record with its size, its offset or its first row replaced"""
    w, h, ofs, rows = rec
    w, h = size or (w, h)
    return w, h, ofs if offset is None else offset, (row0 or rows[0], rows[1])


def shifted(rec: Rec, luxels: float) -> Rec:
    """the record with its vertices `luxels` further along its first axis"""
    r = rec[3][0]
    return changed(rec, row0=(r[0], r[1], r[2], r[3] + luxels))


def fine_case(  # noqa: PLR0917 (the case's parts)
    label: str,
    what: str,
    b: bsp.Bsp,
    lumps: list[tuple[bytes, bytes]],
    fine: tuple[int, ...],
    cvars: Mapping[str, str] | None = None,
) -> Case:
    """the map with these BSPX lumps, whose faces `fine` must take their fine lightmaps by the reference
    (formats/bspx.py), the others keeping their 16-unit ones (a case the reference reads otherwise is a mistake here)"""
    b.bspx = lumps
    got = tuple(sorted(b.fine_frames(cvars)))
    if got != fine:
        msg = f"bsp.finelm.{label}: the reference gives faces {got} their fine lightmaps, not {fine}"
        raise ValueError(msg)
    return loads(f"bsp.finelm.{label}", "BSP-BSPX-02", what, b, cvars=cvars)


def dlm(records: list[Rec]) -> list[tuple[bytes, bytes]]:
    return [(bspxlight.DLM_NAME, bspxlight.decoupled_lm(records))]


def one_face_damage(b: bsp.Bsp, face: int, rec: Rec) -> Iterator[tuple[str, str, Rec, bool]]:
    """(label, what, record, fine): records of a face of fine_room() b that keep its 16-unit lightmap, and the passing
    ones beside them"""
    end = len(b.lighting) - b.face_styles(face) * rec[0] * rec[1] * 3
    r = rec[3][0]
    yield "offset_at_end", "its samples the last bytes of the lighting: fine", changed(rec, offset=end), True
    yield "offset_past", "its samples one byte past the end of the lighting", changed(rec, offset=end + 1), False
    yield "offset_none", "offset -1: no fine lightmap", changed(rec, offset=bspxlight.DLM_NONE), False
    yield "offset_negative", "offset -3", changed(rec, offset=-3), False
    yield "width_0", "a width of 0", changed(rec, size=(0, rec[1])), False
    yield "row_nan", "a NaN in its first row", changed(rec, row0=(math.nan, r[1], r[2], r[3])), False
    # its vertices lie on luxels 0 to 8 of 9 along the first axis; the renderer takes them within [-1, 9]
    for shift, fits in ((-0.99, True), (-1.01, False), (0.99, True), (1.01, False)):
        label = f"vertex_{'low' if shift < 0 else 'high'}_{'in' if fits else 'out'}"
        what = f"its vertices {shift:+} luxel along its first axis: {'fine' if fits else 'one outside [-1, width]'}"
        yield label, what, shifted(rec, shift), fits


def fine_lightmap_cases() -> Iterator[Case]:
    """the fine lightmaps of a map's BSPX directory (DECOUPLED_LM): a face takes its fine lightmap (kploader reports its
    samples, texturemins 0:0 and extents 16 x (size - 1)) when its record is sound, and keeps its 16-unit lightmap when
    the record is not, the face has none, r_finelightmaps is 0, the map has an overlay, or the lump is not one record
    for each face"""
    b, recs = fine_room()
    yield fine_case("good", "two faces, each with a fine lightmap of 9 x 9 luxels: both fine", b, dlm(recs), (0, 1))
    lump = bspxlight.decoupled_lm(recs)
    name = bspxlight.DLM_NAME
    for label, what, data in (
        ("short", "the lump one byte short of two records: ignored", lump[:-1]),
        ("long", "the lump one byte longer than two records: ignored", lump + b"\0"),
    ):
        b, _ = fine_room()
        yield fine_case(label, what, b, [(name, data)], ())
    b, _ = fine_room()
    first = "two entries of the name: the first, one byte short, is the lump: ignored"
    yield fine_case("first_entry_short", first, b, [(name, lump[:-1]), (name, lump)], ())
    b, _ = fine_room()
    yield fine_case("cvar_off", "r_finelightmaps 0: both 16-unit", b, dlm(recs), (), {"r_finelightmaps": "0"})
    b, _ = fine_room()
    grid = (bspxlight.LGRID_NAME, bspxlight.eight_leaves(GRID_DIST, (4, 4, 4), GRID_MINS, (2, 2, 2), styled))
    yield fine_case(
        "beside_grid", "the lump after a light grid: both fine, the grid kept", b, [grid, *dlm(recs)], (0, 1)
    )
    for face in (0, 1):
        for label, what, rec, fits in one_face_damage(fine_room()[0], face, recs[face]):
            b, records = fine_room()
            records[face] = rec
            fine = (0, 1) if fits else (1 - face,)
            yield fine_case(f"face{face}_{label}", f"face {face}: {what}", b, dlm(records), fine)
        b, records = fine_room()
        b.faces[face].texinfo = bsp.add_texinfo(b, "gen/sky", flags=bsp.SURF_SKY)
        yield fine_case(f"face{face}_sky", f"face {face} a sky face with a sound record", b, dlm(records), (1 - face,))
    yield from fine_size_cases()
    yield fine_overlay_case()


def fine_size_cases() -> Iterator[Case]:
    """fine lightmaps at the size limits, each on one face of fine_room(): the widest the test's lightmap page takes,
    one luxel wider, a size whose byte count overflows an int, and a coarse one smaller than the 16-unit lightmap"""
    side = bspx.max_lightmap_side(bsp.MAX_DRIVER_TEXTURE)
    for face, w, fits in ((1, side - 1, True), (0, side, False)):
        b, records = fine_room()
        rows = (FINE_AXES[0][0] / FINE_LUXEL, 0.0, 0.0, records[face][3][0][3]), (0.0, 1.0 / 64, 0.0, 0.0)
        records[face] = w, 1, fine_samples(b, face, w, 1), rows
        what = (
            f"face {face}: a fine lightmap of {w} x 1 luxels, {'the widest' if fits else 'wider than'} the page takes"
        )
        yield fine_case(f"face{face}_width_{w}", what, b, dlm(records), (0, 1) if fits else (1 - face,))
    b, records = fine_room()
    records[1] = changed(records[1], size=(65535, 65535), offset=0)
    yield fine_case(
        "face1_size_past_int_max", "face 1: 65535 x 65535 luxels, past INT_MAX bytes", b, dlm(records), (0,)
    )
    b, records = fine_room()
    records[1] = fine_record(b, 1, 32.0)
    coarse = (
        "face 1: a fine lightmap of 32-unit luxels (3 x 3, smaller than its 16-unit one), the lighting's last bytes"
    )
    yield fine_case("face1_coarse", coarse, b, dlm(records), (0, 1))


def fine_overlay_case() -> Case:
    """a map with an overlay keeps its 16-unit lightmaps. The case is in the QBSP layout: the QBSP twin of an IBSP case
    keeps its overlay, made for the original's bytes, which the twin's file then refuses"""
    b, records = fine_room()
    b.bspx = dlm(records)
    q = bsp.widen(b)
    if sorted(q.fine_frames()) != [0, 1]:
        msg = "bsp.finelm.overlay: without the overlay, the reference gives the faces of the map no fine lightmap"
        raise ValueError(msg)
    data = q.build()
    coarse = q.render_fields({"r_finelightmaps": "0"})
    return Case(
        "bsp.finelm.overlay",
        "BSP-BSPX-02",
        "a QBSP map with fine lightmaps and an overlay made for it: both faces 16-unit",
        data,
        Ok({k: coarse[k] for k in ("samples", "texturemins", "extents")}),
        "accept",
        bsp=q,
        extras={"overlay.glb": overlay_for(data)},
    )


def polygon_cases() -> Iterator[Case]:
    """the room of a 200-edge sky ceiling and a 200-edge warped floor (the generated map gen_polys)"""
    yield loads(
        "bsp.warp.polygon_room_200",
        "BSP-WARP-01",
        "a sky face and a warped face of 200 edges",
        bsp.parse(gen_bsp.polygon_room(200)),
        was="drop",
    )


def memory_cases() -> Iterator[Case]:
    """the map's memory is reserved from its counts before anything is built: the pieces of a warped face are counted by
    cutting it first; a map whose memory passes INT_MAX bytes is refused, not the program ended"""
    yield loads(
        "bsp.memory.warp_pieces", "BSP-WARP-02", "a warped face cut into 250,000 pieces (48 MB)", huge_warp_map(1)
    )
    yield refuses(
        "bsp.memory.past_int_max",
        "BSP-WARP-02",
        "45 warped faces of 250,000 pieces each: more than 2 GB of pieces",
        huge_warp_map(45),
        rf"not enough memory for map {NAME}",
        was="fatal",
    )


VRAM_WHY = "the driver has run out of video memory (forced by the test's OpenGL): the map is refused with its textures"


def video_memory_cases() -> Iterator[Case]:
    """the driver runs out of video memory (the case's vram argument: the test's OpenGL reports GL_OUT_OF_MEMORY from
    that texture image on): the map is refused, at the first lightmap page or at the first style texture of the world
    shader, and the same map then loads, so nothing of the refused one is left behind"""
    b = base()
    for name, after, doc in (
        ("bsp.vram.first_page", 1, "no video memory for the first lightmap page"),
        ("bsp.vram.style_page", 3, "no video memory for the first style texture of the world shader"),
    ):
        yield Case(
            name,
            "BSP-LIT-01",
            doc,
            b.build(),
            Drop(rf"not enough video memory for map {NAME}"),
            "accept",
            bsp=b,
            args={"vram": str(after)},
            why=VRAM_WHY,
        )
    yield Case(
        "bsp.vram.world_buffer",
        "BSP-LIT-01",
        "no video memory for the world's vertex buffer (the case's vrambuf argument: from that buffer store on)",
        b.build(),
        Drop(rf"not enough video memory for map {NAME}"),
        "accept",
        bsp=b,
        args={"vrambuf": "1"},
        why=VRAM_WHY,
    )
    yield loads("bsp.vram.after_refusal", "BSP-LIT-01", "the map, after its refusals", b)


def node_claim_cases() -> Iterator[Case]:
    """a face belongs to one node (BSP-NODE-04)"""
    b = base()
    bsp.node_chain(b, 2)
    b.nodes[1].numfaces = 1
    yield refuses(
        "bsp.node.face_claimed_twice",
        "BSP-NODE-04",
        "a face that two nodes hold",
        b,
        rf"face 0 of {NAME} belongs to more than one node",
        was="hang",
    )
    c = lit_quad_map(2, 2)
    bsp.node_chain(c, 2)
    c.nodes[0].firstface, c.nodes[0].numfaces = 0, 2
    c.nodes[1].firstface, c.nodes[1].numfaces = 1, 1
    yield refuses(
        "bsp.node.face_claimed_overlap",
        "BSP-NODE-04",
        "two nodes whose faces overlap in one face",
        c,
        rf"face 1 of {NAME} belongs to more than one node",
        was="hang",
    )
    d = lit_quad_map(2, 2)
    bsp.node_chain(d, 2)
    d.nodes[0].firstface, d.nodes[0].numfaces = 0, 1
    d.nodes[1].firstface, d.nodes[1].numfaces = 1, 1
    yield loads("bsp.node.faces_one_each", "BSP-NODE-04", "two nodes with a face each", d)


def model_count_cases() -> Iterator[Case]:
    for n in (2, 64, 65, 200, 201, bsp.MAX_MAP_MODELS):
        b = base()
        b.models = [b.models[0]] * n
        yield loads(f"bsp.model.count_{n}", "BSP-MOD-01", f"{n} models, all the world's", b)
    none = base()
    none.models = []
    yield refuses("bsp.model.count_none", "BSP-MOD-01", "no models", none, rf"no models in {NAME}", was="accept-unsafe")
    over = base()
    over.models = [over.models[0]] * (bsp.MAX_MAP_MODELS + 1)
    yield loads("bsp.model.count_over", "BSP-MOD-01", f"{bsp.MAX_MAP_MODELS + 1} models", over)


def model_range_cases() -> Iterator[Case]:
    b = base()
    bsp.node_chain(b, 3)
    nodes, leafs = len(b.nodes), len(b.leafs)
    for label, head in (("node_0", 0), ("last_node", nodes - 1), ("leaf_0", -1), ("last_leaf", -leafs)):
        m = base()
        bsp.node_chain(m, 3)
        m.models[0].headnode = head
        yield loads(f"bsp.model.headnode_{label}", "BSP-MOD-02", f"a model whose head is {head}", m)
    for label, head in (("count", nodes), ("int_max", INT_MAX)):
        m = base()
        bsp.node_chain(m, 3)
        m.models[0].headnode = head
        yield refuses(
            f"bsp.model.headnode_{label}",
            "BSP-MOD-02",
            f"a model whose head node is {head} of {nodes}",
            m,
            r"Inline model 0 has bad firstnode",
            was="accept-unsafe",
        )
    for label, first, num, ok in (
        ("fill_the_faces", 0, 1, True),
        ("none_at_the_end", 1, 0, True),
        ("one_past", 0, 2, False),
        ("first_past", 2, 0, False),
        ("first_negative", -1, 1, False),
        ("num_negative", 0, -1, False),
        ("first_far", INT_MAX, 1, False),
        ("num_int_min", 0, INT_MIN, False),
    ):
        m = base()
        m.models[0].firstface, m.models[0].numfaces = first, num
        doc = f"a model of faces {first} to {first + num} of 1"
        if ok:
            yield loads(f"bsp.model.faces_{label}", "BSP-MOD-02", doc, m)
        else:
            yield refuses(
                f"bsp.model.faces_{label}",
                "BSP-MOD-02",
                doc,
                m,
                r"Inline model 0 has bad faces",
                was="accept-unsafe",
            )


def cases() -> Iterator[Case]:
    for part in (
        vertex_cases,
        edge_cases,
        surfedge_cases,
        lighting_cases,
        unlit_cases,
        plane_cases,
        texinfo_count_cases,
        texinfo_flag_cases,
        specular_cases,
        chain_cases,
        name_cases,
        face_edge_cases,
        face_plane_cases,
        extent_cases,
        extent_shape_cases,
        extent_exempt_cases,
        style_cases,
        light_offset_cases,
        unlit_face_offset_cases,
        leaf_face_cases,
        leaf_range_cases,
        visibility_cases,
        leaf_cluster_cases,
        leaf_area_cases,
        node_plane_cases,
        node_tree_cases,
        walk_cases,
        node_face_cases,
        node_claim_cases,
        warp_cases,
        warp_range_cases,
        memory_cases,
        video_memory_cases,
        qbsp_cases,
        bspx_cases,
        lightgrid_cases,
        fine_lightmap_cases,
        polygon_cases,
        model_count_cases,
        model_range_cases,
    ):
        yield from part()
