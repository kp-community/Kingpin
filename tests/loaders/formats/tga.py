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
"""tga.py: the Targa picture format as the renderer reads it (types 2 and 10, 24 and 32 bits): the 18-byte header, an
id field, raw or run-length packed pixels, bytes after them; a builder, a packer, and a decoder that states what the
loader makes of a file."""

from collections.abc import Sequence
from dataclasses import dataclass, field

from construct import Int8ul, Int16ul
from construct_typed import DataclassMixin, DataclassStruct, csfield

HEADER_SIZE = 18
MAX_DIM = 8192
TYPE_RAW, TYPE_RLE = 2, 10
SHORT_MAX_BYTES = 16 * 1024 * 1024  # the largest image of a skin part that ended early the loader gives back as zeros

RGBA = tuple[int, int, int, int]


@dataclass
class Header(DataclassMixin):
    id_length: int = csfield(Int8ul)
    colormap_type: int = csfield(Int8ul)
    image_type: int = csfield(Int8ul)
    colormap_index: int = csfield(Int16ul)
    colormap_length: int = csfield(Int16ul)
    colormap_size: int = csfield(Int8ul)
    x_origin: int = csfield(Int16ul)
    y_origin: int = csfield(Int16ul)
    width: int = csfield(Int16ul)
    height: int = csfield(Int16ul)
    pixel_size: int = csfield(Int8ul)
    attributes: int = csfield(Int8ul)


tga_header_t = DataclassStruct(Header)


def pixel_bytes(p: RGBA, bits: int) -> bytes:
    """a pixel as the file stores it: blue, green, red (and alpha for 32 bits)"""
    r, g, b, a = p
    return bytes((b, g, r, a)) if bits == 32 else bytes((b, g, r))  # noqa: PLR2004


def raw_data(width: int, height: int, pixels: Sequence[RGBA], bits: int = 32) -> bytes:
    """the pixels of a type 2 file: rows bottom-up, whatever the origin bit says (pixels: top row first)"""
    rows = [pixels[r * width : (r + 1) * width] for r in range(height)]
    return b"".join(pixel_bytes(p, bits) for row in reversed(rows) for p in row)


def rle_data(
    width: int, height: int, pixels: Sequence[RGBA], bits: int = 32, *, across_rows: bool = False, max_packet: int = 128
) -> bytes:
    """the pixels of a type 10 file, rows bottom-up: a run of equal pixels as a run packet, the others in raw packets;
    with across_rows a packet goes on over the end of a row into the next one up"""
    rows = [pixels[r * width : (r + 1) * width] for r in range(height)]
    ordered = [p for row in reversed(rows) for p in row]
    chunks = [ordered] if across_rows else [list(row) for row in reversed(rows)]
    out = bytearray()
    for chunk in chunks:
        i = 0
        while i < len(chunk):
            run = 1
            while i + run < len(chunk) and chunk[i + run] == chunk[i] and run < max_packet:
                run += 1
            if run > 1:
                out.append(0x80 | (run - 1))
                out += pixel_bytes(chunk[i], bits)
                i += run
                continue
            n = 1
            while i + n < len(chunk) and n < max_packet and chunk[i + n] != chunk[i + n - 1]:
                n += 1
            out.append(n - 1)
            for p in chunk[i : i + n]:
                out += pixel_bytes(p, bits)
            i += n
    return bytes(out)


@dataclass
class Tga:
    """a picture file: the header, the id field, the pixel data, bytes after it"""

    head: Header
    ident: bytes = b""
    data: bytes = b""
    trailing: bytes = b""
    skip_id_length: bool = field(default=False, repr=False)  # write head.id_length as given, not as ident's length

    def build(self) -> bytes:
        if not self.skip_id_length:
            self.head.id_length = len(self.ident)
        return bytes(tga_header_t.build(self.head)) + self.ident + self.data + self.trailing


def header(width: int, height: int, image_type: int = TYPE_RAW, bits: int = 32, **over: int) -> Header:
    h = Header(0, 0, image_type, 0, 0, 0, 0, 0, width, height, bits, 8 if bits == 32 else 0)  # noqa: PLR2004
    for k, v in over.items():
        setattr(h, k, v)
    return h


def make(
    width: int,
    height: int,
    pixels: Sequence[RGBA],
    *,
    bits: int = 32,
    rle: bool = False,
    ident: bytes = b"",
    trailing: bytes = b"",
    across_rows: bool = False,
    **over: int,
) -> Tga:
    """a picture of RGBA pixels (top row first) as a type 2 or 10 file"""
    kind = TYPE_RLE if rle else TYPE_RAW
    data = (
        rle_data(width, height, pixels, bits, across_rows=across_rows) if rle else raw_data(width, height, pixels, bits)
    )
    head = header(width, height, kind, bits)
    for k, v in over.items():
        setattr(head, k, v)
    return Tga(head, ident, data, trailing)


def solid(width: int, height: int, colour: RGBA) -> list[RGBA]:
    return [colour] * (width * height)


def gradient(width: int, height: int) -> list[RGBA]:
    """pixels that differ from one another, so a row or column in the wrong place shows"""
    return [
        ((x * 37 + y * 11) % 256, (x * 5 + y * 71) % 256, (x * 3 + y * 3) % 256, 255 - (x + y) % 64)
        for y in range(height)
        for x in range(width)
    ]


@dataclass
class Decoded:
    """what the loader makes of a file: status ok, or the refusal (type, format, size, short); pixels RGBA, top row
    first, for ok and, for a skin part that ended early, zeros"""

    status: str
    width: int = 0
    height: int = 0
    pixels: bytes = b""
    info: int = 0


def decode(data: bytes, *, skin_part: bool = False) -> Decoded:  # noqa: C901, PLR0911, PLR0912
    """the picture a file gives (rows are bottom-up whatever the origin bit says), or why not"""
    if len(data) < HEADER_SIZE:
        return Decoded("short")
    h = tga_header_t.parse(data[:HEADER_SIZE])
    if h.image_type not in (TYPE_RAW, TYPE_RLE):
        return Decoded("type", info=h.image_type)
    if h.colormap_type != 0 or h.pixel_size not in (24, 32):
        return Decoded("format")
    if not h.width or not h.height or h.width > MAX_DIM or h.height > MAX_DIM:
        return Decoded("size", h.width, h.height)
    w, ht = h.width, h.height
    nb = h.pixel_size // 8
    zero = Decoded("short", w, ht, bytes(w * ht * 4) if skin_part and w * ht * 4 <= SHORT_MAX_BYTES else b"")
    pos = min(HEADER_SIZE + h.id_length, len(data))
    left = len(data) - pos
    if h.image_type == TYPE_RAW:
        if left < nb * w * ht:
            return zero
    elif w * ht > left * 32:
        return zero

    def px(at: int) -> bytes:
        c = data[at : at + nb]
        return bytes((c[2], c[1], c[0], c[3] if nb == 4 else 255))  # noqa: PLR2004

    out = [b""] * (w * ht)  # top row first
    if h.image_type == TYPE_RAW:
        for row in range(ht - 1, -1, -1):
            for col in range(w):
                out[row * w + col] = px(pos)
                pos += nb
        return Decoded("ok", w, ht, b"".join(out))
    index = (ht - 1) * w  # the next pixel; packets go on over the end of a row, to the row above
    done = 0
    while done < w * ht:
        if pos >= len(data):
            return zero
        head = data[pos]
        pos += 1
        count = 1 + (head & 0x7F)
        run = head & 0x80
        if run:
            if len(data) - pos < nb:
                return zero
            colour = px(pos)
            pos += nb
        for _ in range(count):
            if done == w * ht:
                break
            if run:
                out[index] = colour
            else:
                if len(data) - pos < nb:
                    return zero
                out[index] = px(pos)
                pos += nb
            done += 1
            index += 1
            if done % w == 0 and done < w * ht:
                index = (ht - 1 - done // w) * w
    return Decoded("ok", w, ht, b"".join(out))
