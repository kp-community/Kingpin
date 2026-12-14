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
"""sp2.py: sprite models on the renderer's loader (R_RegisterModel): the header, the frame count, the file's length
against its frames, and the names of the frame pictures."""

import struct
from collections.abc import Iterator

from loaders.cases import Case, Drop, Expect, Ok
from loaders.formats import sp2
from loaders.formats.sp2 import Sprite

INT_MAX, INT_MIN = 2**31 - 1, -(2**31)


def sprite(  # noqa: PLR0917 (a case is named, described and expected)
    name: str, part: str, doc: str, s: Sprite, ref: Expect, was: str, *, data: bytes | None = None, known: str = ""
) -> Case:
    return Case(
        name,
        part,
        doc,
        s.build() if data is None else data,
        ref,
        was,
        model=s,
        loader="model",
        folder="sprites",
        ext="sp2",
        known=known,
    )


def header_cases() -> Iterator[Case]:
    s = sp2.minimal()
    data = s.build()
    yield sprite("sp2.header.valid", "SP2-01", "a sprite of one frame", s, Ok(), "accept")
    for n in (0, 1, 3):
        yield sprite(
            f"sp2.header.length_{n}",
            "SP2-01",
            f"the first {n} bytes of a sprite",
            s,
            Drop("unknown fileid"),
            "accept-unsafe",
            data=data[:n],
        )
    for n in (4, 8, 11):
        yield sprite(
            f"sp2.header.length_{n}",
            "SP2-01",
            f"the first {n} bytes of a sprite",
            s,
            Drop("is shorter than a sprite's header"),
            "accept-unsafe",
            data=data[:n],
        )
    for v in (0, 1, 3, INT_MIN):
        yield sprite(
            f"sp2.header.version_{v}".replace("-", "minus_"),
            "SP2-01",
            f"a sprite of version {v}",
            s,
            Drop(rf"has wrong version number \({v} should be 2\)"),
            "drop",
            data=data[:4] + struct.pack("<i", v) + data[8:],
        )


def frame_cases() -> Iterator[Case]:
    names = [f"sprites/gen/f{i}.tga" for i in range(64)]
    for n in (1, 2, 64):
        yield sprite(
            f"sp2.frames.valid_{n}", "SP2-02", f"a sprite of {n} frames", sp2.minimal(names[:n]), Ok(), "accept"
        )
    none = sp2.minimal()
    yield sprite(
        "sp2.frames.none",
        "SP2-02",
        "a sprite of no frames",
        none,
        Drop("has no frames"),
        "accept",
        data=none.build({"numframes": 0}),
        known="D-13",
    )
    yield sprite(
        "sp2.frames.negative",
        "SP2-02",
        "a sprite whose header says -1 frames",
        none,
        Drop("has no frames"),
        "accept",
        data=none.build({"numframes": -1}),
        known="D-13",
    )
    yield sprite(
        "sp2.frames.too_many",
        "SP2-02",
        "a sprite of 65 frames",
        sp2.minimal([f"sprites/gen/f{i}.tga" for i in range(65)]),
        Drop(r"has too many frames \(65 > 64\)"),
        "drop",
    )
    for v in (INT_MAX,):
        yield sprite(
            "sp2.frames.int_max",
            "SP2-02",
            "a sprite whose header says INT_MAX frames",
            none,
            Drop("has too many frames"),
            "drop",
            data=none.build({"numframes": v}),
        )
    two = sp2.minimal(names[:2])
    yield sprite(
        "sp2.frames.file_short_of_frames",
        "SP2-02",
        "a sprite that says 2 frames and holds 1",
        none,
        Drop(r"is shorter than its 2 frames"),
        "accept-unsafe",
        data=none.build({"numframes": 2}),
    )
    yield sprite(
        "sp2.frames.file_cut_in_frame",
        "SP2-02",
        "a sprite of 2 frames cut in the middle of the second",
        two,
        Drop(r"is shorter than its 2 frames"),
        "accept-unsafe",
        data=two.build()[:-1],
    )
    yield sprite(
        "sp2.frames.trailing_bytes",
        "SP2-02",
        "a sprite with bytes after its frames",
        sp2.Sprite(frames=none.frames, trailing=b"extra"),
        Ok(),
        "accept",
    )
    yield sprite(
        "sp2.frames.64_cut",
        "SP2-02",
        "a sprite of 64 frames missing the last byte",
        sp2.minimal(names),
        Drop(r"is shorter than its 64 frames"),
        "accept-unsafe",
        data=sp2.minimal(names).build()[:-1],
    )


def name_cases() -> Iterator[Case]:
    for label, n in {
        "tga": "sprites/gen/a.tga",
        "pcx": "sprites/gen/a.pcx",
        "other_folder": "models/gen/a.tga",
        "upper": "SPRITES/GEN/A.TGA",
        "no_extension": "sprites/gen/noext",
        "space": "sprites/gen/a b.tga",
        "empty": "",
        "short": "a.t",
        "63_chars": "s" * 59 + ".tga",
    }.items():
        yield sprite(
            f"sp2.name.{label}", "SP2-03", f"a sprite whose frame picture is {n!r}", sp2.minimal([n]), Ok(), "accept"
        )
    s = sp2.minimal()
    s.frames[0].name = b"s" * 59 + b".tga" + b"x"  # 64 bytes, no zero: the loader ends the name at 63
    yield sprite("sp2.name.64_bytes_no_zero", "SP2-03", "a frame name that fills its 64 bytes", s, Ok(), "accept")
    two = sp2.minimal(["sprites/gen/a.tga", "sprites/gen/a.tga"])
    yield sprite("sp2.name.same_twice", "SP2-03", "two frames with the same picture", two, Ok(), "accept")
    big = sp2.minimal()
    big.frames[0] = sp2.frame(INT_MAX, INT_MIN, -1, 0, "sprites/gen/a.tga")
    yield sprite("sp2.name.extreme_sizes", "SP2-03", "a frame of width INT_MAX and height INT_MIN", big, Ok(), "accept")


def cases() -> Iterator[Case]:
    yield from header_cases()
    yield from frame_cases()
    yield from name_cases()
