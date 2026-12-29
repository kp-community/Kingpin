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
"""bsp.py: the map format (IBSP version 38): the header and the 19 lumps, each lump's record as qcommon/qfiles.h has it
(the Construct structs are named as the C structs, their fields as the C fields), a Bsp container with a list per lump,
its builder and parser, the smallest map both map loaders take, and the values a loader computes from a map. The QBSP
map layout (32-bit fields, which other Quake II engines and compilers use) has its own records for the seven lumps that
widen (nodes, leafs, faces, edges, brush sides, leaf faces and leaf brushes), and widen() and narrow() convert."""

import hashlib
import math
import struct
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field, fields, replace
from typing import Any, TypeVar, cast

from construct import Array, Bytes, Construct, Float32l, FormatField, Int8ul, Int16sl, Int16ul, Int32sl, Int32ul
from construct_typed import DataclassMixin, DataclassStruct, csfield

from loaders.formats.bspx import DLM_NAME, LGRID_NAME, FineFrame, fine_face, fine_records, lightgrid, max_lightmap_side
from loaders.formats.common import MASK32, FormatError, Layout, block_checksum, f32, place, read_layout

IDENT = b"IBSP"
QBSP_IDENT = b"QBSP"
VERSION = 38
HEADER_LUMPS = 19
HEADER_SIZE = 8 + HEADER_LUMPS * 8
BSPX_NAMELEN = 24  # the name of a BSPX directory entry, zero-padded

(
    LUMP_ENTITIES,
    LUMP_PLANES,
    LUMP_VERTEXES,
    LUMP_VISIBILITY,
    LUMP_NODES,
    LUMP_TEXINFO,
    LUMP_FACES,
    LUMP_LIGHTING,
    LUMP_LEAFS,
    LUMP_LEAFFACES,
    LUMP_LEAFBRUSHES,
    LUMP_EDGES,
    LUMP_SURFEDGES,
    LUMP_MODELS,
    LUMP_BRUSHES,
    LUMP_BRUSHSIDES,
    LUMP_POP,
    LUMP_AREAS,
    LUMP_AREAPORTALS,
) = range(HEADER_LUMPS)

# the Bsp attribute of each lump, in lump order
LUMP_NAMES = (
    "entities",
    "planes",
    "vertexes",
    "visibility",
    "nodes",
    "texinfo",
    "faces",
    "lighting",
    "leafs",
    "leaffaces",
    "leafbrushes",
    "edges",
    "surfedges",
    "models",
    "brushes",
    "brushsides",
    "pop",
    "areas",
    "areaportals",
)

PLANE_X, PLANE_Y, PLANE_Z = 0, 1, 2
CONTENTS_SOLID = 1
SURF_SKY, SURF_WARP = 0x4, 0x8
SURF_TRANS33, SURF_TRANS66 = 0x10, 0x20
SURF_FLOWING, SURF_SPECULAR, SURF_ALPHA = 0x40, 0x400, 0x1000
SURF_REFLECT_WEAK, SURF_REFLECT_STRONG, SURF_METAL, SURF_REFLECT_FAKE = 0x4000, 0x8000, 0x800000, 0x10000000
SURF_SEE_THROUGH = SURF_TRANS33 | SURF_TRANS66 | SURF_ALPHA
SURF_NOLIGHTMAP = SURF_SKY | SURF_WARP  # the renderer's: faces without a lightmap
MAXLIGHTMAPS = 4
STYLE_NONE = 255

# the limits of qcommon/qfiles.h the renderer checks
MAX_MAP_MODELS, MAX_MAP_TEXINFO, MAX_MAP_AREAS = 1024, 8192, 256
MAX_MAP_PLANES = MAX_MAP_NODES = MAX_MAP_LEAFS = MAX_MAP_VERTS = MAX_MAP_FACES = MAX_MAP_LEAFFACES = 65536
MAX_MAP_EDGES, MAX_MAP_SURFEDGES = 128000, 256000
MAX_MAP_LIGHTING, MAX_MAP_VISIBILITY = 0x200000, 0x100000
# the collision map loader's (qfiles.h; it also needs room for the box hull's nodes, brushes, sides, planes and leaf)
MAX_MAP_BRUSHES, MAX_MAP_BRUSHSIDES, MAX_MAP_LEAFBRUSHES = 8192, 65536, 65536
MAX_MAP_AREAPORTALS, MAX_MAP_ENTSTRING = 1024, 0x40000
# the original game's lightmap page (a lightmap of w by h luxels fits it when 0 < w < BLOCK_WIDTH and 0 < h <=
# BLOCK_HEIGHT) and its light block (34 * 34 * 3 floats, 16 bytes a luxel); the renderer sizes both from the map, and
# the network test (BSP_LightmapsFitOriginal) keeps these numbers
BLOCK_WIDTH = BLOCK_HEIGHT = 128
MAX_LIGHTMAP_LUXELS = 34 * 34 * 3 * 4 >> 4
# the largest texture of the test's OpenGL (GL_MAX_TEXTURE_SIZE, tests/loaders/refgl.c): the renderer refuses a lightmap
# of that many luxels wide or of more tall
MAX_DRIVER_TEXTURE = 4096
MAX_NODE_DEPTH = 2048  # the most ancestors a node has

# the renderer's surface extents (CalcSurfaceExtents): the range a coordinate must be inside
MAX_SURFACE_COORD = 100000000.0

# gl_test_specular 1: the textures (matched anywhere in the name) that get the specular flag
SPECULAR_NAMES = (
    "bricks/b_sr_v26",
    "bricks/b_sr_v27",
    "bricks/b_sr_v30",
    "bricks/b_sr_v31",
    "floors/dr_sr_v1",
    "props/w_sr_m6d",
    "props/w_sr_m6e",
    "pvglass/pv_g10",
    "wood/wd_st_m3",
)


# ---- the records ----


@dataclass
class Lump(DataclassMixin):
    fileofs: int = csfield(Int32sl)
    filelen: int = csfield(Int32sl)


@dataclass
class Header(DataclassMixin):
    ident: bytes = csfield(Bytes(4))
    version: int = csfield(Int32sl)
    lumps: list[Lump] = csfield(Array(HEADER_LUMPS, DataclassStruct(Lump)))


@dataclass
class Model(DataclassMixin):
    mins: list[float] = csfield(Array(3, Float32l))
    maxs: list[float] = csfield(Array(3, Float32l))
    origin: list[float] = csfield(Array(3, Float32l))
    headnode: int = csfield(Int32sl)
    firstface: int = csfield(Int32sl)
    numfaces: int = csfield(Int32sl)


@dataclass
class Vertex(DataclassMixin):
    point: list[float] = csfield(Array(3, Float32l))


@dataclass
class Plane(DataclassMixin):
    normal: list[float] = csfield(Array(3, Float32l))
    dist: float = csfield(Float32l)
    type: int = csfield(Int32sl)


@dataclass
class Node(DataclassMixin):
    planenum: int = csfield(Int32sl)
    children: list[int] = csfield(Array(2, Int32sl))
    mins: list[int] = csfield(Array(3, Int16sl))
    maxs: list[int] = csfield(Array(3, Int16sl))
    firstface: int = csfield(Int16ul)
    numfaces: int = csfield(Int16ul)


@dataclass
class Texinfo(DataclassMixin):
    vecs: list[list[float]] = csfield(Array(2, Array(4, Float32l)))
    flags: int = csfield(Int32sl)
    value: int = csfield(Int32sl)
    texture: bytes = csfield(Bytes(32))
    nexttexinfo: int = csfield(Int32sl)


@dataclass
class Edge(DataclassMixin):
    v: list[int] = csfield(Array(2, Int16ul))


@dataclass
class Face(DataclassMixin):
    planenum: int = csfield(Int16ul)
    side: int = csfield(Int16sl)
    firstedge: int = csfield(Int32sl)
    numedges: int = csfield(Int16sl)
    texinfo: int = csfield(Int16sl)
    styles: list[int] = csfield(Array(MAXLIGHTMAPS, Int8ul))
    lightofs: int = csfield(Int32sl)


@dataclass
class Leaf(DataclassMixin):
    contents: int = csfield(Int32sl)
    cluster: int = csfield(Int16sl)
    area: int = csfield(Int16sl)
    mins: list[int] = csfield(Array(3, Int16sl))
    maxs: list[int] = csfield(Array(3, Int16sl))
    firstleafface: int = csfield(Int16ul)
    numleaffaces: int = csfield(Int16ul)
    firstleafbrush: int = csfield(Int16ul)
    numleafbrushes: int = csfield(Int16ul)


@dataclass
class Brushside(DataclassMixin):
    planenum: int = csfield(Int16ul)
    texinfo: int = csfield(Int16sl)


# the QBSP map layout's records: the same fields as the IBSP ones above, wider


@dataclass
class QNode(DataclassMixin):
    planenum: int = csfield(Int32sl)
    children: list[int] = csfield(Array(2, Int32sl))
    mins: list[float] = csfield(Array(3, Float32l))
    maxs: list[float] = csfield(Array(3, Float32l))
    firstface: int = csfield(Int32ul)
    numfaces: int = csfield(Int32ul)


@dataclass
class QEdge(DataclassMixin):
    v: list[int] = csfield(Array(2, Int32ul))


@dataclass
class QFace(DataclassMixin):
    planenum: int = csfield(Int32ul)
    side: int = csfield(Int32sl)
    firstedge: int = csfield(Int32sl)
    numedges: int = csfield(Int32sl)
    texinfo: int = csfield(Int32sl)
    styles: list[int] = csfield(Array(MAXLIGHTMAPS, Int8ul))
    lightofs: int = csfield(Int32sl)


@dataclass
class QLeaf(DataclassMixin):
    contents: int = csfield(Int32sl)
    cluster: int = csfield(Int32sl)
    area: int = csfield(Int32sl)
    mins: list[float] = csfield(Array(3, Float32l))
    maxs: list[float] = csfield(Array(3, Float32l))
    firstleafface: int = csfield(Int32ul)
    numleaffaces: int = csfield(Int32ul)
    firstleafbrush: int = csfield(Int32ul)
    numleafbrushes: int = csfield(Int32ul)


@dataclass
class QBrushside(DataclassMixin):
    planenum: int = csfield(Int32ul)
    texinfo: int = csfield(Int32sl)


@dataclass
class Brush(DataclassMixin):
    firstside: int = csfield(Int32sl)
    numsides: int = csfield(Int32sl)
    contents: int = csfield(Int32sl)


@dataclass
class Area(DataclassMixin):
    numareaportals: int = csfield(Int32sl)
    firstareaportal: int = csfield(Int32sl)


@dataclass
class Areaportal(DataclassMixin):
    portalnum: int = csfield(Int32sl)
    otherarea: int = csfield(Int32sl)


dheader_t = DataclassStruct(Header)
dmodel_t = DataclassStruct(Model)
dvertex_t = DataclassStruct(Vertex)
dplane_t = DataclassStruct(Plane)
dnode_t = DataclassStruct(Node)
texinfo_t = DataclassStruct(Texinfo)
dedge_t = DataclassStruct(Edge)
dface_t = DataclassStruct(Face)
dleaf_t = DataclassStruct(Leaf)
dbrushside_t = DataclassStruct(Brushside)
dnode_q_t = DataclassStruct(QNode)
dedge_q_t = DataclassStruct(QEdge)
dface_q_t = DataclassStruct(QFace)
dleaf_q_t = DataclassStruct(QLeaf)
dbrushside_q_t = DataclassStruct(QBrushside)
dbrush_t = DataclassStruct(Brush)
darea_t = DataclassStruct(Area)
dareaportal_t = DataclassStruct(Areaportal)

# each lump's record (None: the lump is bytes: the entity string, visibility, lighting and the lump no loader reads)
LUMP_ITEMS: "tuple[Construct[Any, Any] | None, ...]" = (
    None,
    dplane_t,
    dvertex_t,
    None,
    dnode_t,
    texinfo_t,
    dface_t,
    None,
    dleaf_t,
    Int16ul,
    Int16ul,
    dedge_t,
    Int32sl,
    dmodel_t,
    dbrush_t,
    dbrushside_t,
    None,
    darea_t,
    dareaportal_t,
)


# the same, for the QBSP map layout: the seven lumps that widen have other records
_QBSP_ITEMS: "dict[int, Construct[Any, Any]]" = {
    LUMP_NODES: dnode_q_t,
    LUMP_FACES: dface_q_t,
    LUMP_LEAFS: dleaf_q_t,
    LUMP_LEAFFACES: Int32ul,
    LUMP_LEAFBRUSHES: Int32ul,
    LUMP_EDGES: dedge_q_t,
    LUMP_BRUSHSIDES: dbrushside_q_t,
}
LUMP_ITEMS_QBSP: "tuple[Construct[Any, Any] | None, ...]" = tuple(
    _QBSP_ITEMS.get(lump, item) for lump, item in enumerate(LUMP_ITEMS)
)
RECORDS = {"IBSP": LUMP_ITEMS, "QBSP": LUMP_ITEMS_QBSP}  # a container's record set by name


LIST_DEPTH = 2  # a record's field is at most a list of lists


class Codec:
    """a lump's records read and written with one struct format made from the Construct record: the same bytes and
    values as the record's own parse() and build(), and many times faster on the maps of tens of thousands of records.
    Each field is a number, a list of them, a list of such lists or bytes of a fixed length (any other is refused when
    the codec is made); a list or bytes of another length is refused, as Construct refuses it"""

    def __init__(self, item: "Construct[Any, Any]") -> None:
        record: Any = item  # the attributes of the Construct classes read here are not in their stubs
        self.cls: type | None = getattr(record, "dc_type", None)  # None: the lump is plain numbers
        subcons = record.subcon.subcons if self.cls else [record]
        chars = []
        # each field: its name; count, the length of its list (0: one value); row, the length of each of its lists
        # (0: a list of values, not of lists); the length of a bytes field
        self.fields: list[tuple[str, int, int, int | None]] = []
        for sub in subcons:
            con = sub.subcon if self.cls else sub
            counts: list[int] = []
            while isinstance(con, Array):
                counts.append(cast("int", con.count))  # a fixed count: the records have no other
                con = con.subcon
            if isinstance(con, Bytes) and not counts:
                chars.append(f"{con.length}s")
                self.fields.append((sub.name, 0, 0, cast("int", con.length)))
            elif isinstance(con, FormatField) and len(counts) <= LIST_DEPTH:
                count, row = [*counts, 0, 0][:2]
                chars.append(con.fmtstr[1:] * max(count, 1) * max(row, 1))
                self.fields.append((sub.name, count, row, None))
            else:
                msg = f"{sub.name}: a field the codec cannot read"
                raise FormatError(msg)
        self.struct = struct.Struct("<" + "".join(chars))

    def parse(self, chunk: bytes) -> list[Any]:
        """the records of a lump of whole records"""
        if self.cls is None:
            return [v for (v,) in self.struct.iter_unpack(chunk)]
        out = []
        for values in self.struct.iter_unpack(chunk):
            k = 0
            kw: dict[str, Any] = {}
            for name, count, row, length in self.fields:
                if length is not None or count == 0:
                    kw[name] = values[k]
                    k += 1
                elif row == 0:
                    kw[name] = list(values[k : k + count])
                    k += count
                else:
                    kw[name] = [list(values[k + i * row : k + (i + 1) * row]) for i in range(count)]
                    k += count * row
            out.append(self.cls(**kw))
        return out

    def build(self, record: object) -> bytes:
        """one record's bytes"""
        if self.cls is None:
            return self.struct.pack(record)
        flat: list[Any] = []
        for name, count, row, length in self.fields:
            value = getattr(record, name)
            if length is not None and len(value) != length:
                msg = f"{self.cls.__name__}.{name}: {len(value)} bytes, the field has {length}"
                raise FormatError(msg)
            if length is not None or count == 0:
                flat.append(value)
                continue
            lists = value if row else [value]
            if len(lists) != (count if row else 1) or any(len(v) != (row or count) for v in lists):
                msg = f"{self.cls.__name__}.{name}: not the field's {count} values" + (f" of {row}" if row else "")
                raise FormatError(msg)
            for v in lists:
                flat += v
        return self.struct.pack(*flat)


CODECS = {name: tuple(item and Codec(item) for item in items) for name, items in RECORDS.items()}


def item_size(lump: int, records: str = "IBSP") -> int:
    """the size of one record of a lump (1 for the lumps of bytes)"""
    item = RECORDS[records][lump]
    return 1 if item is None else int(item.sizeof())


def texname(name: str) -> bytes:
    """a texinfo's texture field: the name, zero-padded to 32 bytes"""
    raw = name.encode("ascii")
    if len(raw) > 32:  # noqa: PLR2004 (the field's size)
        msg = f"texture name {name!r} is longer than 32 bytes"
        raise FormatError(msg)
    return raw.ljust(32, b"\0")


# ---- the map ----


@dataclass
class Bsp:
    """a map: the header's ident and version, a list of records per lump (bytes for the lumps of bytes), lumps given
    as raw bytes instead (raw: by lump number; parse() puts there a lump whose length is not a whole number of
    records), and the layout build() uses by default (parse() keeps the file's). records: the record set of the seven
    lumps that widen ("IBSP" or "QBSP"), apart from the ident so that a damaged map can carry any ident over any
    records. bspx: the lumps of a BSPX directory that build() writes after the last lump, as (name, data) (None: no
    directory; parse() keeps one in the layout's trailing bytes)"""

    ident: bytes = IDENT
    version: int = VERSION
    entities: bytes = b"\0"
    planes: list[Plane] = field(default_factory=list)
    vertexes: list[Vertex] = field(default_factory=list)
    visibility: bytes = b""
    nodes: list[Node | QNode] = field(default_factory=list)
    texinfo: list[Texinfo] = field(default_factory=list)
    faces: list[Face | QFace] = field(default_factory=list)
    lighting: bytes = b""
    leafs: list[Leaf | QLeaf] = field(default_factory=list)
    leaffaces: list[int] = field(default_factory=list)
    leafbrushes: list[int] = field(default_factory=list)
    edges: list[Edge | QEdge] = field(default_factory=list)
    surfedges: list[int] = field(default_factory=list)
    models: list[Model] = field(default_factory=list)
    brushes: list[Brush] = field(default_factory=list)
    brushsides: list[Brushside | QBrushside] = field(default_factory=list)
    pop: bytes = b""
    areas: list[Area] = field(default_factory=list)
    areaportals: list[Areaportal] = field(default_factory=list)
    raw: dict[int, bytes] = field(default_factory=dict)
    layout: Layout = field(default_factory=Layout)
    records: str = "IBSP"
    bspx: list[tuple[bytes, bytes]] | None = None

    def lump_bytes(self, lump: int) -> bytes:
        """a lump's contents as the file holds them"""
        if lump in self.raw:
            return self.raw[lump]
        value = getattr(self, LUMP_NAMES[lump])
        codec = CODECS[self.records][lump]
        if codec is None:
            return bytes(value)
        # each record object is built once, however often the list holds it (a lump at its limit repeats one record)
        built: dict[int, bytes] = {}
        for r in value:
            if id(r) not in built:
                built[id(r)] = codec.build(r)
        return b"".join(built[id(r)] for r in value)

    def build(
        self,
        layout: Layout | None = None,
        *,
        fileofs: Mapping[int, int] | None = None,
        filelen: Mapping[int, int] | None = None,
    ) -> bytes:
        """the file: the lumps placed by the layout (this map's own by default), then the header, with the offsets and
        lengths given here written over the ones the layout gives (a damaged header from a valid map); then the BSPX
        directory, if the map has one (FormatError for a layout with trailing bytes, where the directory would be)"""
        body, entries = place(HEADER_SIZE, [self.lump_bytes(i) for i in range(HEADER_LUMPS)], layout or self.layout)
        if self.bspx is not None:
            end = max([HEADER_SIZE] + [ofs + length for ofs, length in entries])
            if len(body) != end:
                msg = "the layout has bytes after the lumps, where the BSPX directory goes"
                raise FormatError(msg)
            body += bspx_directory(end, self.bspx)
        lumps = [Lump(ofs, length) for ofs, length in entries]
        for i, ofs in (fileofs or {}).items():
            lumps[i].fileofs = ofs
        for i, length in (filelen or {}).items():
            lumps[i].filelen = length
        body[:HEADER_SIZE] = dheader_t.build(Header(self.ident, self.version, lumps))
        return bytes(body)

    # ---- the values a loader computes ----

    def count(self, lump: int) -> int:
        """the number of records in a lump (bytes for the lumps of bytes)"""
        return len(self.lump_bytes(lump)) // item_size(lump, self.records)

    def numclusters(self) -> int:
        """the visibility lump's cluster count (0 without visibility)"""
        vis = self.lump_bytes(LUMP_VISIBILITY)
        return int.from_bytes(vis[:4], "little", signed=True) if len(vis) >= 4 else 0  # noqa: PLR2004 (an int)

    def face_vertices(self, face: int) -> list[list[float]]:
        """a face's vertices, in its edge order (an edge used backwards gives its second vertex)"""
        f = self.faces[face]
        points = []
        for i in range(f.numedges):
            e = self.surfedges[f.firstedge + i]
            v = self.edges[e].v[0] if e >= 0 else self.edges[-e].v[1]
            points.append(self.vertexes[v].point)
        return points

    def face_axes(self, face: int) -> list[tuple[int, int]]:
        """the renderer's (texturemins, extents) of a face on each texture axis, computed in C float arithmetic as it
        does; an axis it gives no extents (no edges, a coordinate that is not a number or out of range) is (0, -1)"""
        vecs = self.texinfo[self.faces[face].texinfo].vecs
        lo: list[float] = []
        hi: list[float] = []
        bad = [False, False]
        for i, p in enumerate(self.face_vertices(face)):
            for j in range(2):
                val = f32(
                    f32(f32(f32(p[0] * vecs[j][0]) + f32(p[1] * vecs[j][1])) + f32(p[2] * vecs[j][2])) + vecs[j][3]
                )
                bad[j] = bad[j] or not (-MAX_SURFACE_COORD < val < MAX_SURFACE_COORD)
                if i == 0:
                    lo.append(val)
                    hi.append(val)
                else:
                    lo[j] = min(lo[j], val)
                    hi[j] = max(hi[j], val)
        axes = []
        for j in range(2):
            if not lo or bad[j]:
                axes.append((0, -1))
                continue
            bmin, bmax = math.floor(f32(lo[j] / 16)), math.ceil(f32(hi[j] / 16))
            axes.append((bmin * 16, (bmax - bmin) * 16))
        return axes

    def face_extents(self, face: int) -> tuple[tuple[int, int], tuple[int, int]] | None:
        """a face's texturemins and extents ((s, t) each); None when either axis has no extents"""
        axes = self.face_axes(face)
        if any(extent < 0 for _, extent in axes):
            return None
        return (axes[0][0], axes[1][0]), (axes[0][1], axes[1][1])

    def face_styles(self, face: int) -> int:
        """the number of lightmaps a face has: its styles up to the first 255"""
        n = 0
        while n < MAXLIGHTMAPS and self.faces[face].styles[n] != STYLE_NONE:
            n += 1
        return n

    def face_luxels(self, face: int) -> tuple[int, int]:
        """a face's lightmap size in luxels (s, t)"""
        ext = self.face_extents(face)
        if ext is None:
            msg = f"face {face} has no extents"
            raise FormatError(msg)
        return (ext[1][0] >> 4) + 1, (ext[1][1] >> 4) + 1

    def face_lightmap_bytes(self, face: int) -> int:
        """the lighting bytes a face's lightmaps take (one RGB sample per luxel per style; 0 for a face without a
        lightmap: sky and warped faces)"""
        if self.texinfo[self.faces[face].texinfo].flags & SURF_NOLIGHTMAP:
            return 0
        s, t = self.face_luxels(face)
        return self.face_styles(face) * s * t * 3

    def texinfo_frames(self, index: int) -> int:
        """the number of frames of a texinfo's animation chain: the texinfos from it by nexttexinfo (a link is an
        index above 0) until the chain ends or comes back to it; FormatError for a chain that never does"""
        n, at = 1, self.texinfo[index].nexttexinfo
        while at > 0 and at != index:
            n, at = n + 1, self.texinfo[at].nexttexinfo
            if n > len(self.texinfo):
                msg = f"texinfo chain {index} does not end"
                raise FormatError(msg)
        return n

    def texinfo_flags(self, index: int, test_specular: int = 0) -> int:
        """a texinfo's flags as the renderer holds them: the file's, with gl_test_specular's rules (Mod_TestSpecular)"""
        flags = self.texinfo[index].flags & MASK32
        name = self.texinfo[index].texture.split(bytes(1))[0].decode("latin-1")
        if not test_specular:
            return flags
        if test_specular == 1:
            return flags | SURF_SPECULAR if any(n in name for n in SPECULAR_NAMES) else flags
        not_chosen = False
        if flags & SURF_METAL:
            if flags & (SURF_SEE_THROUGH | SURF_NOLIGHTMAP):
                not_chosen = True
            else:
                flags |= SURF_SPECULAR
        elif flags & (SURF_SEE_THROUGH | SURF_NOLIGHTMAP) or (test_specular != 3 and "metals/" not in name):  # noqa: PLR2004
            not_chosen = True
        else:
            flags |= SURF_SPECULAR
        if not_chosen and test_specular >= 4 and not flags & (SURF_ALPHA | SURF_NOLIGHTMAP):  # noqa: PLR2004
            flags |= SURF_SPECULAR
        return flags

    def texinfo_material(self, index: int, test_specular: int = 0) -> str:
        """the world material the renderer derives from a texinfo's flags (RM_WorldMatDerive, a fence's alpha test
        from Mod_LoadTexinfo; no .props): specular/alpha mode/alpha value/reflection strength/fake reflection/flow"""
        flags = self.texinfo_flags(index, test_specular)
        if flags & SURF_ALPHA:
            alpha, value = "mask", 0.6  # a fence: the renderer's own alpha test, no .props
        elif flags & SURF_TRANS33:
            alpha, value = "blend", 0.33
        elif flags & SURF_TRANS66:
            alpha, value = "blend", 0.66
        else:
            alpha, value = "opaque", 1.0
        refl = 0.1 if flags & SURF_REFLECT_WEAK else 0.3 if flags & SURF_REFLECT_STRONG else 0.0
        return (
            f"{int(bool(flags & SURF_SPECULAR))}/{alpha}/{value:.3f}/{refl:.2f}"
            f"/{int(bool(flags & SURF_REFLECT_FAKE))}/{32 if flags & SURF_FLOWING else 0}"
        )

    def texture_names(self) -> list[str]:
        """the picture each texinfo asks for ("textures/NAME.tga", the name as far as its first zero byte, in lower
        case), each once, in the order the texinfos are loaded"""
        out: list[str] = []
        for t in self.texinfo:
            name = f"textures/{t.texture.split(bytes(1))[0].lower().decode('latin-1')}.tga"  # asked for in lower case
            if name not in out:
                out.append(name)
        return out

    def vis_offsets(self) -> list[str]:
        """each cluster's pair of offsets in the visibility lump ("pvs:phs")"""
        vis = self.lump_bytes(LUMP_VISIBILITY)
        return [
            f"{int.from_bytes(vis[4 + 8 * i : 8 + 8 * i], 'little', signed=True)}"
            f":{int.from_bytes(vis[8 + 8 * i : 12 + 8 * i], 'little', signed=True)}"
            for i in range(self.numclusters())
        ]

    def render_fields(self, cvars: Mapping[str, str] | None = None) -> dict[str, str]:
        """what the renderer's map loader reports for this map when it loads it (kploader's "map" loader, as text): the
        counts of the lumps it reads, the sizes of the lighting and visibility, and per item the values it holds (each
        face's lighting offset ("-": no samples), extents, styles and plane, those of its fine lightmap when it takes
        one; each plane, texinfo, leaf, node and model; the marksurfaces; each cluster's offsets; the light grid); a map
        with no lighting has no samples on any face. cvars: the renderer's variables the case sets (gl_test_specular,
        r_finelightmaps)"""
        test_specular = int((cvars or {}).get("gl_test_specular", "0"))
        lightsize = len(self.lump_bytes(LUMP_LIGHTING))
        fine = self.fine_frames(cvars)
        samples, mins, extents, styles, planes = [], [], [], [], []
        for i, face in enumerate(self.faces):
            flags = self.texinfo[face.texinfo].flags
            if i in fine:
                samples.append(str(fine[i].samples))
                mins.append(":".join(str(v) for v in fine[i].texturemins))
                extents.append(":".join(str(v) for v in fine[i].extents))
            else:
                samples.append(self.face_samples(i, lightsize))
                axes = [(-8192, 16384)] * 2 if flags & SURF_WARP else self.face_axes(i)  # warped: fixed extents
                mins.append(f"{axes[0][0]}:{axes[1][0]}")
                extents.append(f"{axes[0][1]}:{axes[1][1]}")
            styles.append(":".join(str(v) for v in face.styles))
            planes.append(f"{face.planenum}{'b' if face.side else ''}")
        ntex = range(len(self.texinfo))
        return {
            "numvertexes": str(self.count(LUMP_VERTEXES)),
            "numedges": str(self.count(LUMP_EDGES)),
            "numsurfedges": str(self.count(LUMP_SURFEDGES)),
            "numplanes": str(self.count(LUMP_PLANES)),
            "numtexinfo": str(self.count(LUMP_TEXINFO)),
            "numsurfaces": str(self.count(LUMP_FACES)),
            "nummarksurfaces": str(self.count(LUMP_LEAFFACES)),
            "numnodes": str(self.count(LUMP_NODES)),
            "numsubmodels": str(self.count(LUMP_MODELS)),
            "lightsize": str(self.count(LUMP_LIGHTING)),
            "vissize": str(self.count(LUMP_VISIBILITY)),
            "numclusters": str(self.numclusters()),
            "numleafs": str(self.count(LUMP_LEAFS)),
            "samples": ",".join(samples) or "-",
            "texturemins": ",".join(mins) or "-",
            "extents": ",".join(extents) or "-",
            "styles": ",".join(styles) or "-",
            "faceplanes": ",".join(planes) or "-",
            "numframes": ",".join(str(self.texinfo_frames(i)) for i in ntex) or "-",
            "texflags": ",".join(f"{self.texinfo_flags(i, test_specular):x}" for i in ntex) or "-",
            "mat": ",".join(self.texinfo_material(i, test_specular) for i in ntex) or "-",
            "textures": ",".join(self.texture_names()) or "-",
            "planes": ",".join(plane_text(p) for p in self.planes) or "-",
            "leafclusters": ",".join(str(x.cluster) for x in self.leafs) or "-",
            "leafareas": ",".join(str(x.area) for x in self.leafs) or "-",
            "leaffaces": ",".join(f"{x.firstleafface}:{x.numleaffaces}" for x in self.leafs) or "-",
            "nodeplanes": ",".join(str(x.planenum) for x in self.nodes) or "-",
            "nodefaces": ",".join(f"{x.firstface}:{x.numfaces}" for x in self.nodes) or "-",
            "models": ",".join(f"{m.headnode}:{m.firstface}:{m.numfaces}" for m in self.models) or "-",
            "marksurfaces": ",".join(str(x) for x in self.leaffaces) or "-",
            "visofs": ",".join(self.vis_offsets()) or "-",
            "lightgrid": self.lightgrid_text(),
        }

    def face_samples(self, face: int, lightsize: int) -> str:
        """the offset of a face's samples in the lighting (lightsize bytes) as the renderer keeps it, "-" for none"""
        f = self.faces[face]
        if f.lightofs == -1 or not lightsize:
            return "-"
        if self.texinfo[f.texinfo].flags & SURF_NOLIGHTMAP:  # a surface without a lightmap: when the offset is inside
            return str(f.lightofs) if 0 <= f.lightofs <= lightsize else "-"
        return str(f.lightofs)

    def fine_frames(self, cvars: Mapping[str, str] | None = None) -> dict[int, FineFrame]:
        """the faces that take their fine lightmap (formats/bspx.py fine_face), by face number, with its frame: none
        when r_finelightmaps is 0 in the case's cvars, or the BSPX directory has no DECOUPLED_LM lump (the first entry
        of the name is the lump) of one record for each face; the page is the test OpenGL's (MAX_DRIVER_TEXTURE)"""
        lump = next((data for name, data in self.bspx or () if name == DLM_NAME), None)
        records = None if lump is None else fine_records(lump, len(self.faces))
        if records is None or float((cvars or {}).get("r_finelightmaps", "1")) == 0:
            return {}
        lightsize = len(self.lump_bytes(LUMP_LIGHTING))
        side = max_lightmap_side(MAX_DRIVER_TEXTURE)
        out = {}
        for i, rec in enumerate(records):
            no_lightmap = self.texinfo[self.faces[i].texinfo].flags & SURF_NOLIGHTMAP
            lit = not no_lightmap and self.face_samples(i, lightsize) != "-"
            frame, _ = fine_face(
                rec, lit=lit, nummaps=self.face_styles(i), lightsize=lightsize, points=self.face_vertices(i), side=side
            )
            if frame:
                out[i] = frame
        return out

    def lightgrid_text(self) -> str:
        """the light grid the renderer keeps: NODES:LEAFS:POINTS:ROOT (formats/bspx.py GridFacts) of the first
        LIGHTGRID_OCTREE lump of the BSPX directory, or "-" when there is none or the renderer ignores it"""
        lump = next((data for name, data in self.bspx or () if name == LGRID_NAME), None)
        facts = None if lump is None else lightgrid(lump)[0]
        return facts.text() if facts else "-"

    def cm_fields(self, data: bytes) -> dict[str, str]:
        """what the collision map loader (CM_LoadMap) reports for this map, as the file `data` holds it: the counts of
        the lumps it reads, the clusters its leafs use, the file's block checksum, the entity string (cut at its first
        zero byte) as a length and the start of its SHA-256"""
        entities = self.lump_bytes(LUMP_ENTITIES).split(b"\0")[0]
        return {
            "numtexinfo": str(self.count(LUMP_TEXINFO)),
            "numplanes": str(self.count(LUMP_PLANES)),
            "numbrushsides": str(self.count(LUMP_BRUSHSIDES)),
            "numbrushes": str(self.count(LUMP_BRUSHES)),
            "numleafbrushes": str(self.count(LUMP_LEAFBRUSHES)),
            "numareaportals": str(self.count(LUMP_AREAPORTALS)),
            "numareas": str(self.count(LUMP_AREAS)),
            "numvisibility": str(self.count(LUMP_VISIBILITY)),
            "numleafs": str(self.count(LUMP_LEAFS)),
            "numclusters": str(max([0] + [leaf.cluster + 1 for leaf in self.leafs])),
            "numnodes": str(self.count(LUMP_NODES)),
            "numcmodels": str(self.count(LUMP_MODELS)),
            "checksum": str(block_checksum(data)),
            "entlen": str(len(entities)),
            "entsha": hashlib.sha256(entities).hexdigest()[:16],
        }


def plane_text(p: Plane) -> str:
    """a plane as kploader reports it: the bits of the normal and the distance, the type, the sign bits"""
    bits = [struct.unpack("<I", struct.pack("<f", v))[0] for v in (*p.normal, p.dist)]
    signbits = sum(1 << j for j, v in enumerate(p.normal) if v < 0)
    return (
        ":".join(f"{b:08x}" for b in bits) + f":{p.type & 0xFF}:{signbits}"
    )  # the renderer keeps a plane's type in a byte


def _entries(data: bytes) -> list[tuple[int, int]]:
    """each lump's offset and length, as the header gives them"""
    return [(lump.fileofs, lump.filelen) for lump in dheader_t.parse(data[:HEADER_SIZE]).lumps]


def parse(data: bytes) -> Bsp:
    """a map file into a Bsp, with the file's layout; a lump that is not a whole number of records is kept raw"""
    if len(data) < HEADER_SIZE:
        msg = f"{len(data)} bytes is shorter than a map's header ({HEADER_SIZE})"
        raise FormatError(msg)
    header = dheader_t.parse(data[:HEADER_SIZE])
    entries = _entries(data)
    records = "QBSP" if header.ident == QBSP_IDENT else "IBSP"
    layout = read_layout(data, HEADER_SIZE, entries)
    b = Bsp(ident=header.ident, version=header.version, layout=layout, records=records)
    for i, (ofs, length) in enumerate(entries):
        chunk = data[ofs : ofs + length]
        codec = CODECS[records][i]
        if codec is None:
            setattr(b, LUMP_NAMES[i], chunk)
        elif length % item_size(i, records):
            b.raw[i] = chunk
        else:
            setattr(b, LUMP_NAMES[i], codec.parse(chunk))
    return b


def minimal(*, lit: bool = False) -> Bsp:
    """the smallest map both loaders take: a 64-unit square floor face on the plane z = 0 (with its opposite plane),
    one node with the empty leaf in front and the solid leaf 0 behind, the world model, one texinfo, one brush (no
    sides) in the solid leaf, one area, no visibility. lit: the face has a lightmap of style 0 (else no lighting)"""
    b = Bsp(entities=b'{\n"classname" "worldspawn"\n}\n\0')
    b.planes = [Plane([0.0, 0.0, 1.0], 0.0, PLANE_Z), Plane([0.0, 0.0, -1.0], 0.0, PLANE_Z)]
    b.vertexes = [Vertex([x, y, 0.0]) for x, y in ((0.0, 0.0), (0.0, 64.0), (64.0, 64.0), (64.0, 0.0))]
    b.edges = [Edge([0, 0]), Edge([0, 1]), Edge([1, 2]), Edge([2, 3]), Edge([3, 0])]
    b.surfedges = [1, 2, 3, 4]
    b.texinfo = [Texinfo([[1.0, 0.0, 0.0, 0.0], [0.0, -1.0, 0.0, 0.0]], 0, 0, texname("gen/floor"), -1)]
    styles = [0, STYLE_NONE, STYLE_NONE, STYLE_NONE] if lit else [STYLE_NONE] * MAXLIGHTMAPS
    b.faces = [Face(0, 0, 0, 4, 0, styles, 0 if lit else -1)]
    if lit:
        b.lighting = bytes([128]) * b.face_lightmap_bytes(0)
    b.nodes = [Node(0, [-2, -1], [0, 0, 0], [64, 64, 0], 0, 1)]
    b.leafs = [
        Leaf(CONTENTS_SOLID, -1, 0, [0, 0, 0], [0, 0, 0], 0, 0, 0, 1),
        Leaf(0, -1, 0, [0, 0, 0], [64, 64, 0], 0, 1, 0, 0),
    ]
    b.leaffaces = [0]
    b.leafbrushes = [0]
    b.brushes = [Brush(0, 0, CONTENTS_SOLID)]
    b.models = [Model([0.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 0.0, 0.0], 0, 0, 1)]
    b.areas = [Area(0, 0)]
    return b


# ---- builders: faces with chosen extents, texinfo chains, lighting, visibility, node trees ----


def bare() -> Bsp:
    """minimal() without faces: no face, texinfo or marksurface, and nothing that refers to one"""
    b = minimal()
    b.faces, b.texinfo, b.leaffaces = [], [], []
    b.leafs[1].numleaffaces = 0
    b.nodes[0].numfaces = 0
    b.models[0].numfaces = 0
    return b


def add_texinfo(
    b: Bsp,
    name: str = "gen/floor",
    *,
    flags: int = 0,
    chain: int = -1,
    vecs: list[list[float]] | None = None,
) -> int:
    """a texinfo (by default the texture axes of minimal(): one texel to a unit); chain: its nexttexinfo; its index"""
    axes = vecs or [[1.0, 0.0, 0.0, 0.0], [0.0, -1.0, 0.0, 0.0]]
    b.texinfo.append(Texinfo(axes, flags, 0, texname(name), chain))
    return len(b.texinfo) - 1


def add_polygon(
    b: Bsp,
    points: list[list[float]],
    *,
    texinfo: int = 0,
    plane: int = 0,
    side: int = 0,
    styles: list[int] | None = None,
    lightofs: int = -1,
) -> int:
    """a face on new vertices (one edge from each to the next, the last back to the first); its index. The lighting
    is not touched: pack_lighting() sizes it"""
    first_vertex, first_edge = len(b.vertexes), len(b.edges)
    n = len(points)
    b.vertexes += [Vertex(list(p)) for p in points]
    b.edges += [Edge([first_vertex + i, first_vertex + (i + 1) % n]) for i in range(n)]
    first_surfedge = len(b.surfedges)
    b.surfedges += range(first_edge, first_edge + n)
    b.faces.append(Face(plane, side, first_surfedge, n, texinfo, styles or [0] + [STYLE_NONE] * 3, lightofs))
    return len(b.faces) - 1


def add_quad(b: Bsp, s: int, t: int, *, texinfo: int = 0, styles: list[int] | None = None, lightofs: int = -1) -> int:
    """a face on the plane z = 0 whose lightmap is s by t luxels under the texture axes of minimal() (texinfo 0), or
    the texinfo given; the extents are checked against the format's own computation"""
    width, height = 16.0 * (s - 1), 16.0 * (t - 1)
    points = [[0.0, 0.0, 0.0], [0.0, height, 0.0], [width, height, 0.0], [width, 0.0, 0.0]]
    face = add_polygon(b, points, texinfo=texinfo, styles=styles, lightofs=lightofs)
    if b.texinfo[b.faces[face].texinfo].flags & SURF_NOLIGHTMAP:
        return face
    got = b.face_luxels(face)
    if got != (s, t):
        msg = f"the quad has {got} luxels, not {(s, t)}"
        raise FormatError(msg)
    return face


def add_ngon(b: Bsp, n: int, radius: float = 64.0, *, lightofs: int = -1) -> int:
    """a regular polygon of n edges on the plane z = 0; its face's index"""
    points = [[radius * math.cos(2 * math.pi * i / n), radius * math.sin(2 * math.pi * i / n), 0.0] for i in range(n)]
    return add_polygon(b, points, lightofs=lightofs)


def pack_lighting(b: Bsp, faces: list[int] | None = None, *, spare: int = 0) -> None:
    """the lighting of the faces given (every face with a lightmap by default): their lightmaps one after the other
    from offset 0, then `spare` bytes more; sets each face's offset and the lighting lump"""
    at = 0
    for i in range(len(b.faces)) if faces is None else faces:
        b.faces[i].lightofs = at
        at += b.face_lightmap_bytes(i)
    b.lighting = bytes([128]) * (at + spare)


def fill(b: Bsp, lump: int, count: int, record: object = None) -> None:
    """the lump of `count` records (a lump of numbers: numbers): its own, then copies of `record` (by default its last
    one), the same object each time, so that it is built once: a lump of more than 65,535 records, which the indexes of
    the QBSP layout reach, costs one record's build. FormatError for a lump of bytes, a lump kept raw, or a count below
    the records it has"""
    name = LUMP_NAMES[lump]
    items = getattr(b, name)
    if RECORDS[b.records][lump] is None or lump in b.raw or count < len(items):
        msg = f"lump {name} cannot be filled to {count} records"
        raise FormatError(msg)
    extra = items[-1] if record is None else record
    setattr(b, name, items + [extra] * (count - len(items)))


def bspx_directory(end: int, lumps: Sequence[tuple[bytes, bytes]]) -> bytes:
    """what a file whose lumps end at offset `end` has after them to hold a BSPX directory of these (name, data) lumps:
    zero bytes up to a multiple of 4, the four bytes BSPX, the count, an entry for each lump (its name zero-padded to
    BSPX_NAMELEN bytes, its offset, its length), then the lumps' data, each from a multiple of 4"""
    start = end + -end % 4
    at = start + 8 + (BSPX_NAMELEN + 8) * len(lumps)
    entries, data = b"", b""
    for name, blob in lumps:
        if len(name) > BSPX_NAMELEN:
            msg = f"BSPX lump name {name!r} is longer than {BSPX_NAMELEN} bytes"
            raise FormatError(msg)
        entries += name.ljust(BSPX_NAMELEN, b"\0") + struct.pack("<ii", at + len(data), len(blob))
        data += blob + bytes(-len(blob) % 4)
    return bytes(start - end) + b"BSPX" + struct.pack("<i", len(lumps)) + entries + data


def bspx_lumps(data: bytes) -> list[tuple[bytes, bytes]] | None:
    """the (name, data) lumps of the BSPX directory after a map file's lumps, when the bytes after the lump that ends
    last are what bspx_directory() writes for them; else None (no directory, a damaged one, or one laid out another
    way)"""
    inside = [ofs + length for ofs, length in _entries(data) if ofs >= 0 and length >= 0 and ofs + length <= len(data)]
    end = max([HEADER_SIZE, *inside])
    start = end + -end % 4
    if data[start : start + 4] != b"BSPX" or len(data) < start + 8:
        return None
    count = struct.unpack_from("<i", data, start + 4)[0]
    if not 0 <= count <= (len(data) - start - 8) // (BSPX_NAMELEN + 8):
        return None
    lumps = []
    for k in range(count):
        at = start + 8 + (BSPX_NAMELEN + 8) * k
        ofs, length = struct.unpack_from("<ii", data, at + BSPX_NAMELEN)
        if ofs < 0 or length < 0 or ofs + length > len(data):
            return None
        lumps.append((data[at : at + BSPX_NAMELEN].rstrip(b"\0"), data[ofs : ofs + length]))
    return lumps if data[end:] == bspx_directory(end, lumps) else None


def visibility(clusters: int, *, data: bytes = b"\xff", offsets: list[tuple[int, int]] | None = None) -> bytes:
    """a visibility lump of `clusters` clusters: the count, a pair of offsets for each (all the start of `data`, which
    follows the table, unless `offsets` says), then the data"""
    table = 4 + 8 * clusters
    pairs = offsets or [(table, table)] * clusters
    return struct.pack("<i", clusters) + b"".join(struct.pack("<2i", *p) for p in pairs) + data


def leaf(contents: int = 0, *, cluster: int = -1, area: int = 0, faces: tuple[int, int] = (0, 0)) -> Leaf:
    """a leaf with no brushes"""
    return Leaf(contents, cluster, area, [0, 0, 0], [64, 64, 0], faces[0], faces[1], 0, 0)


def node_chain(b: Bsp, n: int) -> None:
    """the nodes and leafs of a tree of n nodes in a line: node i has node i + 1 and leaf i + 1 as its children, the
    last node two leafs; the deepest node has n - 1 ancestors. Leaf 0 stays the solid one, leaf 1 keeps the face"""
    b.nodes = [
        Node(0, [i + 1 if i + 1 < n else -2 - n, -2 - i], [0, 0, 0], [64, 64, 0], 0, 1 if i == 0 else 0)
        for i in range(n)
    ]
    b.leafs = [b.leafs[0], b.leafs[1]] + [leaf() for _ in range(n)]


# ---- the QBSP map layout: widen, narrow, and the check that a conversion loses nothing ----

# the seven lumps that widen: the struct format of each lump's record in the IBSP and the QBSP layout. lossless() reads
# the files' values with these, apart from the Construct records, and the selftest checks the records against them.
WIDENED = {
    LUMP_NODES: ("<3i6h2H", "<3i6f2I"),
    LUMP_FACES: ("<Hhihh4Bi", "<Iiiii4Bi"),
    LUMP_LEAFS: ("<ihh6hHHHH", "<3i6f4I"),
    LUMP_LEAFFACES: ("<H", "<I"),
    LUMP_LEAFBRUSHES: ("<H", "<I"),
    LUMP_EDGES: ("<HH", "<II"),
    LUMP_BRUSHSIDES: ("<Hh", "<Ii"),
}
UNCHANGED = tuple(i for i in range(HEADER_LUMPS) if i not in WIDENED)
NUMBER_LUMPS = (LUMP_LEAFFACES, LUMP_LEAFBRUSHES)  # the two widened lumps of plain numbers, not records
# the other five: the IBSP and the QBSP record
RECORD_PAIRS: dict[int, tuple[type[DataclassMixin], type[DataclassMixin]]] = {
    LUMP_NODES: (Node, QNode),
    LUMP_FACES: (Face, QFace),
    LUMP_LEAFS: (Leaf, QLeaf),
    LUMP_EDGES: (Edge, QEdge),
    LUMP_BRUSHSIDES: (Brushside, QBrushside),
}
# the fields of those records that are narrower in IBSP: u16 and s16 (unsigned and signed 16-bit numbers, which widen
# to 32 bits) and bound (a signed 16-bit number that becomes a float); the other fields have one width in both layouts
KINDS: dict[int, dict[str, str]] = {
    LUMP_NODES: {"mins": "bound", "maxs": "bound", "firstface": "u16", "numfaces": "u16"},
    LUMP_FACES: {"planenum": "u16", "side": "s16", "numedges": "s16", "texinfo": "s16"},
    LUMP_LEAFS: {
        "cluster": "s16",
        "area": "s16",
        "mins": "bound",
        "maxs": "bound",
        "firstleafface": "u16",
        "numleaffaces": "u16",
        "firstleafbrush": "u16",
        "numleafbrushes": "u16",
    },
    LUMP_EDGES: {"v": "u16"},
    LUMP_BRUSHSIDES: {"planenum": "u16", "texinfo": "s16"},
}
KIND_RANGES = {"u16": (0, 0xFFFF), "s16": (-0x8000, 0x7FFF), "bound": (-0x8000, 0x7FFF)}


R = TypeVar("R", bound=DataclassMixin)


def _fits(kind: str, value: float) -> bool:
    """an IBSP field of this kind can hold the value"""
    lo, hi = KIND_RANGES[kind]
    return lo <= value <= hi and (kind != "bound" or float(value).is_integer())


def _convert(record: DataclassMixin, target: type[R], kinds: Mapping[str, str], where: str, *, narrowing: bool) -> R:
    """a record as another class's, field by field (the fields have the same names); narrowing: each value must fit
    the IBSP field, or FormatError names it"""
    values = {}
    for f in fields(record):
        value = getattr(record, f.name)
        kind = kinds.get(f.name)
        many = isinstance(value, list)
        items = list(value) if many else [value]
        if kind is not None and narrowing:
            for k, v in enumerate(items):
                if not _fits(kind, v):
                    msg = f"{where}, field {f.name}{f'[{k}]' if many else ''}: {v} does not fit the IBSP field"
                    raise FormatError(msg)
            items = [int(v) for v in items]
        elif kind == "bound":
            items = [float(v) for v in items]
        values[f.name] = items if many else items[0]
    return target(**values)


def _start_twin(b: Bsp, into: str) -> Bsp:
    """a new container for the record set `into` ("IBSP" or "QBSP"; the map holds the other), with the lumps that keep
    their records (as the same objects: a container is not edited after it is made) and the BSPX directory (one in the
    trailing bytes as bspx_directory() writes it becomes the twin's bspx, so that the twin's build writes it again
    after its own lumps); FormatError when a widened lump is not whole records"""
    if b.records == into:
        msg = f"the map holds {into} records already"
        raise FormatError(msg)
    raw = sorted(set(b.raw) & set(WIDENED))
    if raw:
        msg = f"lump {LUMP_NAMES[raw[0]]} is not whole records: it has no {into} twin"
        raise FormatError(msg)
    c = Bsp(ident=QBSP_IDENT if into == "QBSP" else IDENT, version=b.version, layout=b.layout, records=into)
    c.bspx = b.bspx
    if b.bspx is None and b"BSPX" in b.layout.trailing[:8]:
        lumps = bspx_lumps(b.build())
        if lumps is not None:  # written again after the twin's lumps, so that its offsets are the twin's
            c.bspx, c.layout = lumps, replace(b.layout, trailing=b"")
    for lump in UNCHANGED:
        name = LUMP_NAMES[lump]
        setattr(c, name, getattr(b, name))
        if lump in b.raw:
            c.raw[lump] = b.raw[lump]
    return c


def widen(b: Bsp) -> Bsp:
    """an IBSP map as the QBSP map layout: the same values in the seven wider lumps, the other twelve as they are, the
    header's ident QBSP and the file's layout (order, alignment, gaps, trailing bytes; a BSPX directory as
    bspx_directory() writes it is written again after the wider lumps). FormatError for a widened lump
    that is not whole records and for a layout with lumps that share bytes or a lump at an offset the wider lumps would
    move (neither can have a twin; an empty lump at an offset inside the header, such as the (0, 0) of a lump a compiler
    left out, stays where it is)"""
    c = _start_twin(b, "QBSP")
    shared = sorted(lump for lump, ofs in b.layout.at.items() if b.lump_bytes(lump) or ofs >= HEADER_SIZE)
    if shared:
        msg = f"lumps {shared} share bytes: the map has no QBSP twin"
        raise FormatError(msg)
    for lump, (_, qbsp) in RECORD_PAIRS.items():
        name = LUMP_NAMES[lump]
        records = getattr(b, name)
        setattr(
            c, name, [_convert(r, qbsp, KINDS[lump], f"{name} {k}", narrowing=False) for k, r in enumerate(records)]
        )
    for lump in NUMBER_LUMPS:
        setattr(c, LUMP_NAMES[lump], list(getattr(b, LUMP_NAMES[lump])))
    return c


def narrow(b: Bsp) -> Bsp:
    """a QBSP map as IBSP, the inverse of widen(). FormatError names the lump, the record and the field of a value the
    IBSP field cannot hold (a bound that is not a whole number, an index above 65535, a signed value outside 16 bits),
    and a widened lump that is not whole records"""
    c = _start_twin(b, "IBSP")
    for lump, (ibsp, _) in RECORD_PAIRS.items():
        name = LUMP_NAMES[lump]
        records = getattr(b, name)
        setattr(c, name, [_convert(r, ibsp, KINDS[lump], f"{name} {k}", narrowing=True) for k, r in enumerate(records)])
    for lump in NUMBER_LUMPS:
        name = LUMP_NAMES[lump]
        for k, v in enumerate(getattr(b, name)):
            if not _fits("u16", v):
                msg = f"{name} {k}: {v} does not fit the IBSP field"
                raise FormatError(msg)
        setattr(c, name, list(getattr(b, name)))
    return c


def twin(ibsp: bytes) -> bytes:
    """the QBSP twin of an IBSP map file: widen() of it, built"""
    return widen(parse(ibsp)).build()


def _lumps(data: bytes) -> list[bytes]:
    """a file's lumps, cut where its header says"""
    return [data[ofs : ofs + length] for ofs, length in _entries(data)]


def _values_differ(lump: int, old: bytes, new: bytes) -> str:
    """the first record whose values differ between an IBSP lump and its widened one (read with the lump's struct
    formats; a 16-bit bound equals the float it became), or the counts when they differ; empty when all are equal"""
    old_fmt, new_fmt = WIDENED[lump]
    old_size, new_size = struct.calcsize(old_fmt), struct.calcsize(new_fmt)
    if len(old) % old_size or len(new) % new_size or len(old) // old_size != len(new) // new_size:
        return f"{len(old)} bytes of {old_size}-byte records became {len(new)} bytes of {new_size}-byte ones"
    for k in range(len(old) // old_size):
        want = struct.unpack_from(old_fmt, old, k * old_size)
        got = struct.unpack_from(new_fmt, new, k * new_size)
        if want != got:
            return f"record {k} is {got}, the map's is {want}"
    return ""


def lossless(ibsp: bytes, qbsp: bytes) -> list[str]:
    """what keeps a QBSP file from being the lossless twin of an IBSP map file (empty: it is one): every value of the
    seven widened lumps, read from both files with WIDENED's formats (apart from the Construct records, so that a
    record whose fields are in the wrong order shows), and narrow() of it builds the map byte for byte, which covers
    the header, the layout and the twelve unchanged lumps"""
    try:
        q = parse(qbsp)
    except FormatError as e:
        return [f"parse() refuses it: {e}"]
    old, new = _lumps(ibsp), _lumps(qbsp)
    differ = {lump: _values_differ(lump, old[lump], new[lump]) for lump in WIDENED}
    problems = [f"lump {LUMP_NAMES[lump]}: {message}" for lump, message in differ.items() if message]
    try:
        if narrow(q).build() != ibsp:
            problems.append("narrow() of it does not build the map")
    except FormatError as e:
        problems.append(f"narrow() refuses it: {e}")
    return problems


def extremes() -> Bsp:
    """a map (it need not load) with a record of each widened lump for each boundary value of each narrower field, the
    other fields zero: 0, 1, 32767, 32768 and 65535 for an unsigned field, -32768, -1, 0 and 32767 for a signed one and
    a bound"""
    unsigned, signed = (0, 1, 0x7FFF, 0x8000, 0xFFFF), (-0x8000, -1, 0, 0x7FFF)
    values = {"u16": unsigned, "s16": signed, "bound": signed}
    b = Bsp()
    for lump, (ibsp, _) in RECORD_PAIRS.items():
        item = DataclassStruct(ibsp)
        records = getattr(b, LUMP_NAMES[lump])
        for name, kind in KINDS[lump].items():
            zero = getattr(item.parse(bytes(item.sizeof())), name)
            width = len(zero) if isinstance(zero, list) else 0
            for v in values[kind]:
                for k in range(max(width, 1)):
                    r = item.parse(bytes(item.sizeof()))
                    if width:
                        getattr(r, name)[k] = v
                    else:
                        setattr(r, name, v)
                    records.append(r)
    b.leaffaces = list(unsigned)
    b.leafbrushes = list(unsigned)
    return b
