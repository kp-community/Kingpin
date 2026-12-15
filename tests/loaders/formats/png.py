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
"""png.py: PNG and JPEG files for the decoder cases (the renderer reads them as replacements of an original picture):
a PNG writer for the colour types and depths the decoder takes (standard library zlib only), and a baseline JPEG of
a solid grey picture written from its bytes."""

import struct
import zlib
from collections.abc import Sequence

SIGNATURE = b"\x89PNG\r\n\x1a\n"

RGBA = tuple[int, int, int, int]
GREY, RGB, PALETTE, GREY_ALPHA, RGB_ALPHA = 0, 2, 3, 4, 6


def chunk(kind: bytes, data: bytes, *, crc: int | None = None) -> bytes:
    """a chunk: length, type, data, checksum (the right one unless given)"""
    return (
        struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) if crc is None else crc)
    )


def ihdr(width: int, height: int, depth: int, colour: int) -> bytes:
    return chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, colour, 0, 0, 0))


def scanlines(width: int, height: int, samples: Sequence[Sequence[int]], depth: int) -> bytes:
    """the rows, each with filter 0: each pixel's samples as 8 or 16-bit numbers"""
    out = bytearray()
    for y in range(height):
        out.append(0)
        for x in range(width):
            for v in samples[y * width + x]:
                out += struct.pack(">H", v) if depth == 16 else bytes((v,))  # noqa: PLR2004
    return bytes(out)


def make(
    width: int,
    height: int,
    pixels: Sequence[RGBA],
    colour: int = RGB_ALPHA,
    depth: int = 8,
    *,
    palette: Sequence[tuple[int, int, int]] = (),
    alphas: bytes = b"",
    extra: bytes = b"",
) -> bytes:
    """pixels (RGBA, top row first) as a PNG of a colour type and a depth of 8 or 16 bits. A palette picture takes its
    entries from palette, each pixel's red as the index, and a tRNS chunk of alphas when given. extra: chunks written
    after the header"""
    scale = 257 if depth == 16 else 1  # noqa: PLR2004
    samples: list[tuple[int, ...]]
    if colour == GREY:
        samples = [(p[0] * scale,) for p in pixels]
    elif colour == RGB:
        samples = [tuple(c * scale for c in p[:3]) for p in pixels]
    elif colour == GREY_ALPHA:
        samples = [(p[0] * scale, p[3] * scale) for p in pixels]
    elif colour == RGB_ALPHA:
        samples = [tuple(c * scale for c in p) for p in pixels]
    else:
        samples = [(p[0],) for p in pixels]
    body = ihdr(width, height, depth, colour) + extra
    if colour == PALETTE:
        body += chunk(b"PLTE", b"".join(bytes(e) for e in palette))
        if alphas:
            body += chunk(b"tRNS", alphas)
    body += chunk(b"IDAT", zlib.compress(scanlines(width, height, samples, depth)))
    return SIGNATURE + body + chunk(b"IEND", b"")


# ---- JPEG ----


def marker(code: int, payload: bytes = b"") -> bytes:
    """a marker with its length-prefixed payload (SOI and EOI have none)"""
    head = bytes((0xFF, code))
    return head + struct.pack(">H", len(payload) + 2) + payload if code not in (0xD8, 0xD9) else head


def jpeg_grey(blocks_wide: int = 1, blocks_high: int = 1) -> bytes:
    """a baseline JPEG of one component, 8 by 8 pixels for each block, every block a flat middle grey (a DC difference
    of 0 and an end of block): the decoder gives (128, 128, 128, 255) for every pixel"""
    dqt = marker(0xDB, bytes([0]) + bytes([1] * 64))
    sof = marker(0xC0, struct.pack(">BHHB", 8, blocks_high * 8, blocks_wide * 8, 1) + bytes([1, 0x11, 0]))
    # a table of one code of one bit: the DC category 0, and for the AC table the end of block
    dht_dc = marker(0xC4, bytes([0x00, 1]) + bytes(15) + bytes([0]))
    dht_ac = marker(0xC4, bytes([0x10, 1]) + bytes(15) + bytes([0]))
    sos = marker(0xDA, bytes([1, 1, 0x00, 0, 63, 0]))
    bits = "00" * (blocks_wide * blocks_high)
    bits += "1" * (-len(bits) % 8)
    data = bytes(int(bits[i : i + 8], 2) for i in range(0, len(bits), 8))
    return marker(0xD8) + dqt + sof + dht_dc + dht_ac + sos + data + marker(0xD9)
