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
"""pcx.py: the PCX picture format as the renderer reads it (qcommon/qfiles.h pcx_t): a 128-byte header, run-length
packed rows, and a palette in the last 768 bytes of the file; a builder, a run-length packer, and a decoder that states
what the loader makes of a file."""

from collections.abc import Sequence
from dataclasses import dataclass, field

from construct import Bytes, Int8ul, Int16ul
from construct_typed import DataclassMixin, DataclassStruct, csfield

HEADER_SIZE = 128
PALETTE_SIZE = 768
MAX_WIDTH, MAX_HEIGHT = 640, 480  # xmax and ymax are below these
RUN_FLAG, RUN_MAX = 0xC0, 63


@dataclass
class Header(DataclassMixin):
    manufacturer: int = csfield(Int8ul)
    version: int = csfield(Int8ul)
    encoding: int = csfield(Int8ul)
    bits_per_pixel: int = csfield(Int8ul)
    xmin: int = csfield(Int16ul)
    ymin: int = csfield(Int16ul)
    xmax: int = csfield(Int16ul)
    ymax: int = csfield(Int16ul)
    hres: int = csfield(Int16ul)
    vres: int = csfield(Int16ul)
    palette: bytes = csfield(Bytes(48))
    reserved: int = csfield(Int8ul)
    color_planes: int = csfield(Int8ul)
    bytes_per_line: int = csfield(Int16ul)
    palette_type: int = csfield(Int16ul)
    filler: bytes = csfield(Bytes(58))


pcx_t = DataclassStruct(Header)


def header(width: int, height: int, **over: int) -> Header:
    """a valid header for a picture of this size (values written over: any field)"""
    h = Header(0x0A, 5, 1, 8, 0, 0, width - 1, height - 1, 72, 72, bytes(48), 0, 1, width, 1, bytes(58))
    for k, v in over.items():
        setattr(h, k, v)
    return h


def pack(rows: Sequence[bytes]) -> bytes:
    """the rows run-length packed: a run of 2 to 63 equal bytes (and any byte of 0xC0 or more) as a count byte and the
    byte, other bytes as they are; no run crosses a row"""
    out = bytearray()
    for row in rows:
        i = 0
        while i < len(row):
            run = 1
            while i + run < len(row) and row[i + run] == row[i] and run < RUN_MAX:
                run += 1
            if run > 1 or row[i] >= RUN_FLAG:
                out.append(RUN_FLAG | run)
            out.append(row[i])
            i += run
    return bytes(out)


@dataclass
class Pcx:
    """a picture file: the header, the packed data, the palette (the last 768 bytes; empty: none)"""

    head: Header
    data: bytes
    palette: bytes = field(default_factory=lambda: bytes(PALETTE_SIZE))

    def build(self) -> bytes:
        return bytes(pcx_t.build(self.head)) + self.data + self.palette


def make(width: int, height: int, pixels: bytes, *, palette: bytes | None = None, **over: int) -> Pcx:
    """a picture of palette indexes (width * height bytes, top row first) and its palette (768 bytes)"""
    rows = [pixels[r * width : (r + 1) * width] for r in range(height)]
    return Pcx(header(width, height, **over), pack(rows), palette if palette is not None else gray_palette())


def gray_palette() -> bytes:
    return bytes(v for i in range(256) for v in (i, i, i))


@dataclass
class Decoded:
    """what LoadPCX gives: the size, the indexes (width * height, top row first) and the palette"""

    width: int
    height: int
    pixels: bytes
    palette: bytes


def decode(data: bytes) -> Decoded | str:
    """the picture the loader makes of a file, or why it refuses it: "bad" (a header it does not take) or
    "malformed" (the packed bytes end before the last row)"""
    if len(data) < HEADER_SIZE + PALETTE_SIZE:
        return "bad"
    h = pcx_t.parse(data[:HEADER_SIZE])
    if h.manufacturer != 0x0A or h.version != 5 or h.encoding != 1 or h.bits_per_pixel != 8:  # noqa: PLR2004
        return "bad"
    if h.xmax >= MAX_WIDTH or h.ymax >= MAX_HEIGHT:
        return "bad"
    columns, rows = h.xmax + 1, h.ymax + 1
    packed = data[HEADER_SIZE : len(data) - PALETTE_SIZE]
    pos = 0
    out = bytearray()
    for _ in range(rows):
        row = bytearray()
        while len(row) < columns:
            if pos >= len(packed):
                return "malformed"
            b = packed[pos]
            pos += 1
            run = 1
            if b & RUN_FLAG == RUN_FLAG:
                run = b & 0x3F
                if pos >= len(packed):
                    return "malformed"
                b = packed[pos]
                pos += 1
            row += bytes([b]) * min(run, columns - len(row))
        out += row
    return Decoded(columns, rows, bytes(out), data[len(data) - PALETTE_SIZE :])
