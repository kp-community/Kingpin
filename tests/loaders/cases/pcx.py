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
"""pcx.py: PCX pictures on the renderer's loader (LoadPCX): the header, the size, the run-length packed rows, the
palette in the last 768 bytes, and the planes."""

from collections.abc import Iterator

from loaders.cases import Case, Ok, Refuse
from loaders.formats import pcx
from loaders.formats.common import pixel_hash

BAD = r"^Bad pcx file \S+\.pcx\s*$"  # the loader's line at the default level
MALFORMED = r"^$"  # packed data that ends early is said at the developer level only


def ramp(width: int, height: int) -> bytes:
    """indexes that differ from one pixel to the next, so a pixel in the wrong place shows"""
    return bytes((x * 7 + y * 13) % 256 for y in range(height) for x in range(width))


def picture(name: str, part: str, doc: str, data: bytes, was: str = "") -> Case:
    """a file and what the loader makes of it, as the format's own decoder says"""
    d = pcx.decode(data)
    if isinstance(d, str):
        want: Ok | Refuse = Refuse(MALFORMED if d == "malformed" else BAD)
        was = was or ("accept-unsafe" if d == "malformed" else "drop")
    else:
        want = Ok(
            {
                "width": str(d.width),
                "height": str(d.height),
                "pixels": pixel_hash(d.pixels),
                "palette": pixel_hash(d.palette),
            }
        )
    return Case(name, part, doc, data, want, was or "accept", loader="pcx", folder="pics", ext="pcx")


def made(over: dict[str, int]) -> pcx.Pcx:
    """a small picture with header fields written over"""
    p = pcx.make(4, 3, ramp(4, 3))
    for k, v in over.items():
        setattr(p.head, k, v)
    return p


def header_cases() -> Iterator[Case]:
    good = pcx.make(4, 3, ramp(4, 3))
    yield picture("pcx.header.valid", "PCX-01", "a picture of 4 by 3 pixels", good.build())
    data = good.build()
    for label, over in (
        ("manufacturer", {"manufacturer": 0x0B}),
        ("version_3", {"version": 3}),
        ("version_4", {"version": 4}),
        ("encoding_0", {"encoding": 0}),
        ("encoding_3", {"encoding": 3}),
        ("bits_4", {"bits_per_pixel": 4}),
        ("bits_24", {"bits_per_pixel": 24}),
    ):
        yield picture(
            f"pcx.header.{label}",
            "PCX-01",
            f"a picture whose header says {over}",
            made(over).build(),
        )
    for n in (0, 127, 128, 895):
        yield picture(
            f"pcx.header.length_{n}",
            "PCX-01",
            f"the first {n} bytes of a picture: shorter than a header and a palette",
            data[:n],
        )
    yield picture(
        "pcx.header.no_data",
        "PCX-01",
        "a header and a palette with no packed rows",
        pcx.Pcx(pcx.header(1, 1), b"").build(),
    )


def size_cases() -> Iterator[Case]:
    for w, h in ((1, 1), (2, 1), (1, 2), (639, 479), (639, 1), (1, 479), (100, 100)):
        yield picture(
            f"pcx.size.valid_{w}x{h}", "PCX-02", f"a picture of {w} by {h}", pcx.make(w, h, ramp(w, h)).build()
        )
    for label, over in (
        ("xmax_640", {"xmax": 640}),
        ("ymax_480", {"ymax": 480}),
        ("xmax_65535", {"xmax": 65535}),
        ("ymax_65535", {"ymax": 65535}),
    ):
        yield picture(f"pcx.size.{label}", "PCX-02", f"a header with {over}", made(over).build())
    wide = pcx.make(4, 3, ramp(4, 3), xmin=7, ymin=9)
    yield picture(
        "pcx.size.origin_ignored",
        "PCX-02",
        "a picture whose xmin and ymin are not 0 (the size is xmax and ymax plus 1)",
        wide.build(),
    )


def run_cases() -> Iterator[Case]:
    flat = bytes([9]) * 63
    yield picture(
        "pcx.runs.run_of_63", "PCX-03", "a row of 63 equal bytes packed as one run", pcx.make(63, 1, flat).build()
    )
    yield picture(
        "pcx.runs.run_of_64", "PCX-03", "a row of 64 equal bytes (two runs)", pcx.make(64, 1, bytes([9]) * 64).build()
    )
    yield picture(
        "pcx.runs.high_literal",
        "PCX-03",
        "bytes of 0xC0 and over, each packed as a run of one",
        pcx.make(4, 2, bytes([0xC0, 0xFF, 0xC1, 3] * 2)).build(),
    )
    yield picture(
        "pcx.runs.within_row",
        "PCX-03",
        "runs and single bytes in one row",
        pcx.make(8, 1, bytes([1, 1, 1, 2, 3, 3, 4, 5])).build(),
    )
    head = pcx.header(4, 2)
    across = pcx.Pcx(head, bytes([0xC0 | 6, 7, 1, 2, 3, 4]))  # a run of 6 in a row of 4: cut at the row
    yield picture(
        "pcx.runs.cut_at_row_end",
        "PCX-03",
        "a run of 6 in a row of 4 pixels: it stops at the row's end",
        across.build(),
    )
    zero = pcx.Pcx(head, bytes([0xC0, 5, 1, 1, 1, 1, 2, 2, 2, 2]))  # a run of 0: no pixels, the byte is consumed
    yield picture("pcx.runs.count_zero", "PCX-03", "a run count of 0 gives no pixel", zero.build())
    yield picture(
        "pcx.runs.extra_data",
        "PCX-03",
        "packed bytes after the last row",
        pcx.Pcx(head, bytes([1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9])).build(),
    )
    yield picture(
        "pcx.runs.one_byte_short",
        "PCX-03",
        "packed data one byte short of the last row",
        pcx.Pcx(head, bytes([1, 2, 3, 4, 5, 6, 7])).build(),
    )
    yield picture(
        "pcx.runs.run_without_byte",
        "PCX-03",
        "a run count with no byte after it, at the end of the data",
        pcx.Pcx(head, bytes([1, 2, 3, 4, 5, 6, 7, 0xC2])).build(),
    )
    yield picture("pcx.runs.empty", "PCX-03", "no packed bytes for a picture of 4 by 2", pcx.Pcx(head, b"").build())


def palette_cases() -> Iterator[Case]:
    odd = bytes((i * 5 + 1) % 256 for i in range(pcx.PALETTE_SIZE))
    yield picture(
        "pcx.palette.any_bytes",
        "PCX-04",
        "a palette that is not a ramp: the last 768 bytes are taken as they are",
        pcx.make(4, 3, ramp(4, 3), palette=odd).build(),
    )
    good = pcx.make(4, 3, ramp(4, 3)).build()
    yield picture(
        "pcx.palette.missing",
        "PCX-04",
        "no palette: the end of the packed data is taken for it, and the rows end early",
        good[: -pcx.PALETTE_SIZE],
    )
    long_rows = pcx.make(100, 40, bytes((i * 31) % 191 for i in range(4000)))
    long_rows.palette = b""
    yield picture(
        "pcx.palette.missing_long",
        "PCX-04",
        "no palette, and enough packed data that the last 768 bytes of it are taken for one",
        long_rows.build(),
    )
    for planes in (1, 3, 4):
        yield picture(
            f"pcx.planes.{planes}",
            "PCX-05",
            f"a picture whose header says {planes} planes (the loader reads one)",
            pcx.make(4, 3, ramp(4, 3), color_planes=planes).build(),
        )
    yield picture(
        "pcx.planes.bytes_per_line",
        "PCX-05",
        "a bytes_per_line that is not the width (not read)",
        pcx.make(4, 3, ramp(4, 3), bytes_per_line=1000).build(),
    )


def cases() -> Iterator[Case]:
    yield from header_cases()
    yield from size_cases()
    yield from run_cases()
    yield from palette_cases()
