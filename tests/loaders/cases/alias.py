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
"""alias.py: the MD2 and MDX models on the renderer's loader (R_RegisterModel): the file's length, ident and version,
the counts and offsets of the header, the sections (skins, triangles, frames, the command list), the effects and
sub-objects of an MDX, and what the loader makes of a damaged one."""

import struct
from collections.abc import Iterator, Mapping, Sequence

from loaders.cases import Case, Drop, Expect, Ok
from loaders.formats import alias
from loaders.formats.alias import Alias, Group, Sfxdef, Sfxentry, Stvert, Triangle
from loaders.formats.common import Layout

INT_MAX, INT_MIN = 2**31 - 1, -(2**31)
FIRST_BAD_ENTRY = 3  # the entries from here on name something that is not in the model
FRAMES_OF = {"md2": "numframes", "mdx": "numframes"}


def kind(m: Alias) -> str:
    return "mdx" if m.mdx else "md2"


def model(  # noqa: PLR0917 (a case is named, described and expected)
    name: str,
    part: str,
    doc: str,
    m: Alias,
    ref: Expect,
    was: str,
    *,
    layout: Layout | None = None,
    header: Mapping[str, int] | None = None,
    data: bytes | None = None,
    leaf: str = "",
    folder: str = "models/gen",
    why: str = "",
) -> Case:
    """a model file made from the container (a layout and header values may be written over it) and what the loader
    does with it"""
    body = m.build(layout, header) if data is None else data
    return Case(
        name,
        part,
        doc,
        body,
        ref,
        was,
        model=m,
        loader="model",
        folder=folder,
        ext=kind(m),
        leaf=leaf,
        why=why,
    )


def refused(  # noqa: PLR0917
    name: str,
    part: str,
    doc: str,
    m: Alias,
    msg: str,
    was: str,
    *,
    header: Mapping[str, int] | None = None,
    **kw: object,
) -> Case:
    return model(name, part, doc, m, Drop(msg), was, header=header, **kw)  # type: ignore[arg-type]


def both() -> Iterator[Alias]:
    yield alias.minimal(mdx=False)
    yield alias.minimal(mdx=True)


def ofs(data: bytes, field: str, *, mdx: bool) -> int:
    """a header value of a built file"""
    fields = alias.MDX_FIELDS if mdx else alias.MD2_FIELDS
    return int(struct.unpack_from("<i", data, 8 + 4 * fields.index(field))[0])


# ---- ALIAS-01 ----


def file_cases() -> Iterator[Case]:
    for m in both():
        k = kind(m)
        data = m.build()
        size = alias.MDX_HEADER_SIZE if m.mdx else alias.MDL_HEADER_SIZE
        yield model(f"alias.file.valid_{k}", "ALIAS-01", f"the smallest {k}", m, Ok(), "accept")
        for n in (0, 1, 3):
            yield model(
                f"alias.file.length_{n}_{k}",
                "ALIAS-01",
                f"the first {n} bytes of a {k}: shorter than its ident",
                m,
                Drop(r"unknown fileid"),
                "accept-unsafe",
                data=data[:n],
            )
        for n in (4, 7):
            yield model(
                f"alias.file.length_{n}_{k}",
                "ALIAS-01",
                f"the first {n} bytes of a {k}: the ident and no more",
                m,
                Drop(r"file shorter than 8 bytes"),
                "accept-unsafe",
                data=data[:n],
            )
        for n in (8, size - 1):
            yield model(
                f"alias.file.length_{n}_{k}",
                "ALIAS-01",
                f"the first {n} bytes of a {k}: shorter than its header",
                m,
                Drop(r"file shorter than the header"),
                "accept-unsafe",
                data=data[:n],
            )
        yield model(
            f"alias.file.header_only_{k}",
            "ALIAS-01",
            f"only the header of a {k}: its sections are past the end of the file and read as zeros",
            m,
            Ok(
                {
                    "numframes": "1",
                    "numverts": "0",
                    "numindexes": "0",
                    "nummeshes": "0",
                    "notes": "1",
                    "skinnames": "%",
                },
                derive=False,
            ),
            "accept-unsafe",
            data=data[:size],
        )
        for label, ident in (("zeros", bytes(4)), ("junk", b"XXXX"), ("ibsq", b"IBSQ")):
            yield model(
                f"alias.file.ident_{label}_{k}",
                "ALIAS-01",
                f"a {k} whose ident is {ident!r}",
                m,
                Drop(r"unknown fileid"),
                "drop",
                data=ident + data[4:],
            )
        versions = (0, 1, 7, 9, INT_MIN) if not m.mdx else (0, 3, 5, 8, INT_MAX)
        want = alias.MDX_VERSION if m.mdx else alias.MD2_VERSION
        for v in versions:
            tag = f"{v}".replace("-", "minus_")
            yield model(
                f"alias.file.version_{tag}_{k}",
                "ALIAS-01",
                f"a {k} of version {v}",
                m,
                Drop(rf"has wrong version number \({v} should be {want}\)"),
                "drop",
                data=data[:4] + struct.pack("<i", v) + data[8:],
            )


# ---- ALIAS-02, 03 ----


def count_cases() -> Iterator[Case]:
    for mdx in (False, True):
        k = "mdx" if mdx else "md2"
        for n in (1, 2, 2048):
            yield model(
                f"alias.xyz.valid_{n}_{k}",
                "ALIAS-02",
                f"a {k} of {n} vertices",
                alias.minimal(mdx=mdx, nverts=n),
                Ok(),
                "accept",
            )
        for n, msg in ((0, "has no vertices"), (-1, "has no vertices"), (2049, "has too many vertices")):
            yield refused(
                f"alias.xyz.header_{n}_{k}".replace("-", "minus_"),
                "ALIAS-02",
                f"a {k} whose header says {n} vertices",
                alias.minimal(mdx=mdx),
                msg,
                "drop",
                header={"num_xyz": n},
            )
    md2 = alias.minimal()
    yield refused(
        "alias.tris.md2_none",
        "ALIAS-03",
        "an MD2 with no triangles",
        md2,
        "has no triangles",
        "drop",
        header={"num_tris": 0},
    )
    yield refused(
        "alias.tris.md2_negative",
        "ALIAS-03",
        "an MD2 of -1 triangles",
        md2,
        "has no triangles",
        "drop",
        header={"num_tris": -1},
    )
    yield refused(
        "alias.st.md2_none",
        "ALIAS-03",
        "an MD2 with no st vertices",
        md2,
        "has no st vertices",
        "drop",
        header={"num_st": 0},
    )
    yield refused(
        "alias.st.md2_negative",
        "ALIAS-03",
        "an MD2 of -1 st vertices",
        md2,
        "has no st vertices",
        "drop",
        header={"num_st": -1},
    )
    one = alias.minimal(mdx=True)
    one.tris = []
    yield model(
        "alias.tris.mdx_none", "ALIAS-03", "an MDX with no triangle table (its command list draws)", one, Ok(), "accept"
    )
    yield refused(
        "alias.tris.mdx_negative",
        "ALIAS-03",
        "an MDX of -1 triangles",
        alias.minimal(mdx=True),
        "has a negative count",
        "accept-unsafe",
        header={"num_tris": -1},
    )


# ---- ALIAS-04 ----


def padded(m: Alias, size: int) -> bytes:
    """the model followed by zero bytes up to a file of this size (its ofs_end is the file's length)"""
    return m.build(Layout(trailing=bytes(size - len(m.build()))))


def end_cases() -> Iterator[Case]:
    for m in both():
        k = kind(m)
        for size in (0x200000, 0x200001):
            yield model(
                f"alias.end.file_of_{size:x}_{k}",
                "ALIAS-04",
                f"a {k} whose file and image are {size:#x} bytes",
                m,
                Ok(),
                "accept",
                data=padded(m, size),
            )
        yield refused(
            f"alias.end.past_the_file_{k}",
            "ALIAS-04",
            f"a {k} whose image (0x200001) is longer than its file",
            m,
            "Hunk_Alloc overflow",
            "drop",
            header={"ofs_end": 0x200001},
        )
        for n in (0, -1, INT_MIN):
            yield refused(
                f"alias.end.header_{n}_{k}".replace("-", "minus_"),
                "ALIAS-04",
                f"a {k} whose ofs_end is {n}",
                m,
                "Hunk_Alloc overflow",
                "accept-unsafe",
                header={"ofs_end": n},
            )


# ---- ALIAS-05 ----


def frame_cases() -> Iterator[Case]:
    for n in (1, 2, 20, 21, 64, 65, 256, 257, 512, 1024):
        yield model(
            f"alias.frames.valid_{n}_md2", "ALIAS-05", f"an MD2 of {n} frames", alias.minimal(frames=n), Ok(), "accept"
        )
    for n in (2, 65, 257, 1024):
        yield model(
            f"alias.frames.valid_{n}_mdx",
            "ALIAS-05",
            f"an MDX of {n} frames",
            alias.minimal(mdx=True, frames=n),
            Ok(),
            "accept",
        )
    for n in (0, -1):
        yield refused(
            f"alias.frames.header_{n}".replace("-", "minus_"),
            "ALIAS-05",
            f"an MD2 whose header says {n} frames",
            alias.minimal(),
            "has no frames",
            "drop",
            header={"num_frames": n},
        )
    yield model(
        "alias.frames.too_many",
        "ALIAS-05",
        "an MD2 of 1025 frames",
        alias.minimal(frames=1025),
        Drop(r"has too many frames \(1025\)"),
        "accept-unsafe",
    )


# ---- ALIAS-06 ----


def framesize_cases() -> Iterator[Case]:
    for m in both():
        k = kind(m)
        n = m.num_xyz
        for fr in m.frames:
            fr.extra = bytes(8)
        yield model(
            f"alias.framesize.larger_{k}",
            "ALIAS-06",
            f"a {k} whose frames are 8 bytes longer than their vertices",
            m,
            Ok(),
            "accept",
        )
        hd = alias.minimal(mdx=m.mdx)
        for fr in hd.frames:
            fr.extra = bytes(struct.pack("9b", 64, -64, 0, 1, -1, 127, -128, 32, -32))[: 3 * n]
        yield model(
            f"alias.framesize.hd_{k}",
            "ALIAS-06",
            f"an HD {k}: 7 bytes a vertex, the last 3 a fraction of 1/256",
            hd,
            Ok(),
            "accept",
        )
        small = alias.minimal(mdx=m.mdx)
        for v in (40 + 4 * n - 1, 0, -1, INT_MIN):
            yield refused(
                f"alias.framesize.header_{v}_{k}".replace("-", "minus_"),
                "ALIAS-06",
                f"a {k} whose header says a frame is {v} bytes",
                small,
                "has a bad frame size",
                "accept-unsafe",
                header={"framesize": v},
            )


# ---- ALIAS-07, 08, 09 ----


def skin_cases() -> Iterator[Case]:
    for n in (0, 1, 2, 8, 9, 32, 64):
        names = [f"models/gen/s{i}.tga" for i in range(n)]
        yield model(
            f"alias.skins.valid_{n}", "ALIAS-07", f"an MD2 of {n} skins", alias.minimal(skins=names), Ok(), "accept"
        )
    yield model(
        "alias.skins.valid_64_mdx",
        "ALIAS-07",
        "an MDX of 64 skins",
        alias.minimal(mdx=True, skins=[f"models/gen/s{i}.tga" for i in range(64)]),
        Ok(),
        "accept",
    )
    yield refused(
        "alias.skins.too_many",
        "ALIAS-07",
        "an MD2 of 65 skins",
        alias.minimal(skins=[f"models/gen/s{i}.tga" for i in range(65)]),
        r"has a bad skin count \(65\)",
        "accept-unsafe",
    )
    for v in (-1, INT_MIN):
        yield refused(
            f"alias.skins.header_{v}".replace("-", "minus_"),
            "ALIAS-07",
            f"an MD2 whose header says {v} skins",
            alias.minimal(),
            r"has a bad skin count",
            "accept-unsafe",
            header={"num_skins": v},
        )
    skin_names = {
        "tga": "models/gen/a.tga",
        "pcx": "models/gen/a.pcx",
        "players": "players/male_x/skin.tga",
        "upper": "MODELS/GEN/A.TGA",
        "no_extension": "models/gen/noext",
        "space": "models/gen/my skin.tga",
        "leading_slash": "/models/gen/a.tga",
        "short": "a.t",
        "five": "a.tga",
        "other_extension": "models/gen/a.png",
        "63_chars": "m" * 59 + ".tga",
    }
    for label, skin_name in skin_names.items():
        for m in both():
            yield model(
                f"alias.skinname.{label}_{kind(m)}",
                "ALIAS-08",
                f"a {kind(m)} whose skin is {skin_name!r}",
                alias.minimal(mdx=m.mdx, skins=[skin_name]),
                Ok(),
                "accept",
            )
    for mdx in (False, True):
        m = alias.minimal(mdx=mdx, skins=[])
        m.skins = [b"m" * 60 + b".tga"]
        yield model(
            f"alias.skinname.64_bytes_no_zero_{kind(m)}",
            "ALIAS-08",
            "a skin name that fills its 64 bytes",
            m,
            Ok(),
            "accept",
        )
    yield model(
        "alias.skinname.empty", "ALIAS-08", "a skin that is all zeros", alias.minimal(skins=[""]), Ok(), "accept"
    )
    yield model(
        "alias.skinname.empty_among",
        "ALIAS-08",
        "an empty skin between two",
        alias.minimal(skins=["models/gen/a.tga", "", "models/gen/b.tga"]),
        Ok(),
        "accept",
    )
    yield model(
        "alias.skinname.same_twice",
        "ALIAS-08",
        "the same skin twice",
        alias.minimal(skins=["models/gen/a.tga"] * 2),
        Ok(),
        "accept",
    )
    # the body parts of players and actors take their skins from the game, so their names are not asked for
    parts = (
        ("players/male_x/body.mdx", True),
        ("players/male_x/head.mdx", True),
        ("players/male_x/legs.mdx", True),
        ("players/male_x/bald_head.mdx", True),
        ("players/male_x/ski_head.mdx", True),
        ("players/male_x/weld_head.mdx", True),
        ("models/actors/thug/body.mdx", True),
        ("players/male_x/gun.mdx", False),
        ("models/props/body.mdx", False),
    )
    for i, (path, skipped) in enumerate(parts):
        folder, leaf = path.rsplit("/", 1)
        fields = {"skinnames": "-", "asked": "-"} if skipped else {}
        yield model(
            f"alias.skinname.part_{i}_{leaf.replace('.', '_')}",
            "ALIAS-08",
            f"an MDX named {path}: " + ("its skin is not asked for" if skipped else "its skin is asked for"),
            alias.minimal(mdx=True, skins=["models/gen/body.tga"]),
            Ok(fields),
            "accept",
            leaf=leaf,
            folder=folder,
        )
    md2 = alias.minimal(skins=["models/gen/body.tga"])
    yield model(
        "alias.skinname.part_md2_players",
        "ALIAS-08",
        "an MD2 named body.md2 in players: its skin is asked for",
        md2,
        Ok(),
        "accept",
        leaf="body.md2",
        folder="players",
    )
    for h, ok_ in ((480, True), (481, False), (0, True), (1, True)):
        m = alias.minimal()
        m.skinheight = h
        if ok_:
            yield model(f"alias.skinsize.height_{h}", "ALIAS-09", f"an MD2 whose skin is {h} high", m, Ok(), "accept")
        else:
            yield refused(
                f"alias.skinsize.height_{h}",
                "ALIAS-09",
                f"an MD2 whose skin is {h} high",
                m,
                r"has a skin taller than 480",
                "drop",
            )
    for w in (0, 1, 63, 64, 100, 4096):
        m = alias.minimal(mdx=True)
        m.skinwidth = w
        yield model(f"alias.skinsize.width_{w}", "ALIAS-09", f"an MDX whose skin is {w} wide", m, Ok(), "accept")


# ---- ALIAS-10, 11, 12 ----


def mesh_cases() -> Iterator[Case]:
    for m in both():
        k = kind(m)
        bad = alias.minimal(mdx=m.mdx)
        bad.tris = [Triangle([0, 1, 3], [0, 1, 2]), Triangle([-1, 2, 2], [0, 1, 2]), Triangle([30000, 1, 2], [9, 9, 9])]
        yield model(
            f"alias.tri.index_outside_{k}",
            "ALIAS-10",
            f"a {k} whose triangle table names vertices that are not there (the loader draws from the command list)",
            bad,
            Ok(),
            "accept-unsafe",
        )
    md2 = alias.minimal()
    md2.st = [Stvert(32767, -32768), Stvert(-1, 1000), Stvert(5000, 5000)]
    yield model("alias.st.outside_skin", "ALIAS-11", "an MD2 whose st table is outside the skin", md2, Ok(), "accept")
    nan, inf = float("nan"), float("inf")
    for m in both():
        k = kind(m)
        out = alias.minimal(mdx=m.mdx)
        out.glcmds = alias.glcmd_words(
            [Group([(-3.5, 7.25, 0), (1e30, -1e30, 1), (nan, inf, 2), (-inf, 0.0, 0)])], mdx=m.mdx
        )
        yield model(
            f"alias.st.glcmd_outside_{k}",
            "ALIAS-11",
            f"a {k} whose command list has s and t far outside 0..1, NaN and infinity",
            out,
            Ok(),
            "accept",
        )
    for m in both():
        k = kind(m)
        mdx = m.mdx

        def cmds(groups: Sequence[Group], mdx: bool = mdx) -> Alias:  # noqa: FBT001
            c = alias.minimal(mdx=mdx, nverts=6, objects=3)
            c.glcmds = alias.glcmd_words(groups, mdx=mdx)
            return c

        v = [(float(i) / 8, float(i) / 4, i) for i in range(6)]
        shapes = {
            "strip5": [Group(v[:5])],
            "fan5": [Group(v[:5], fan=True)],
            "strip_fan": [Group(v[:4]), Group(v[2:6], fan=True)],
            "two_strips_shared": [Group(v[:3]), Group(v[1:4])],
            "short_groups": [Group(v[:1]), Group(v[:2]), Group(v[:2], fan=True), Group(v[:3])],
            "same_vertex_other_st": [Group([(0.0, 0.0, 0), (0.0, 0.0, 1), (0.5, 0.0, 0)])],
            "objects": [Group(v[:3], obj=0), Group(v[:3], obj=0), Group(v[:3], obj=2), Group(v[3:6], obj=1)],
            "empty": [],
        }
        for label, groups in shapes.items():
            if not mdx and label == "objects":
                continue
            yield model(
                f"alias.glcmd.{label}_{k}",
                "ALIAS-12",
                f"a {k} whose command list is {label.replace('_', ' ')}",
                cmds(groups),
                Ok(),
                "accept",
            )
        for label, bad_idx in (("past_xyz", 6), ("negative", -1), ("far", INT_MAX)):
            yield model(
                f"alias.glcmd.index_{label}_{k}",
                "ALIAS-12",
                f"a {k} whose second group has a vertex index {bad_idx}: the group is left out, the others stay",
                cmds([Group(v[:3]), Group([v[0], v[1], (0.0, 0.0, bad_idx)]), Group(v[3:6])]),
                Ok(),
                "accept-unsafe",
            )
        for label, count in (
            ("runaway", 0x100001),
            ("fan_runaway", -0x100001),
            ("int_min", INT_MIN),
            ("int_max", INT_MAX),
        ):
            c = cmds([Group(v[:3])])
            tail = [count] + ([0] if mdx else [])
            c.glcmds = c.glcmds[:-1] + tail + [0]
            yield model(
                f"alias.glcmd.{label}_{k}",
                "ALIAS-12",
                f"a {k} whose second command has {count} vertices: the list ends there",
                c,
                Ok(),
                "accept-unsafe",
            )
    md2 = alias.minimal(nverts=6)
    md2.glcmds = alias.glcmd_words([Group([(0.0, 0.0, 1), (1.0, 0.0, 2), (0.0, 1.0, 3)])], mdx=False)
    md2.glcmds[0] = 5  # two vertices more than the list holds: they read as zeros past its end
    yield model(
        "alias.glcmd.count_past_end",
        "ALIAS-12",
        "an MD2 whose strip counts 5 vertices and the list holds 3",
        md2,
        Ok(),
        "accept-unsafe",
    )
    md2 = alias.minimal()
    md2.glcmds = md2.glcmds[:-1]
    yield model(
        "alias.glcmd.no_terminator",
        "ALIAS-12",
        "an MD2 whose command list has no final 0 (zeros follow it)",
        md2,
        Ok(),
        "accept-unsafe",
    )


# ---- ALIAS-13, 14 ----


def section_cases() -> Iterator[Case]:
    for m in both():
        k = kind(m)
        yield model(
            f"alias.sections.unaligned_{k}",
            "ALIAS-13",
            f"a {k} whose sections start at any byte",
            m,
            Ok(),
            "accept",
            layout=Layout(align=1),
        )
        yield model(
            f"alias.sections.reversed_{k}",
            "ALIAS-13",
            f"a {k} whose sections are in the opposite order",
            m,
            Ok(),
            "accept",
            layout=Layout(order=list(reversed(range(alias.SECTIONS)))),
        )
        data = m.build()
        end = len(data)
        base: Mapping[str, object] = {"numframes": "1", "numposeverts": "3"}

        def damaged(  # noqa: PLR0917
            label: str,
            doc: str,
            header: dict[str, int],
            fields: dict[str, str],
            was: str = "accept-unsafe",
            k: str = k,
            m: Alias = m,
            base: Mapping[str, object] = base,
        ) -> Case:
            return model(
                f"alias.sections.{label}_{k}",
                "ALIAS-13",
                f"a {k} {doc}",
                m,
                Ok({**{a: str(b) for a, b in base.items()}, **fields}, derive=False),
                was,
                header=header,
            )

        glcmds = ofs(data, "ofs_glcmds", mdx=m.mdx)
        empty = {"numverts": "0", "numindexes": "0", "nummeshes": "0", "droppedgroups": "0"}
        yield damaged(
            "glcmds_past_ofs_end",
            "whose command list starts at ofs_end: it is outside the image",
            {"ofs_end": glcmds},
            {**empty, "notes": "2"},
        )
        yield damaged(
            "glcmds_past_file",
            "whose command list starts past the end of the file and of the image",
            {"ofs_glcmds": end + 100},
            {**empty, "notes": "3"},
        )
        yield damaged(
            "glcmds_int_max", "whose command list starts at INT_MAX", {"ofs_glcmds": INT_MAX}, {**empty, "notes": "3"}
        )
        yield damaged(
            "glcmds_past_file_in_image",
            "whose command list is past the file and inside the image",
            {"ofs_end": end + 200, "ofs_glcmds": end + 4},
            {**empty, "notes": "1"},
        )
        for field in ("ofs_frames", "ofs_glcmds", "ofs_tris"):
            for v in (-4, INT_MIN):
                yield refused(
                    f"alias.sections.{field}_{v}_{k}".replace("-", "minus_"),
                    "ALIAS-13",
                    f"a {k} whose {field} is {v}",
                    m,
                    "has a negative offset",
                    "accept-unsafe",
                    header={field: v},
                )
        skins_gone = {"skinnames": "%", "asked": "-"}
        yield damaged(
            "skins_past_file",
            "whose skin names start past the end of the file",
            {"ofs_skins": end + 100},
            {**skins_gone, "notes": "3"},
        )
        yield damaged(
            "skins_negative", "whose skin names start before the file", {"ofs_skins": -64}, {**skins_gone, "notes": "4"}
        )
        if not m.mdx:
            yield damaged("st_negative", "whose st table starts before the file", {"ofs_st": -4}, {"notes": "4"})
            yield damaged(
                "st_past_file", "whose st table starts past the end of the file", {"ofs_st": end + 100}, {"notes": "3"}
            )
        else:
            yield refused(
                "alias.sections.ofs_vertexinfo_minus_4_mdx",
                "ALIAS-13",
                "an MDX whose vertex info starts at -4",
                m,
                "has a negative offset",
                "accept-unsafe",
                header={"ofs_vertexinfo": -4},
            )
        # ALIAS-14: a frame must lie inside ofs_end
        fr = ofs(data, "ofs_frames", mdx=m.mdx)
        framesize = 40 + 4 * m.num_xyz
        yield refused(
            f"alias.frame.past_ofs_end_{k}",
            "ALIAS-14",
            f"a {k} whose ofs_end is a byte short of its frame",
            m,
            r"frame 0 lies outside the model",
            "accept-unsafe",
            header={"ofs_end": fr + framesize - 1},
        )
        yield refused(
            f"alias.frame.ofs_int_max_{k}",
            "ALIAS-14",
            f"a {k} whose first frame is at INT_MAX",
            m,
            r"frame 0 lies outside the model",
            "accept-unsafe",
            header={"ofs_frames": INT_MAX},
        )
        two = alias.minimal(mdx=m.mdx, frames=2)
        d2 = two.build()
        f2 = ofs(d2, "ofs_frames", mdx=m.mdx)
        yield refused(
            f"alias.frame.second_past_ofs_end_{k}",
            "ALIAS-14",
            f"a {k} whose second frame does not fit ofs_end",
            two,
            r"frame 1 lies outside the model",
            "accept-unsafe",
            header={"ofs_end": f2 + framesize + framesize - 1},
        )
        last = Layout(
            order=[
                alias.SEC_SKINS,
                alias.SEC_ST,
                alias.SEC_TRIS,
                alias.SEC_GLCMDS,
                alias.SEC_VERTEXINFO,
                alias.SEC_SFXDEFINES,
                alias.SEC_SFXENTRIES,
                alias.SEC_BBOX,
                alias.SEC_FRAMES,
            ]
        )
        yield model(
            f"alias.frame.ends_at_ofs_end_{k}",
            "ALIAS-14",
            f"a {k} whose last frame ends exactly at ofs_end",
            m,
            Ok(),
            "accept",
            layout=last,
        )


# ---- the effects and sub-objects of an MDX ----


def effect_model(defs: int, entries: Sequence[Sfxentry]) -> Alias:
    m = alias.minimal(mdx=True)
    m.sfxdefines = [Sfxdef(99 + i, 0, 0, 0, 0.0, 0, 1.0, 1, 1, 0, 1, 0, 1, 1, 1, 1, 0) for i in range(defs)]
    m.sfxentries = list(entries)
    return m


def entry(vertex: int, define: int, kind_: int, mask: int = 0xFF) -> Sfxentry:
    return Sfxentry(vertex, define, kind_, bytes([mask]) * 128)


def effect_cases() -> Iterator[Case]:
    yield model("mdx.effects.none", "MDX-01", "an MDX with no effects", effect_model(0, []), Ok(), "accept")
    for nd, ne in ((1, 1), (4, 8)):
        entries = [entry(i % 3, i % nd, 0) for i in range(ne)]
        yield model(
            f"mdx.effects.{nd}_defines_{ne}_entries",
            "MDX-01",
            f"an MDX with {nd} effect definitions and {ne} entries",
            effect_model(nd, entries),
            Ok(),
            "accept",
        )
    m = effect_model(1, [entry(0, 0, 0)])
    size = len(m.build())
    for label, field, count, msg in (
        ("defines_over", "num_sfxdefines", size // alias.SFXDEF_SIZE + 1, r"has a bad effect definition count"),
        ("entries_over", "num_sfxentries", size // alias.SFXENTRY_SIZE + 1, r"has a bad effect entry count"),
        ("defines_negative", "num_sfxdefines", -1, r"has a negative count"),
        ("entries_negative", "num_sfxentries", -1, r"has a negative count"),
        ("defines_int_max", "num_sfxdefines", INT_MAX, r"has a bad effect definition count"),
        ("entries_int_max", "num_sfxentries", INT_MAX, r"has a bad effect entry count"),
    ):
        yield refused(
            f"mdx.effects.{label}",
            "MDX-01",
            f"an MDX whose header says {count} for {field}",
            m,
            msg,
            "accept-unsafe",
            header={field: count},
        )
    yield model(
        "mdx.effects.defines_at_limit",
        "MDX-01",
        "an MDX whose effect definitions fill ofs_end exactly (their table is mostly outside the file)",
        m,
        Ok({"numemitterdefs": str(size // alias.SFXDEF_SIZE), "numframes": "1"}, derive=False),
        "accept-unsafe",
        header={"num_sfxdefines": size // alias.SFXDEF_SIZE},
    )
    # sub-objects
    for n in (1, 2, 8, 9, 12):
        yield model(
            f"mdx.objects.valid_{n}",
            "MDX-02",
            f"an MDX of {n} sub-objects, each with a strip and a box in every frame",
            alias.minimal(mdx=True, nverts=3, objects=n, frames=2),
            Ok(),
            "accept",
        )
    none = alias.minimal(mdx=True, objects=2)
    none.bboxes = []
    yield model(
        "mdx.objects.no_boxes",
        "MDX-02",
        "an MDX whose commands name objects and which has no box table",
        none,
        Ok(),
        "accept",
    )
    many = alias.minimal(mdx=True)
    many.glcmds = alias.glcmd_words(
        [Group([(0.0, 0.0, 0), (1.0, 0.0, 1), (0.0, 1.0, 2)], obj=o) for o in (0, 31, 32, 40)], mdx=True
    )
    yield model(
        "mdx.objects.number_32_and_over",
        "MDX-02",
        "an MDX whose commands name objects 31, 32 and 40 of one",
        many,
        Ok(),
        "accept-unsafe",
    )
    over = alias.minimal(mdx=True)
    over_n = len(over.build()) // 24 + 1
    yield refused(
        "mdx.objects.boxes_over",
        "MDX-02",
        f"an MDX whose header says {over_n} sub-objects",
        over,
        r"bbox table too large",
        "accept-unsafe",
        header={"num_subobjects": over_n},
    )
    yield refused(
        "mdx.objects.negative",
        "MDX-02",
        "an MDX of -1 sub-objects",
        over,
        r"has a negative count",
        "accept-unsafe",
        header={"num_subobjects": -1},
    )
    # entries
    entries = [
        entry(0, 0, 0, 0xFF),
        entry(2, 0, 0, 0x00),
        entry(0, 0, 1),
        entry(99, 0, 0),
        entry(-1, 0, 0),
        entry(5, 0, 1),
        entry(0, 1, 0),
        entry(0, -1, 0),
        entry(0, 0, 2),
        entry(0, 0, -1),
    ]
    for i, e in enumerate(entries):
        yield model(
            f"mdx.entry.case_{i}_kind{e.kind}_v{e.vertex}_d{e.define}".replace("-", "minus_"),
            "MDX-03",
            f"an MDX whose only effect entry is kind {e.kind}, vertex {e.vertex}, definition {e.define}, "
            f"mask {e.framemask[0]:#x}",
            effect_model(1, [e]),
            Ok(),
            "accept-unsafe" if i >= FIRST_BAD_ENTRY else "accept",
        )
    bad_tri = effect_model(1, [entry(0, 0, 1)])
    bad_tri.tris = [Triangle([0, 1, 9], [0, 1, 2])]
    yield model(
        "mdx.entry.triangle_outside_model",
        "MDX-03",
        "an MDX whose triangle effect names a triangle that has a vertex outside the model",
        bad_tri,
        Ok(),
        "accept-unsafe",
    )
    yield model(
        "mdx.entry.all_kinds",
        "MDX-03",
        "ten entries: the good ones stay, the others are dropped",
        effect_model(1, entries),
        Ok(),
        "accept-unsafe",
    )
    # vertex info
    info = alias.minimal(mdx=True)
    info.vertexinfo = [0, 5, 0xFFFFFFFF]
    yield model(
        "mdx.vertinfo.values", "MDX-04", "an MDX whose vertex info is 0, 5 and 0xffffffff", info, Ok(), "accept"
    )
    data = info.build()
    end = len(data)
    zero = {"numframes": "1", "vertinfo": "0,0,0"}
    yield model(
        "mdx.vertinfo.past_file_in_image",
        "MDX-04",
        "an MDX whose vertex info is past the file and inside the image",
        info,
        Ok({**zero, "notes": "1"}, derive=False),
        "accept-unsafe",
        header={"ofs_end": end + 200, "ofs_vertexinfo": end + 4},
    )
    yield model(
        "mdx.vertinfo.past_image",
        "MDX-04",
        "an MDX whose vertex info is past the file and the image",
        info,
        Ok({**zero, "notes": "3"}, derive=False),
        "accept-unsafe",
        header={"ofs_vertexinfo": end + 1000},
    )


def cases() -> Iterator[Case]:
    yield from file_cases()
    yield from count_cases()
    yield from end_cases()
    yield from frame_cases()
    yield from framesize_cases()
    yield from skin_cases()
    yield from mesh_cases()
    yield from section_cases()
    yield from effect_cases()
