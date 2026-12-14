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
"""alias.py: the alias model formats, MD2 (IDP2, version 8) and Kingpin's MDX (IDPX, version 4): the headers and
records as qcommon/qfiles.h has them (the Construct structs are named as the C structs, their fields as the C fields),
an Alias container with a list per section, its builder and parser, the smallest model the renderer's loader takes, and
the values the loader computes from a model."""

import struct
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field
from typing import Any

from construct import Array, Bytes, Construct, Float32l, GreedyRange, Int8ul, Int16sl, Int32sl, Int32ul
from construct_typed import DataclassMixin, DataclassStruct, csfield

from loaders.formats.common import FormatError, Layout, f32, place, read_layout

MD2_IDENT, MD2_VERSION = b"IDP2", 8
MDX_IDENT, MDX_VERSION = b"IDPX", 4
MAX_SKINNAME = 64
MAX_VERTS = 2048  # vertices in a model's frame
MAX_MD2SKINS = 64
RM_MAX_FRAMES = 1024
MAX_LBM_HEIGHT = 480  # a skin taller than this is refused
HUNK_BLOCK = 0x200000  # the largest ofs_end: a model's hunk block
MDL_HEADER_SIZE, MDX_HEADER_SIZE = 68, 92
FRAME_HEADER_SIZE = 40  # scale, translate, name
MAX_RENDER_VERTS = 65535
OBJECT_BITS = 32  # an object number of this or more is beyond the hide mask
# the notes the loader makes about a model (RM_NOTE_* of ref_gl/gl_rmodel.h)
NOTE_SHORTFILE, NOTE_OUTSIDE, NOTE_BADSECTION, NOTE_MAXOBJ, NOTE_OBJ32, NOTE_DEFINDEX = (
    0x01,
    0x02,
    0x04,
    0x08,
    0x10,
    0x20,
)
LD_MAX_GROUP = 1 << 20  # vertices in one command group

# the header fields in file order (after the ident and the version)
MD2_FIELDS = (
    "skinwidth",
    "skinheight",
    "framesize",
    "num_skins",
    "num_xyz",
    "num_st",
    "num_tris",
    "num_glcmds",
    "num_frames",
    "ofs_skins",
    "ofs_st",
    "ofs_tris",
    "ofs_frames",
    "ofs_glcmds",
    "ofs_end",
)
MDX_FIELDS = (
    "skinwidth",
    "skinheight",
    "framesize",
    "num_skins",
    "num_xyz",
    "num_tris",
    "num_glcmds",
    "num_frames",
    "num_sfxdefines",
    "num_sfxentries",
    "num_subobjects",
    "ofs_skins",
    "ofs_tris",
    "ofs_frames",
    "ofs_glcmds",
    "ofs_vertexinfo",
    "ofs_sfxdefines",
    "ofs_sfxentries",
    "ofs_bboxframes",
    "ofs_dist",
    "ofs_end",
)

# the sections, in the order build() writes them by default (the index into a Layout)
SEC_SKINS, SEC_ST, SEC_TRIS, SEC_FRAMES, SEC_GLCMDS, SEC_VERTEXINFO, SEC_SFXDEFINES, SEC_SFXENTRIES, SEC_BBOX = range(9)
SECTIONS = 9


# ---- the records ----


@dataclass
class Trivertx(DataclassMixin):
    v: list[int] = csfield(Array(3, Int8ul))
    lightnormalindex: int = csfield(Int8ul)


@dataclass
class Stvert(DataclassMixin):
    s: int = csfield(Int16sl)
    t: int = csfield(Int16sl)


@dataclass
class Triangle(DataclassMixin):
    index_xyz: list[int] = csfield(Array(3, Int16sl))
    index_st: list[int] = csfield(Array(3, Int16sl))


@dataclass
class Sfxdef(DataclassMixin):
    type: int = csfield(Int32sl)
    flags: int = csfield(Int32sl)
    mode: int = csfield(Int32sl)
    speed: int = csfield(Int32sl)
    offset: float = csfield(Float32l)
    timing: int = csfield(Int32sl)
    chance: float = csfield(Float32l)
    alpha0: float = csfield(Float32l)
    alpha1: float = csfield(Float32l)
    fade: float = csfield(Float32l)
    life: float = csfield(Float32l)
    life_var: float = csfield(Float32l)
    w0: float = csfield(Float32l)
    w1: float = csfield(Float32l)
    h0: float = csfield(Float32l)
    h1: float = csfield(Float32l)
    size_var: float = csfield(Float32l)


@dataclass
class Sfxentry(DataclassMixin):
    vertex: int = csfield(Int32sl)
    define: int = csfield(Int32sl)
    kind: int = csfield(Int32sl)
    framemask: bytes = csfield(Bytes(128))


@dataclass
class Bbox(DataclassMixin):
    mins: list[float] = csfield(Array(3, Float32l))
    maxs: list[float] = csfield(Array(3, Float32l))


dtrivertx_t = DataclassStruct(Trivertx)
dstvert_t = DataclassStruct(Stvert)
dtriangle_t = DataclassStruct(Triangle)
sfxdef_t = DataclassStruct(Sfxdef)
sfxentry_t = DataclassStruct(Sfxentry)
dmdxbbox_t = DataclassStruct(Bbox)

# what each section's record is (the skins, the command words and the vertex info are bytes and words)
SECTION_ITEMS: "tuple[Construct[Any, Any] | None, ...]" = (
    None,
    dstvert_t,
    dtriangle_t,
    None,
    Int32sl,
    Int32ul,
    sfxdef_t,
    sfxentry_t,
    dmdxbbox_t,
)
SFXDEF_SIZE, SFXENTRY_SIZE, BBOX_SIZE = 0x44, 0x8C, 24
FRAMEMASK_BYTES = 128


@dataclass
class Frame:
    """one frame: the box (scale, translate), its name, the vertices, and the bytes after them (the fractions of an HD
    frame, or padding)"""

    scale: tuple[float, float, float] = (1.0, 1.0, 1.0)
    translate: tuple[float, float, float] = (0.0, 0.0, 0.0)
    name: bytes = b"frame00"
    verts: list[Trivertx] = field(default_factory=list)
    extra: bytes = b""

    def to_bytes(self) -> bytes:
        head = struct.pack("<6f", *self.scale, *self.translate) + self.name.ljust(16, b"\0")[:16]
        return head + b"".join(bytes(dtrivertx_t.build(v)) for v in self.verts) + self.extra


@dataclass
class Group:
    """one command of the list: a strip or a fan of vertices (s, t, index into the frame's vertices) and, in an MDX,
    the sub-object the vertices belong to"""

    verts: list[tuple[float, float, int]]
    fan: bool = False
    obj: int = 0


def glcmd_words(groups: Sequence[Group], *, mdx: bool) -> list[int]:
    """the command list as 32-bit words: a count (negative for a fan), in an MDX the object, then 3 words a vertex,
    and the final 0"""
    out: list[int] = []
    for g in groups:
        out.append(-len(g.verts) if g.fan else len(g.verts))
        if mdx:
            out.append(g.obj)
        for s, t, idx in g.verts:
            out += [struct.unpack("<i", struct.pack("<f", s))[0], struct.unpack("<i", struct.pack("<f", t))[0], idx]
    out.append(0)
    return out


def skin(name: str) -> bytes:
    """a skin's field: the name, zero-padded to 64 bytes"""
    raw = name.encode("latin-1")
    if len(raw) > MAX_SKINNAME:
        msg = f"skin name {name!r} is longer than {MAX_SKINNAME} bytes"
        raise FormatError(msg)
    return raw.ljust(MAX_SKINNAME, b"\0")


def c_string(raw: bytes) -> str:
    """the text of a field up to its first zero byte"""
    return raw.split(b"\0", 1)[0].decode("latin-1")


# ---- the model ----


@dataclass
class Alias:
    """a model: the ident and version, a list per section (skins as 64-byte fields, command words), the sections'
    layout, and header: values written over the ones build() derives (counts from the lists, offsets from the layout,
    ofs_end the file's length; the sections of an MD2 are skins, st, tris, frames, glcmds; an MDX has no st and has
    the vertex info, effect definitions, effect entries and boxes after them)"""

    mdx: bool = False
    ident: bytes = b""
    version: int = 0
    skinwidth: int = 64
    skinheight: int = 64
    skins: list[bytes] = field(default_factory=list)
    st: list[Stvert] = field(default_factory=list)
    tris: list[Triangle] = field(default_factory=list)
    frames: list[Frame] = field(default_factory=list)
    glcmds: list[int] = field(default_factory=list)
    vertexinfo: list[int] = field(default_factory=list)
    sfxdefines: list[Sfxdef] = field(default_factory=list)
    sfxentries: list[Sfxentry] = field(default_factory=list)
    bboxes: list[Bbox] = field(default_factory=list)
    header: dict[str, int] = field(default_factory=dict)
    raw: dict[int, bytes] = field(default_factory=dict)
    layout: Layout = field(default_factory=Layout)

    def __post_init__(self) -> None:
        if not self.ident:
            self.ident = MDX_IDENT if self.mdx else MD2_IDENT
        if not self.version:
            self.version = MDX_VERSION if self.mdx else MD2_VERSION

    @property
    def num_xyz(self) -> int:
        return len(self.frames[0].verts) if self.frames else 0

    @property
    def hdr_fields(self) -> tuple[str, ...]:
        return MDX_FIELDS if self.mdx else MD2_FIELDS

    @property
    def hdr_size(self) -> int:
        return MDX_HEADER_SIZE if self.mdx else MDL_HEADER_SIZE

    def section_bytes(self, sec: int) -> bytes:
        """a section's contents as the file holds them (raw: bytes given for it instead)"""
        if sec in self.raw:
            return self.raw[sec]
        if sec == SEC_SKINS:
            return b"".join(self.skins)
        if sec == SEC_FRAMES:
            return b"".join(f.to_bytes() for f in self.frames)
        if sec == SEC_GLCMDS:
            return bytes(GreedyRange(Int32sl).build(self.glcmds))
        item = SECTION_ITEMS[sec]
        assert item is not None  # noqa: S101 (a section of records)
        records: dict[int, list[Any]] = {
            SEC_ST: self.st,
            SEC_TRIS: self.tris,
            SEC_VERTEXINFO: self.vertexinfo,
            SEC_SFXDEFINES: self.sfxdefines,
            SEC_SFXENTRIES: self.sfxentries,
            SEC_BBOX: self.bboxes,
        }
        return bytes(GreedyRange(item).build(records[sec]))

    def derived_header(self, entries: Sequence[tuple[int, int]], size: int) -> dict[str, int]:
        """the header values the lists and the layout give (framesize from the first frame, ofs_end the file's end)"""
        framesize = FRAME_HEADER_SIZE + 4 * self.num_xyz
        if self.frames:
            framesize = len(self.frames[0].to_bytes())
        return {
            "skinwidth": self.skinwidth,
            "skinheight": self.skinheight,
            "framesize": framesize,
            "num_skins": len(self.skins),
            "num_xyz": self.num_xyz,
            "num_st": len(self.st),
            "num_tris": len(self.tris),
            "num_glcmds": len(self.glcmds),
            "num_frames": len(self.frames),
            "num_sfxdefines": len(self.sfxdefines),
            "num_sfxentries": len(self.sfxentries),
            "num_subobjects": len(self.bboxes) // len(self.frames) if self.bboxes and self.frames else 0,
            "ofs_skins": entries[SEC_SKINS][0],
            "ofs_st": entries[SEC_ST][0],
            "ofs_tris": entries[SEC_TRIS][0],
            "ofs_frames": entries[SEC_FRAMES][0],
            "ofs_glcmds": entries[SEC_GLCMDS][0],
            "ofs_vertexinfo": entries[SEC_VERTEXINFO][0],
            "ofs_sfxdefines": entries[SEC_SFXDEFINES][0],
            "ofs_sfxentries": entries[SEC_SFXENTRIES][0],
            "ofs_bboxframes": entries[SEC_BBOX][0],
            "ofs_dist": 0,
            "ofs_end": size,
        }

    def build(self, layout: Layout | None = None, header: Mapping[str, int] | None = None) -> bytes:
        """the file: header, then the sections placed by the layout (this container's own by default); header values
        given here, and the container's, are written over the derived ones"""
        layout = layout or self.layout
        sections = [b""] * SECTIONS
        for sec in range(SECTIONS):
            if self.mdx and sec == SEC_ST:
                continue
            if not self.mdx and sec >= SEC_VERTEXINFO:
                continue
            sections[sec] = self.section_bytes(sec)
        body, entries = place(self.hdr_size, sections, layout)
        values = self.derived_header(entries, len(body)) | self.header | dict(header or {})
        words = [values[k] for k in self.hdr_fields]
        head = self.ident + struct.pack("<i", self.version) + struct.pack(f"<{len(words)}i", *words)
        body[: self.hdr_size] = head
        return bytes(body)

    # ---- what a loader computes from a model ----

    def render_fields(self) -> dict[str, str]:
        """the values the renderer's loader reports for this model, as kploader writes them: the counts, the welded
        render vertices and the triangles of the command list (a group with a vertex outside the model is left out),
        the skin names, the pictures asked for, the effects"""
        out: dict[str, str] = {
            "kind": "mdx" if self.mdx else "md2",
            "numframes": str(len(self.frames)),
            "numposeverts": str(self.num_xyz),
            "numtris": str(len(self.tris)),
            "numobjects": str(len(self.bboxes) // max(1, len(self.frames)) if self.mdx else 0),
            "framenames": ",".join(quote(c_string(f.name)) for f in self.frames),
        }
        out.update(self.mesh_fields())
        out["hdpos"] = self.hd_positions()
        out["notes"] = f"{self.notes():x}"
        names = [c_string(s) for s in self.skins]
        out["skinnames"] = ",".join(quote(n) for n in names) or "-"
        out["asked"] = ",".join(quote(n) for n in asked_images(names)) or "-"
        if self.mdx:
            out.update(self.effect_fields())
        else:
            out.update({"numemitterdefs": "0", "numemitters": "0", "droppedemitters": "0"})
        return out

    def notes(self) -> int:
        """the loader's notes about the model that follow from its lists: an object the header does not count
        (RM_NOTE_MAXOBJ, 0x08), an object number of 32 or more (0x10), an effect entry whose definition is not in the
        table (0x20)"""
        groups, _ = walk(self.glcmds, mdx=self.mdx)
        maxobj = max((g.obj for g in groups), default=-1)
        notes = 0
        if self.mdx and maxobj >= len(self.bboxes) // max(1, len(self.frames)):
            notes |= NOTE_MAXOBJ
        if maxobj >= OBJECT_BITS:
            notes |= NOTE_OBJ32
        if any(e.kind in (0, 1) and not 0 <= e.define < len(self.sfxdefines) for e in self.sfxentries):
            notes |= NOTE_DEFINDEX
        return notes

    def hd_positions(self) -> str:
        """the first frame's positions of an HD model (the bytes with a signed fraction of 1/256 each; frames of
        40 + 7 * vertices bytes), for the first 8 vertices; - for a model of any other frame size"""
        n = self.num_xyz
        if not self.frames or len(self.frames[0].to_bytes()) != FRAME_HEADER_SIZE + 7 * n:
            return "-"
        fr = self.frames[0]
        out = []
        for v in range(min(n, 8)):
            pos = []
            for k in range(3):
                frac = struct.unpack("b", fr.extra[3 * v + k : 3 * v + k + 1])[0]
                pos.append(f"{min(255.0, max(0.0, fr.verts[v].v[k] + frac / 256.0)):.8f}")
            out.append(":".join(pos))
        return ",".join(out) or "-"

    def mesh_fields(self) -> dict[str, str]:
        """the render vertices (a vertex of the model with the s and t of a command's vertex, welded when all three
        are the same), the triangles and the runs of one object that a command list gives"""
        groups, _ = walk(self.glcmds, mdx=self.mdx)
        verts: list[tuple[int, int, int]] = []
        index: dict[tuple[int, int, int], int] = {}
        indexes: list[int] = []
        meshes: list[list[int]] = []  # object, first index, number of indexes
        dropped = 0
        for g in groups:
            if any(not 0 <= idx < self.num_xyz for _, _, idx in g.verts):
                dropped += 1
                continue
            ids = []
            for s, t, idx in g.verts:
                key = (idx, f32_bits(s), f32_bits(t))
                if key not in index:
                    index[key] = len(verts)
                    verts.append(key)
                ids.append(index[key])
            if len(ids) < 3:  # noqa: PLR2004 (a triangle)
                continue
            if not meshes or meshes[-1][0] != g.obj:
                meshes.append([g.obj, len(indexes), 0])
            for k in range(2, len(ids)):
                if g.fan:
                    tri = [ids[0], ids[k - 1], ids[k]]
                elif (k - 2) & 1:
                    tri = [ids[k - 1], ids[k - 2], ids[k]]
                else:
                    tri = [ids[k - 2], ids[k - 1], ids[k]]
                indexes += tri
                meshes[-1][2] += 3
        return {
            "numverts": str(len(verts)),
            "numindexes": str(len(indexes)),
            "nummeshes": str(len(meshes)),
            "droppedgroups": str(dropped),
            "verts": ",".join(f"{p}:{s:08x}:{t:08x}" for p, s, t in verts) or "-",
            "indexes": ",".join(map(str, indexes)) or "-",
            "meshes": ",".join(f"{o}:{first}:{n}" for o, first, n in meshes) or "-",
        }

    def effect_fields(self) -> dict[str, str]:
        """the effect entries that stay (a vertex or a triangle of the model, a definition of the table)"""
        kept: list[str] = []
        dropped = 0
        for i, e in enumerate(self.sfxentries):
            ok = e.kind in (0, 1) and 0 <= e.define < len(self.sfxdefines)
            if ok and e.kind == 0:
                ok = 0 <= e.vertex < self.num_xyz
            elif ok:
                ok = 0 <= e.vertex < len(self.tris) and all(
                    0 <= v < self.num_xyz for v in self.tris[e.vertex].index_xyz
                )
            if ok:
                kept.append(f"{i}:{e.kind}:{e.vertex}:{e.define}")
            else:
                dropped += 1
        return {
            "numemitterdefs": str(len(self.sfxdefines)),
            "numemitters": str(len(kept)),
            "droppedemitters": str(dropped),
            "emitters": ",".join(kept) or "-",
            "vertinfo": ",".join(str(v) for v in self.vertexinfo) or "-",
        }


def f32_bits(x: float) -> int:
    """the bits of a C float"""
    return int(struct.unpack("<I", struct.pack("<f", x))[0])


def quote(name: str) -> str:
    """a name as a result line holds it: no spaces, commas or percent signs (each such byte, and each byte outside
    ASCII, as %XX); the empty name is %"""
    return "".join(c if (c.isalnum() and c.isascii()) or c in "_./-" else f"%{ord(c):02x}" for c in name) or "%"


def asked_images(names: Sequence[str]) -> list[str]:
    """the skin pictures the renderer asks the file system for: a name of five characters or more that ends in .tga
    or .pcx, in lower case, each once, in the order asked"""
    out: list[str] = []
    for n in names:
        low = n.lower()
        if len(low) >= 5 and low[-4:] in (".tga", ".pcx") and low not in out:  # noqa: PLR2004
            out.append(low)
    return out


def walk(words: Sequence[int], *, mdx: bool) -> tuple[list[Group], bool]:
    """the groups of a command list (words beyond its end are 0): until a count of 0; True when a group is longer than
    the loader walks (the list is then cut there)"""
    pos = 0
    out: list[Group] = []

    def word(i: int) -> int:
        return words[i] if 0 <= i < len(words) else 0

    while True:
        count = word(pos)
        pos += 1
        if count == 0:
            return out, False
        n = abs(count)
        obj = 0
        if mdx:
            obj = word(pos)
            pos += 1
        if n > LD_MAX_GROUP:
            return out, True
        verts = []
        for k in range(n):
            s = struct.unpack("<f", struct.pack("<i", word(pos + 3 * k)))[0]
            t = struct.unpack("<f", struct.pack("<i", word(pos + 3 * k + 1)))[0]
            verts.append((s, t, word(pos + 3 * k + 2)))
        pos += 3 * n
        out.append(Group(verts, count < 0, obj))


# ---- parsing ----


def parse(data: bytes) -> Alias:
    """a model file read back into a container whose build() gives the file (header values that the lists and the layout
    do not give are kept in header)"""
    mdx = data[:4] == MDX_IDENT
    hdr_size = MDX_HEADER_SIZE if mdx else MDL_HEADER_SIZE
    if data[:4] not in (MD2_IDENT, MDX_IDENT) or len(data) < hdr_size:
        msg = "not a model: no IDP2 or IDPX header"
        raise FormatError(msg)
    fields = MDX_FIELDS if mdx else MD2_FIELDS
    version = struct.unpack_from("<i", data, 4)[0]
    values = dict(zip(fields, struct.unpack_from(f"<{len(fields)}i", data, 8), strict=True))
    m = Alias(mdx=mdx, ident=data[:4], version=version, skinwidth=values["skinwidth"], skinheight=values["skinheight"])
    xyz, nf, fs = values["num_xyz"], values["num_frames"], values["framesize"]
    spans = {
        SEC_SKINS: (values["ofs_skins"], values["num_skins"] * MAX_SKINNAME),
        SEC_TRIS: (values["ofs_tris"], values["num_tris"] * 12),
        SEC_FRAMES: (values["ofs_frames"], nf * fs),
        SEC_GLCMDS: (values["ofs_glcmds"], values["num_glcmds"] * 4),
    }
    if mdx:
        spans |= {
            SEC_VERTEXINFO: (values["ofs_vertexinfo"], xyz * 4),
            SEC_SFXDEFINES: (values["ofs_sfxdefines"], values["num_sfxdefines"] * SFXDEF_SIZE),
            SEC_SFXENTRIES: (values["ofs_sfxentries"], values["num_sfxentries"] * SFXENTRY_SIZE),
            SEC_BBOX: (values["ofs_bboxframes"], values["num_subobjects"] * nf * BBOX_SIZE),
        }
    else:
        spans[SEC_ST] = (values["ofs_st"], values["num_st"] * 4)
    entries = [spans.get(sec, (0, 0)) for sec in range(SECTIONS)]
    m.layout = read_layout(data, hdr_size, entries)
    take = {sec: data[o : o + n] for sec, (o, n) in spans.items()}
    m.skins = [take[SEC_SKINS][i : i + MAX_SKINNAME] for i in range(0, len(take[SEC_SKINS]), MAX_SKINNAME)]
    m.tris = list(GreedyRange(dtriangle_t).parse(take[SEC_TRIS]))
    m.glcmds = list(GreedyRange(Int32sl).parse(take[SEC_GLCMDS]))
    if not mdx:
        m.st = list(GreedyRange(dstvert_t).parse(take[SEC_ST]))
    for f in range(nf):
        raw = take[SEC_FRAMES][f * fs : (f + 1) * fs]
        if len(raw) < FRAME_HEADER_SIZE + 4 * xyz:
            msg = f"frame {f} is shorter than its {xyz} vertices"
            raise FormatError(msg)
        scale = struct.unpack_from("<3f", raw, 0)
        translate = struct.unpack_from("<3f", raw, 12)
        verts = list(Array(xyz, dtrivertx_t).parse(raw[FRAME_HEADER_SIZE : FRAME_HEADER_SIZE + 4 * xyz]))
        m.frames.append(
            Frame(
                scale,
                translate,
                raw[24:40].rstrip(b"\0") if b"\0" in raw[24:40] else raw[24:40],
                verts,
                raw[FRAME_HEADER_SIZE + 4 * xyz :],
            )
        )
    if mdx:
        m.vertexinfo = list(GreedyRange(Int32ul).parse(take[SEC_VERTEXINFO]))
        m.sfxdefines = list(GreedyRange(sfxdef_t).parse(take[SEC_SFXDEFINES]))
        m.sfxentries = list(GreedyRange(sfxentry_t).parse(take[SEC_SFXENTRIES]))
        m.bboxes = list(GreedyRange(dmdxbbox_t).parse(take[SEC_BBOX]))
    again = m.derived_header(entries, len(data))
    m.header = {k: v for k, v in values.items() if again[k] != v}
    return m


# ---- the smallest model ----


def minimal(
    *,
    mdx: bool = False,
    skins: Sequence[str] = ("models/gen/small.tga",),
    frames: int = 1,
    nverts: int = 3,
    objects: int = 1,
) -> Alias:
    """the smallest model the renderer takes: one triangle on the first three of nverts vertices (the vertices of a
    smaller model repeat the last), each frame the same, the skins given, and in an MDX a strip of three for each of
    the objects with their boxes in every frame"""
    m = Alias(mdx=mdx)
    m.skins = [skin(s) for s in skins]
    corners = [(0, 0, 0), (255, 0, 0), (0, 255, 0)]
    verts = [
        Trivertx(list(corners[i]) if i < len(corners) else [i % 256, (i * 7) % 256, (i * 13) % 256], i % 162)
        for i in range(nverts)
    ]
    for i in range(frames):
        m.frames.append(Frame((0.25, 0.25, 0.25), (-16.0, -16.0, -16.0), f"frame{i:02d}".encode(), list(verts)))
    last = nverts - 1
    corner = [0, min(1, last), min(2, last)]
    m.tris = [Triangle(corner, [0, 1, 2])]
    if not mdx:
        m.st = [Stvert(0, 0), Stvert(63, 0), Stvert(0, 63)]
    strip = [(0.0, 0.0, corner[0]), (1.0, 0.0, corner[1]), (0.0, 1.0, corner[2])]
    m.glcmds = glcmd_words([Group(strip, obj=o) for o in range(objects if mdx else 1)], mdx=mdx)
    if mdx:
        m.vertexinfo = [0] * nverts
        m.bboxes = [Bbox([-16.0, -16.0, -16.0], [f32(47.75), f32(-16.0), f32(-16.0)]) for _ in range(frames * objects)]
    return m
