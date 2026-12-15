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
"""tga.py: Targa pictures on the renderer's loader (LoadTGA): the image type, the pixel size and colour map, the size,
the id field, the origin bit, and the pixel data (short, with bytes after it, run-length packets across rows), and the
player and actor skin parts that may end early."""

from collections.abc import Iterator

from loaders.cases import Case, Drop, Expect, Ok, Refuse
from loaders.formats import tga
from loaders.formats.common import pixel_hash

CORRUPT = r"^Corrupt tga file \S+"
INT_MAX = 2**31 - 1


def expect(d: tga.Decoded, *, skin: bool, removed: bool) -> Expect:  # noqa: PLR0911
    """what a decoded file says the loader does"""
    if d.status == "ok":
        marks = {"removed": "0"} if skin else {}
        return Ok({"width": str(d.width), "height": str(d.height), "pixels": pixel_hash(d.pixels), **marks})
    if d.status == "type":
        return Drop(rf"LoadTGA: Only type 2 and 10 targa RGB images supported {d.info}")
    if d.status == "format":
        return Drop(r"LoadTGA: Only 32 or 24 bit images supported \(no colormaps\)")
    if d.status == "size":
        return Drop(rf"LoadTGA: bad image size {d.width}x{d.height} in \S+")
    if not skin:
        return Drop(CORRUPT)
    marks = {"removed": "1" if removed else "0"}
    if d.pixels:
        return Ok({"width": str(d.width), "height": str(d.height), "pixels": pixel_hash(d.pixels), **marks})
    return Refuse(r"^$", marks)


def picture(
    name: str,
    part: str,
    doc: str,
    data: bytes,
    was: str = "accept",
    *,
    skin: str = "",
    known: str = "",
) -> Case:
    """a file and what the loader makes of it, as the format's decoder says. skin: the folder of a skin part named
    body_x.tga there (players/..., or a folder of an actor)"""
    d = tga.decode(data, skin_part=bool(skin))
    return Case(
        name,
        part,
        doc,
        data,
        expect(d, skin=bool(skin), removed=bool(skin)),
        was,
        loader="tga",
        folder=skin or "pics",
        ext="tga",
        leaf="body_x.tga" if skin else "",
        known=known,
    )


def with_header(t: tga.Tga, **over: int) -> tga.Tga:
    """the file with header fields written over"""
    for k, v in over.items():
        setattr(t.head, k, v)
    return t


def base(w: int = 4, h: int = 3, **kw: object) -> tga.Tga:
    return tga.make(w, h, tga.gradient(w, h), **kw)  # type: ignore[arg-type]


def type_cases() -> Iterator[Case]:
    yield picture("tga.type.raw_32", "TGA-01", "a 32-bit picture of type 2", base().build())
    yield picture("tga.type.rle_32", "TGA-01", "a 32-bit picture of type 10", base(rle=True).build())
    yield picture("tga.type.raw_24", "TGA-02", "a 24-bit picture of type 2", base(bits=24).build())
    yield picture("tga.type.rle_24", "TGA-02", "a 24-bit picture of type 10", base(bits=24, rle=True).build())
    for t in (0, 1, 3, 9, 11, 32, 255):
        yield picture(f"tga.type.{t}", "TGA-01", f"a picture of type {t}", base(image_type=t).build(), "drop")
    for bits in (8, 15, 16, 31, 33, 48, 0):
        yield picture(
            f"tga.depth.{bits}",
            "TGA-02",
            f"a picture of type 2 with {bits} bits a pixel",
            base(pixel_size=bits).build(),
            "drop",
        )
    yield picture(
        "tga.depth.colormap_type_1",
        "TGA-02",
        "a picture whose colour map type is 1",
        base(colormap_type=1).build(),
        "drop",
    )
    yield picture(
        "tga.depth.colormap_type_2",
        "TGA-02",
        "a picture whose colour map type is 2",
        base(colormap_type=2).build(),
        "drop",
    )
    yield picture(
        "tga.depth.colormap_fields_ignored",
        "TGA-02",
        "a picture with no colour map whose colour map fields are not 0 (not read)",
        base(colormap_index=5, colormap_length=9, colormap_size=24).build(),
    )
    for attributes in (0, 8, 0x20, 0x28, 0xFF):
        yield picture(
            f"tga.depth.attributes_{attributes:02x}",
            "TGA-02",
            f"a 32-bit picture with attribute bits {attributes:#04x}",
            base(attributes=attributes).build(),
        )
    yield picture(
        "tga.depth.alpha_kept_32",
        "TGA-02",
        "a 32-bit picture with alpha 0 and 255 pixels",
        tga.make(2, 1, [(1, 2, 3, 0), (4, 5, 6, 255)]).build(),
    )
    yield picture(
        "tga.depth.alpha_255_24",
        "TGA-02",
        "a 24-bit picture: alpha 255",
        tga.make(2, 1, [(1, 2, 3, 255), (4, 5, 6, 255)], bits=24).build(),
    )
    short = base().build()[:10]
    yield picture("tga.type.header_cut", "TGA-01", "the first 10 bytes of a picture", short, "accept-unsafe")
    yield picture(
        "tga.type.header_17", "TGA-01", "the first 17 bytes of a picture", base().build()[:17], "accept-unsafe"
    )


def size_cases() -> Iterator[Case]:
    for w, h in ((1, 1), (8192, 1), (1, 8192), (2, 2), (3, 5), (64, 64)):
        yield picture(
            f"tga.size.valid_{w}x{h}", "TGA-03", f"a picture of {w} by {h}", tga.make(w, h, tga.gradient(w, h)).build()
        )
    yield picture(
        "tga.size.valid_rle_8192x1",
        "TGA-03",
        "a run-length picture of 8192 by 1",
        tga.make(8192, 1, tga.gradient(8192, 1), rle=True).build(),
    )
    for w, h in ((0, 5), (5, 0), (0, 0)):
        yield picture(
            f"tga.size.{w}x{h}",
            "TGA-03",
            f"a picture whose header says {w} by {h}",
            with_header(tga.make(1, 1, tga.gradient(1, 1)), width=w, height=h).build(),
            "accept-unsafe",
        )
    for w, h in ((8193, 1), (1, 8193), (65535, 1), (1, 65535), (8193, 8193)):
        yield picture(
            f"tga.size.{w}x{h}",
            "TGA-03",
            f"a picture whose header says {w} by {h}",
            with_header(tga.make(1, 1, tga.gradient(1, 1)), width=w, height=h).build(),
            "accept",
            known="D-11",
        )


def id_cases() -> Iterator[Case]:
    for n in (0, 1, 77, 255):
        yield picture(
            f"tga.id.length_{n}",
            "TGA-04",
            f"a picture with an id field of {n} bytes",
            base(ident=bytes(range(n))).build(),
        )
    yield picture(
        "tga.id.past_file",
        "TGA-04",
        "an id length of 200 in a file that ends after 10 bytes of it",
        tga.Tga(tga.header(4, 3, id_length=200), bytes(10), skip_id_length=True).build(),
        "accept-unsafe",
    )
    yield picture(
        "tga.id.past_file_exact",
        "TGA-04",
        "an id field that ends where the file does, and no pixels",
        tga.Tga(tga.header(1, 1), bytes(40)).build(),
        "accept-unsafe",
    )
    yield picture(
        "tga.id.length_255_no_ident",
        "TGA-04",
        "an id length of 255 and 4 bytes of pixels after the header",
        tga.Tga(tga.header(1, 1, id_length=255), b"", bytes(4), skip_id_length=True).build(),
        "accept-unsafe",
    )


def origin_cases() -> Iterator[Case]:
    for label, attributes in (("bottom", 0x08), ("top", 0x28), ("right", 0x18), ("top_right", 0x38)):
        yield picture(
            f"tga.origin.{label}",
            "TGA-05",
            f"a picture whose origin bits say {label}: the rows are bottom-up all the same",
            base(attributes=attributes).build(),
        )
    yield picture(
        "tga.origin.rle_top",
        "TGA-05",
        "a run-length picture with the top origin bit",
        base(attributes=0x28, rle=True).build(),
    )
    yield picture(
        "tga.origin.x_y_origin",
        "TGA-05",
        "a picture whose x and y origin fields are not 0 (not read)",
        base(x_origin=100, y_origin=200).build(),
    )


def data_cases() -> Iterator[Case]:
    good = base()
    yield picture("tga.data.exact", "TGA-06", "pixels that fill the file", good.build())
    yield picture("tga.data.trailing", "TGA-06", "bytes after the pixels", base(trailing=bytes(range(50))).build())
    footer = b"\0\0\0\0\0\0\0\0TRUEVISION-XFILE.\0"
    yield picture(
        "tga.data.footer",
        "TGA-06",
        "the 26-byte footer of version 2 files after the pixels",
        base(trailing=footer).build(),
    )
    yield picture(
        "tga.data.rle_footer", "TGA-06", "the footer after run-length pixels", base(rle=True, trailing=footer).build()
    )
    flat = tga.solid(9, 4, (10, 20, 30, 255))
    yield picture("tga.data.rle_runs", "TGA-06", "a picture of runs", tga.make(9, 4, flat, rle=True).build())
    for label, w, h in (("wide", 300, 3), ("tall", 3, 300)):
        yield picture(
            f"tga.data.rle_long_runs_{label}",
            "TGA-06",
            f"long runs of equal pixels in a {w} by {h} picture",
            tga.make(w, h, tga.solid(w, h, (1, 2, 3, 4)), rle=True).build(),
        )
    mixed = [(i // 3 % 5 * 40, i % 7 * 30, 5, 255 - i % 9) for i in range(7 * 5)]
    yield picture(
        "tga.data.rle_raw_and_runs",
        "TGA-06",
        "raw packets and run packets in one picture",
        tga.make(7, 5, mixed, rle=True).build(),
    )
    yield picture(
        "tga.data.rle_across_rows",
        "TGA-06",
        "run-length packets that go on over the end of a row",
        tga.make(7, 5, mixed, rle=True, across_rows=True).build(),
    )
    yield picture(
        "tga.data.rle_across_rows_runs",
        "TGA-06",
        "a run of 20 pixels in a picture 6 wide",
        tga.make(6, 5, tga.solid(6, 5, (9, 9, 9, 9)), rle=True, across_rows=True).build(),
    )
    over = tga.Tga(
        tga.header(2, 1, tga.TYPE_RLE), data=bytes([0x83, 1, 2, 3, 4])
    )  # a run of 4 in a row of 2: the picture ends
    yield picture(
        "tga.data.rle_packet_past_end", "TGA-06", "a run packet longer than what is left of the picture", over.build()
    )
    yield picture(
        "tga.data.rle_after_end",
        "TGA-06",
        "packets after the last pixel",
        tga.Tga(tga.header(2, 1, tga.TYPE_RLE), data=bytes([0x81, 1, 2, 3, 4, 0x00, 9, 9, 9, 9])).build(),
    )
    # short data
    for label, kw in (("raw", {}), ("rle", {"rle": True})):
        data = base(**kw).build()
        yield picture(
            f"tga.data.short_{label}_1", "TGA-06", f"a {label} picture one byte short", data[:-1], "accept-unsafe"
        )
        yield picture(
            f"tga.data.short_{label}_half",
            "TGA-06",
            f"a {label} picture cut in the middle",
            data[: len(data) // 2 + 4],
            "accept-unsafe",
        )
        yield picture(
            f"tga.data.short_{label}_header_only",
            "TGA-06",
            f"a {label} picture of its header",
            data[:18],
            "accept-unsafe",
        )
    yield picture(
        "tga.data.short_24", "TGA-06", "a 24-bit picture one byte short", base(bits=24).build()[:-1], "accept-unsafe"
    )
    yield picture(
        "tga.data.rle_packet_cut",
        "TGA-06",
        "a run packet with no pixel after it",
        tga.Tga(tga.header(2, 1, tga.TYPE_RLE), data=bytes([0x81])).build(),
        "accept-unsafe",
    )
    yield picture(
        "tga.data.rle_raw_cut",
        "TGA-06",
        "a raw packet of 2 with one pixel after it",
        tga.Tga(tga.header(2, 1, tga.TYPE_RLE), data=bytes([0x01, 1, 2, 3, 4])).build(),
        "accept-unsafe",
    )
    huge = tga.header(8192, 8192, tga.TYPE_RAW)
    yield picture(
        "tga.data.huge_claim_raw",
        "TGA-06",
        "a header of 8192 by 8192 and a few bytes of pixels",
        tga.Tga(huge, data=bytes(64)).build(),
        "accept-unsafe",
    )
    yield picture(
        "tga.data.huge_claim_rle",
        "TGA-06",
        "a run-length header of 8192 by 8192 and a few bytes of packets",
        tga.Tga(tga.header(8192, 8192, tga.TYPE_RLE), data=bytes(64)).build(),
        "accept-unsafe",
    )


def skin_cases() -> Iterator[Case]:
    """the player and actor skin parts (names with legs_, body_ or head_) that end early: all-zero pixels, and the
    file removed from the home folder so that it is fetched again"""
    for folder in ("players/male_x", "models/actors/thug"):
        tag = folder.split("/")[0]
        good = base(rle=False).build()
        yield picture(
            f"tga.skin.{tag}_whole", "TGA-06", f"a whole skin part under {folder}: kept, and loaded", good, skin=folder
        )
        yield picture(
            f"tga.skin.{tag}_short_raw",
            "TGA-06",
            f"a raw skin part under {folder} that ends early: zero pixels, the file removed",
            good[:-5],
            "accept-unsafe",
            skin=folder,
        )
        yield picture(
            f"tga.skin.{tag}_short_rle",
            "TGA-06",
            f"a run-length skin part under {folder} that ends early",
            base(rle=True).build()[:-3],
            "accept-unsafe",
            skin=folder,
        )
        yield picture(
            f"tga.skin.{tag}_header_only",
            "TGA-06",
            f"a skin part under {folder} of only a header",
            good[:18],
            "accept-unsafe",
            skin=folder,
        )
        yield picture(
            f"tga.skin.{tag}_cut_header",
            "TGA-06",
            f"a skin part under {folder} cut inside its header: no size, no pixels",
            good[:9],
            "accept-unsafe",
            skin=folder,
        )
        big = tga.Tga(tga.header(4096, 4096), data=bytes(100)).build()
        yield picture(
            f"tga.skin.{tag}_too_large_to_zero",
            "TGA-06",
            f"a skin part under {folder} of 4096 by 4096 that ends early: no pixels (over 16 MB), the file removed",
            big,
            "accept-unsafe",
            skin=folder,
        )
        yield picture(
            f"tga.skin.{tag}_bad_type",
            "TGA-01",
            f"a skin part under {folder} of a type the loader refuses",
            base(image_type=3).build(),
            "drop",
            skin=folder,
        )
    colour = tga.gradient(2, 2)
    yield picture(
        "tga.skin.zero_pixels_alpha",
        "TGA-06",
        "a short skin part is zero in every byte, alpha too",
        tga.make(2, 2, colour).build()[:-1],
        "accept-unsafe",
        skin="players/male_x",
    )


def cases() -> Iterator[Case]:
    yield from type_cases()
    yield from size_cases()
    yield from id_cases()
    yield from origin_cases()
    yield from data_cases()
    yield from skin_cases()
