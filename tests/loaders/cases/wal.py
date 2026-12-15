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
"""wal.py: WAL wall textures on the renderer's loader (GL_LoadWal): the size and the first mip level against the file's
length, and the header fields the loader does not read."""

from collections.abc import Iterator

from loaders.cases import Case, Ok, Refuse
from loaders.formats import wal

BAD = r"^GL_FindImage: bad wal file \S+\.wal\s*$"
INT32 = 2**32


def texture(  # noqa: PLR0917 (a case is named, described, made and expected)
    name: str, part: str, doc: str, data: bytes, width: int, height: int, was: str = "accept"
) -> Case:
    """a file the loader takes (reporting this size) or, with width 0, refuses"""
    want = Ok({"width": str(width), "height": str(height)}) if width else Refuse(BAD)
    return Case(name, part, doc, data, want, was, loader="wal", folder="textures/gen", ext="wal")


def damaged(name: str, doc: str, data: bytes) -> Case:
    return texture(name, "WAL-01", doc, data, 0, 0, "accept-unsafe")


def header_cases() -> Iterator[Case]:
    for w, h in ((1, 1), (2, 2), (16, 16), (3, 5), (64, 128), (256, 256), (1, 300), (300, 1)):
        yield texture(
            f"wal.header.valid_{w}x{h}",
            "WAL-01",
            f"a texture of {w} by {h} with its four mip levels",
            wal.make(w, h).build(),
            w,
            h,
        )
    one = wal.make(1, 1)
    one.data = one.data[:1]
    one.head.offsets = [wal.HEADER_SIZE, 0, 0, 0]
    yield texture(
        "wal.header.one_level_only",
        "WAL-01",
        "a texture of 1 by 1 whose file ends with its only pixel",
        one.build(),
        1,
        1,
    )
    full = wal.make(8, 8)
    yield texture("wal.header.trailing", "WAL-01", "bytes after the mip levels", full.build() + bytes(300), 8, 8)
    tail = wal.make(4, 4)
    tail.head.offsets = [wal.HEADER_SIZE + len(tail.data) - 16, 0, 0, 0]
    yield texture(
        "wal.header.pixels_at_end", "WAL-01", "a first level that ends where the file does", tail.build(), 4, 4
    )
    in_header = wal.make(4, 4, offsets=[0, 0, 0, 0])
    yield texture(
        "wal.header.offset_0",
        "WAL-01",
        "a first level at offset 0 (the header's bytes are the pixels)",
        in_header.build(),
        4,
        4,
    )
    data = full.build()
    for n in (0, 1, 99):
        yield damaged(f"wal.header.length_{n}", f"the first {n} bytes of a texture: shorter than the header", data[:n])
    yield damaged("wal.header.length_100_empty", "a header and no pixels", data[:100])
    for label, over in (
        ("width_0", {"width": 0}),
        ("height_0", {"height": 0}),
        ("width_int_min", {"width": 2**31}),
        ("height_int_min", {"height": 2**31}),
        ("width_max", {"width": INT32 - 1}),
        ("both_big", {"width": 65536, "height": 65536}),
        ("both_huge", {"width": 2**31 - 1, "height": 2**31 - 1}),
        ("pixels_past_file", {"width": 20, "height": 20}),
        ("offset_negative", {"offsets": [INT32 - 4, 0, 0, 0]}),
        ("offset_int_min", {"offsets": [2**31, 0, 0, 0]}),
        ("offset_past_file", {"offsets": [len(data) + 1, 0, 0, 0]}),
        ("offset_at_end", {"offsets": [len(data), 0, 0, 0]}),
        ("offset_one_past_fit", {"offsets": [len(data) - 63, 0, 0, 0]}),
    ):
        yield damaged(
            f"wal.header.{label}", f"an 8 by 8 texture whose header has {over}", wal.make(8, 8, **over).build()
        )


def field_cases() -> Iterator[Case]:
    for label, over in (
        ("flags_sky", {"flags": 0x4}),
        ("flags_nodraw", {"flags": 0x80}),
        ("flags_all", {"flags": -1}),
        ("contents", {"contents": 0x7FFFFFFF}),
        ("value", {"value": -5}),
        ("animname", {"animname": b"next_frame".ljust(32, b"\0")}),
        ("name", {"name": b"\xff" * 32}),
        ("mips_garbage", {"offsets": [wal.HEADER_SIZE, 0xFFFFFFFF, 0, 12345]}),
    ):
        yield texture(
            f"wal.fields.{label}",
            "WAL-02",
            f"an 8 by 8 texture whose header has {over} (not read)",
            wal.make(8, 8, **over).build(),
            8,
            8,
        )


def cases() -> Iterator[Case]:
    yield from header_cases()
    yield from field_cases()
