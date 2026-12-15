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
"""common.py: what the formats share: float32 arithmetic, the layout of a file made of a header and sections (a map's
lumps), and the engine's block checksum (Com_BlockChecksum: MD4, its four words exclusive-ored)."""

import struct
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field

MASK32 = 0xFFFFFFFF


class FormatError(ValueError):
    """a file the format cannot describe (a section outside the file, a header cut short)"""


def f32(x: float) -> float:
    """x rounded to a C float, as the loaders' float arithmetic rounds each step"""
    return float(struct.unpack("<f", struct.pack("<f", x))[0])


# ---- layout: a header, then sections placed in an order, aligned, with gaps, overlaps and trailing bytes ----


@dataclass
class Layout:
    """where a builder puts a file's sections. order: the sections in file order (every index once; default: by
    index); align: each section starts at a multiple of it (zero bytes before); gaps: bytes written before a section
    (before its alignment); at: sections at a fixed offset instead (an overlap with what is written already must hold
    the same bytes; an empty section is not written); trailing: bytes after the last section"""

    order: Sequence[int] = ()
    align: int = 4
    gaps: Mapping[int, bytes] = field(default_factory=dict)
    at: Mapping[int, int] = field(default_factory=dict)
    trailing: bytes = b""


def place(header_size: int, sections: Sequence[bytes], layout: Layout) -> tuple[bytearray, list[tuple[int, int]]]:
    """the file without its header (header_size zero bytes first) and each section's (offset, length)"""
    order = list(layout.order) or list(range(len(sections)))
    if sorted(order) != list(range(len(sections))):
        msg = f"the order {order} does not name each of the {len(sections)} sections once"
        raise FormatError(msg)
    out = bytearray(header_size)
    entries = [(0, 0)] * len(sections)
    for i in order:
        data = sections[i]
        if i in layout.at:
            ofs = layout.at[i]
            entries[i] = (ofs, len(data))
            if not data:
                continue
            if ofs < header_size:
                msg = f"section {i} at {ofs} is inside the header"
                raise FormatError(msg)
            if ofs > len(out):
                out += bytes(ofs - len(out))
            shared = min(len(data), len(out) - ofs)
            if out[ofs : ofs + shared] != data[:shared]:
                msg = f"section {i} at {ofs} does not hold the bytes already written there"
                raise FormatError(msg)
            out += data[shared:]
            continue
        out += layout.gaps.get(i, b"")
        out += bytes(-len(out) % layout.align)
        entries[i] = (len(out), len(data))
        out += data
    out += layout.trailing
    return out, entries


def read_layout(data: bytes, header_size: int, entries: Sequence[tuple[int, int]]) -> Layout:
    """the layout that places sections of these (offset, length) as this file has them (place() gives the file back)"""
    for i, (ofs, length) in enumerate(entries):
        if ofs < 0 or length < 0 or ofs > len(data) - length:
            msg = f"section {i} (offset {ofs}, length {length}) is not inside the file ({len(data)} bytes)"
            raise FormatError(msg)
        if length and ofs < header_size:
            msg = f"section {i} at {ofs} is inside the header"
            raise FormatError(msg)
    align = 4 if all(ofs % 4 == 0 for ofs, length in entries if length) else 1
    order = sorted(range(len(entries)), key=lambda i: (entries[i][0], entries[i][1] > 0, i))
    gaps: dict[int, bytes] = {}
    at: dict[int, int] = {}
    pos = header_size
    for i in order:
        ofs, length = entries[i]
        pad = -pos % align
        filler = data[pos:ofs]
        if ofs >= pos and (filler == bytes(pad) or (ofs % align == 0 and length)):
            if filler != bytes(pad):
                gaps[i] = filler
            pos = ofs + length
        else:
            at[i] = ofs
            pos = max(pos, ofs + length)
    return Layout(order, align, gaps, at, data[pos:])


# ---- Com_BlockChecksum ----


def _rotl(x: int, n: int) -> int:
    return ((x << n) | (x >> (32 - n))) & MASK32


def md4(data: bytes) -> bytes:
    """the MD4 digest (RFC 1320)"""
    msg = data + b"\x80" + bytes(-(len(data) + 9) % 64) + struct.pack("<Q", (len(data) * 8) & 0xFFFFFFFFFFFFFFFF)
    h = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476]
    for block in range(0, len(msg), 64):
        x = struct.unpack_from("<16I", msg, block)
        a, b, c, d = h
        # each step works on the next word of a, d, c, b: the tuple turns so that the word it works on is first
        for k in range(16):
            s = (3, 7, 11, 19)[k % 4]
            a, b, c, d = d, _rotl((a + ((b & c) | (~b & d)) + x[k]) & MASK32, s), b, c
        for k in range(16):
            s = (3, 5, 9, 13)[k % 4]
            i = (k % 4) * 4 + k // 4
            a, b, c, d = d, _rotl((a + ((b & c) | (b & d) | (c & d)) + x[i] + 0x5A827999) & MASK32, s), b, c
        for k in range(16):
            s = (3, 9, 11, 15)[k % 4]
            i = (0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15)[k]
            a, b, c, d = d, _rotl((a + (b ^ c ^ d) + x[i] + 0x6ED9EBA1) & MASK32, s), b, c
        h = [(v + w) & MASK32 for v, w in zip(h, (a, b, c, d), strict=True)]
    return struct.pack("<4I", *h)


def block_checksum(data: bytes) -> int:
    """Com_BlockChecksum: the MD4 digest's four little-endian words exclusive-ored, unsigned"""
    w = struct.unpack("<4I", md4(data))
    return int(w[0] ^ w[1] ^ w[2] ^ w[3])


def pixel_hash(data: bytes) -> str:
    """the 64-bit FNV-1a hash of bytes as kploader writes it (16 hex digits): a decoded picture as one value"""
    h = 14695981039346656037
    for b in data:
        h = ((h ^ b) * 1099511628211) % 0x10000000000000000
    return f"{h:016x}"
