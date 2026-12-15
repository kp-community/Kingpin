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
"""wal.py: the WAL wall texture format (qcommon/qfiles.h miptex_t): a 100-byte header with the size, the offsets of four
mip levels and some fields only the map compiler reads, then the 8-bit pixels."""

from dataclasses import dataclass, field

from construct import Array, Bytes, Int32sl, Int32ul
from construct_typed import DataclassMixin, DataclassStruct, csfield

HEADER_SIZE = 100
MIPLEVELS = 4


@dataclass
class Miptex(DataclassMixin):
    name: bytes = csfield(Bytes(32))
    width: int = csfield(Int32ul)
    height: int = csfield(Int32ul)
    offsets: list[int] = csfield(Array(MIPLEVELS, Int32ul))
    animname: bytes = csfield(Bytes(32))
    flags: int = csfield(Int32sl)
    contents: int = csfield(Int32sl)
    value: int = csfield(Int32sl)


miptex_t = DataclassStruct(Miptex)


@dataclass
class Wal:
    """a texture: the header, and the bytes after it (the mip levels)"""

    head: Miptex
    data: bytes = field(default_factory=bytes)

    def build(self) -> bytes:
        return bytes(miptex_t.build(self.head)) + self.data


def make(w: int, h: int, **over: object) -> Wal:
    """a texture of w by h with its four mip levels (each half the size of the one before, at least 1 by 1) after the
    header; the pixel of row y, column x of the first level is (x + 3 * y) % 256. over: header fields written over"""
    offsets: list[int] = []
    data = bytearray()
    mw, mh = w, h
    for level in range(MIPLEVELS):
        offsets.append(HEADER_SIZE + len(data))
        data += bytes((x + 3 * y + level) % 256 for y in range(max(mh, 1)) for x in range(max(mw, 1)))
        mw, mh = max(mw // 2, 1), max(mh // 2, 1)
    head = Miptex(b"gen/wall".ljust(32, b"\0"), w, h, offsets, bytes(32), 0, 0, 0)
    for k, v in over.items():
        setattr(head, k, v)
    return Wal(head, bytes(data))
