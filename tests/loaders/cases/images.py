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
"""images.py: the renderer's image lookup (GL_FindImage) and the PNG and JPEG decoder: the length of a name, small and
large pictures, the folders' types, and PNG or JPEG files beside an original picture, which replace it."""

import zlib
from collections.abc import Iterator, Sequence

from loaders.cases import Case, Drop, Expect, Ok, Refuse
from loaders.formats import pcx, png, tga
from loaders.formats.common import pixel_hash
from loaders.formats.png import RGBA

# the decoder's reasons (stb_image.h 2.34, as vendored)
SHORT = r"^file too short$"
CHUNK = r"^a chunk is longer than the file$"


def rgba_bytes(pixels: Sequence[RGBA]) -> bytes:
    return b"".join(bytes(p) for p in pixels)


def distinct(w: int, h: int, *, alpha: bool = True) -> list[RGBA]:
    """pixels that differ from one another (and, with alpha, in alpha)"""
    return [
        (
            (x * 37 + y * 11) % 256,
            (x * 5 + y * 71) % 256,
            (x * 3 + y * 17 + 9) % 256,
            255 - (x + y) % 64 if alpha else 255,
        )
        for y in range(h)
        for x in range(w)
    ]


def decoded(  # noqa: PLR0917 (a case is named, described, made and expected)
    name: str, part: str, doc: str, data: bytes, ext: str, want: Expect, was: str = "n/a"
) -> Case:
    return Case(name, part, doc, data, want, was, loader="decode", folder="textures/gen", ext=ext)


def decoded_ok(  # noqa: PLR0917 (a case is named, described, made and expected)
    name: str, doc: str, data: bytes, ext: str, w: int, h: int, pixels: bytes
) -> Case:
    return decoded(
        name, "IMG-REP", doc, data, ext, Ok({"width": str(w), "height": str(h), "pixels": pixel_hash(pixels)})
    )


def png_cases() -> Iterator[Case]:
    w, h = 5, 3
    px = distinct(w, h)
    opaque = distinct(w, h, alpha=False)
    yield decoded_ok("img.png.rgba8", "an 8-bit RGBA PNG", png.make(w, h, px), "png", w, h, rgba_bytes(px))
    yield decoded_ok(
        "img.png.rgb8", "an 8-bit RGB PNG: alpha 255", png.make(w, h, opaque, png.RGB), "png", w, h, rgba_bytes(opaque)
    )
    grey = [(p[0], p[0], p[0], 255) for p in opaque]
    yield decoded_ok(
        "img.png.grey8", "an 8-bit grey PNG", png.make(w, h, opaque, png.GREY), "png", w, h, rgba_bytes(grey)
    )
    ga = [(p[0], p[0], p[0], p[3]) for p in px]
    yield decoded_ok(
        "img.png.grey_alpha8",
        "an 8-bit grey and alpha PNG",
        png.make(w, h, px, png.GREY_ALPHA),
        "png",
        w,
        h,
        rgba_bytes(ga),
    )
    yield decoded_ok(
        "img.png.rgba16",
        "a 16-bit RGBA PNG: reduced to 8 bits",
        png.make(w, h, px, png.RGB_ALPHA, 16),
        "png",
        w,
        h,
        rgba_bytes(px),
    )
    yield decoded_ok(
        "img.png.rgb16", "a 16-bit RGB PNG", png.make(w, h, opaque, png.RGB, 16), "png", w, h, rgba_bytes(opaque)
    )
    palette = [(i * 40 % 256, i * 70 % 256, i * 90 % 256) for i in range(8)]
    idx = [(i % 8, 0, 0, 255) for i in range(w * h)]
    plain = [(*palette[p[0]], 255) for p in idx]
    yield decoded_ok(
        "img.png.palette",
        "a palette PNG with no alpha",
        png.make(w, h, idx, png.PALETTE, palette=palette),
        "png",
        w,
        h,
        rgba_bytes(plain),
    )
    alphas = bytes([0, 128, 255, 10])
    with_alpha = [(*palette[p[0]], alphas[p[0]] if p[0] < len(alphas) else 255) for p in idx]
    yield decoded_ok(
        "img.png.palette_trns",
        "a palette PNG with a tRNS chunk of 4 entries (the others opaque)",
        png.make(w, h, idx, png.PALETTE, palette=palette, alphas=alphas),
        "png",
        w,
        h,
        rgba_bytes(with_alpha),
    )
    one = [(10, 20, 30, 40)]
    yield decoded_ok("img.png.one_pixel", "a PNG of 1 by 1", png.make(1, 1, one), "png", 1, 1, rgba_bytes(one))
    wide = distinct(8192, 1)
    yield decoded_ok(
        "img.png.wide_8192", "a PNG of 8192 by 1", png.make(8192, 1, wide), "png", 8192, 1, rgba_bytes(wide)
    )
    tall = distinct(1, 8192)
    yield decoded_ok(
        "img.png.tall_8192", "a PNG of 1 by 8192", png.make(1, 8192, tall), "png", 1, 8192, rgba_bytes(tall)
    )
    good = png.make(w, h, px)
    yield decoded_ok(
        "img.png.text_chunk_before_data",
        "a text chunk between the header and the data",
        png.make(w, h, px, extra=png.chunk(b"tEXt", b"k\0v")),
        "png",
        w,
        h,
        rgba_bytes(px),
    )
    yield decoded_ok(
        "img.png.trailing_after_iend", "bytes after the end chunk", good + bytes(50), "png", w, h, rgba_bytes(px)
    )
    yield decoded_ok(
        "img.png.bad_header_checksum",
        "a header chunk whose checksum is 0 (not checked)",
        good[:29] + bytes(4) + good[33:],
        "png",
        w,
        h,
        rgba_bytes(px),
    )


def png_refusal_cases() -> Iterator[Case]:
    good = png.make(5, 3, distinct(5, 3))
    for n in (0, 1, 7):
        yield decoded(f"img.png.length_{n}", "IMG-REP", f"the first {n} bytes of a PNG", good[:n], "png", Refuse(SHORT))
    yield decoded(
        "img.png.signature",
        "IMG-REP",
        "a PNG whose signature is wrong in its last byte",
        good[:7] + b"\x0b" + good[8:],
        "png",
        Refuse(r"^unknown image type$"),
    )
    idat = good.index(b"IDAT") - 4
    yield decoded(
        "img.png.idat_longer_than_file",
        "IMG-REP",
        "an IDAT chunk that declares 0x7fffffff bytes (the decoder would grow its buffer to that)",
        good[:idat] + (0x7FFFFFFF).to_bytes(4, "big") + good[idat + 4 :],
        "png",
        Refuse(CHUNK),
    )
    yield decoded(
        "img.png.chunk_one_byte_long",
        "IMG-REP",
        "an IDAT chunk that is one byte longer than the file holds",
        good[:idat] + (len(good) - idat).to_bytes(4, "big") + good[idat + 4 : -12],
        "png",
        Refuse(CHUNK),
    )
    yield decoded(
        "img.png.cut_in_data",
        "IMG-REP",
        "a PNG cut in the middle of its image data",
        good[: idat + 14],
        "png",
        Refuse(CHUNK),
    )
    tail = good[:-12] + (2).to_bytes(4, "big") + b"tEXt" + b"kv"
    yield decoded(
        "img.png.last_chunk_without_checksum",
        "IMG-REP",
        "a PNG whose last chunk has its header and data but no checksum, with 10 bytes left from its start",
        tail,
        "png",
        Refuse(r"^PNG chunk not known$"),
    )
    yield decoded(
        "img.png.cut_after_header",
        "IMG-REP",
        "a PNG of its signature and header only",
        good[:33],
        "png",
        Refuse(r"^PNG chunk not known$"),
    )
    corrupt = bytearray(good)
    for i in range(idat + 10, idat + 18):
        corrupt[i] ^= 0xFF
    yield decoded(
        "img.png.corrupt_data",
        "IMG-REP",
        "a PNG whose compressed data has damaged bytes",
        bytes(corrupt),
        "png",
        Refuse(r"^PNG chunk not known$"),
    )
    yield decoded(
        "img.png.zero_width",
        "IMG-REP",
        "a PNG whose header says 0 by 3",
        png.ihdr(0, 3, 8, 6).join([png.SIGNATURE, png.chunk(b"IDAT", zlib.compress(b"")) + png.chunk(b"IEND", b"")]),
        "png",
        Refuse(r"^0-pixel image$"),
    )
    yield decoded(
        "img.png.huge",
        "IMG-REP",
        "a PNG whose header says 100000 by 100000",
        png.SIGNATURE
        + png.ihdr(100000, 100000, 8, 6)
        + png.chunk(b"IDAT", zlib.compress(bytes(100)))
        + png.chunk(b"IEND", b""),
        "png",
        Refuse(r"^too large$"),
    )
    yield decoded(
        "img.png.just_over_8192",
        "IMG-REP",
        "a PNG whose header says 8193 by 1",
        png.SIGNATURE
        + png.ihdr(8193, 1, 8, 6)
        + png.chunk(b"IDAT", zlib.compress(bytes(8193 * 4 + 1)))
        + png.chunk(b"IEND", b""),
        "png",
        Refuse(r"^too large$"),
    )
    yield decoded(
        "img.png.bad_depth",
        "IMG-REP",
        "a PNG whose bit depth is 3",
        png.SIGNATURE + png.ihdr(2, 2, 3, 6) + png.chunk(b"IDAT", zlib.compress(bytes(20))) + png.chunk(b"IEND", b""),
        "png",
        Refuse(r"^1/2/4/8/16-bit only$"),
    )
    yield decoded(
        "img.png.no_data",
        "IMG-REP",
        "a PNG with a header and an end and no image data",
        png.SIGNATURE + png.ihdr(2, 2, 8, 6) + png.chunk(b"IEND", b""),
        "png",
        Refuse(r"^no IDAT$"),
    )
    yield decoded(
        "img.png.palette_missing",
        "IMG-REP",
        "a palette PNG with no PLTE chunk",
        png.SIGNATURE + png.ihdr(2, 2, 8, 3) + png.chunk(b"IDAT", zlib.compress(bytes(6))) + png.chunk(b"IEND", b""),
        "png",
        Refuse(r"^no PLTE$"),
    )


def jpeg_cases() -> Iterator[Case]:
    grey = bytes([128, 128, 128, 255])
    for bw, bh in ((1, 1), (2, 1), (1, 3)):
        yield decoded_ok(
            f"img.jpeg.grey_{bw * 8}x{bh * 8}",
            f"a baseline JPEG of {bw * 8} by {bh * 8}, one flat grey component",
            png.jpeg_grey(bw, bh),
            "jpg",
            bw * 8,
            bh * 8,
            grey * (bw * 8 * bh * 8),
        )
    good = png.jpeg_grey()
    yield decoded("img.jpeg.length_7", "IMG-REP", "the first 7 bytes of a JPEG", good[:7], "jpg", Refuse(SHORT))
    yield decoded(
        "img.jpeg.cut_in_header",
        "IMG-REP",
        "a JPEG cut in the middle of its tables",
        good[:30],
        "jpg",
        Refuse(r"^no SOF$"),
    )
    yield decoded(
        "img.jpeg.no_scan",
        "IMG-REP",
        "a JPEG with its tables and no scan",
        good[: good.index(b"\xff\xda")],
        "jpg",
        Refuse(r"^expected marker$"),
    )
    yield decoded(
        "img.jpeg.zero_size",
        "IMG-REP",
        "a JPEG whose frame header says 0 by 0",
        good.replace(b"\xff\xc0\x00\x0b\x08\x00\x08\x00\x08", b"\xff\xc0\x00\x0b\x08\x00\x00\x00\x00"),
        "jpg",
        Refuse(r"^no header height$"),
    )
    yield decoded(
        "img.jpeg.no_soi",
        "IMG-REP",
        "a JPEG with its first byte changed",
        b"\x00" + good[1:],
        "jpg",
        Refuse(r"^unknown image type$"),
    )


def named(folder: str, length: int, ext: str) -> str:
    """a leaf that makes the case's file name (folder/c0000/leaf) exactly this many characters"""
    return "a" * (length - len(f"{folder}/c0000/") - len(ext) - 1) + "." + ext


def find(  # noqa: PLR0917 (a case is named, described, made and expected)
    name: str,
    part: str,
    doc: str,
    data: bytes,
    want: Expect,
    was: str = "accept",
    *,
    ext: str = "tga",
    itype: str = "wall",
    extras: dict[str, bytes] | None = None,
    leaf: str = "",
    folder: str = "textures/gen",
    ask: str = "",
) -> Case:
    return Case(
        name,
        part,
        doc,
        data,
        want,
        was,
        loader="find",
        folder=folder,
        ext=ext,
        itype=itype,
        extras=extras or {},
        leaf=leaf,
        ask=ask,
    )


def shown(w: int, h: int, alpha: int = 0) -> Ok:
    return Ok({"width": str(w), "height": str(h), "alpha": str(alpha), "upload": f"{w}x{h}"})


def name_cases() -> Iterator[Case]:
    data = tga.make(2, 2, tga.gradient(2, 2)).build()
    for length in (30, 62, 63):
        yield find(
            f"img.name.length_{length}",
            "IMG-01",
            f"a picture whose file name has {length} characters",
            data,
            shown(2, 2, 1),
            leaf=named("textures/gen", length, "tga"),
        )
    for length in (64, 65, 100, 150):
        yield find(
            f"img.name.length_{length}",
            "IMG-01",
            f"a picture whose file name has {length} characters",
            data,
            Drop(r"Draw_LoadPic:\s+\S+\s+is too long"),
            "drop",
            leaf=named("textures/gen", length, "tga"),
        )
    pcx_data = pcx.make(2, 2, bytes([1, 2, 3, 4])).build()
    yield find(
        "img.name.pcx_63",
        "IMG-01",
        "a PCX picture whose file name has 63 characters",
        pcx_data,
        Ok({"width": "2", "height": "2"}),
        ext="pcx",
        itype="pic",
        leaf=named("textures/gen", 63, "pcx"),
    )
    yield find(
        "img.name.pcx_64",
        "IMG-01",
        "a PCX picture whose file name has 64 characters",
        pcx_data,
        Drop(r"Draw_LoadPicWithPalette:\s+\S+\s+is too long"),
        "drop",
        ext="pcx",
        itype="pic",
        leaf=named("textures/gen", 64, "pcx"),
    )
    yield find(
        "img.name.short", "IMG-01", "a name of 5 characters or more is looked up", data, shown(2, 2, 1), leaf="a.tga"
    )
    yield find(
        "img.name.missing",
        "IMG-01",
        "a picture that is not there: no image",
        b"",
        Refuse(r"^$"),
        "drop",
        ext="bin",
        ask="tga",
    )


def size_cases() -> Iterator[Case]:
    for w, h in ((1, 1), (2, 2), (1, 7), (3, 5), (16, 16), (256, 256)):
        yield find(
            f"img.size.{w}x{h}",
            "IMG-02",
            f"a picture of {w} by {h}",
            tga.make(w, h, tga.gradient(w, h)).build(),
            Ok({"width": str(w), "height": str(h)}),
        )
    for w, h in ((2048, 2048), (4096, 4), (5000, 3), (8192, 1)):
        yield find(
            f"img.size.huge_{w}x{h}",
            "IMG-02",
            f"a run-length picture of {w} by {h}",
            tga.make(w, h, tga.solid(w, h, (5, 6, 7, 255)), rle=True).build(),
            Ok({"width": str(w), "height": str(h)}),
        )


def folder_cases() -> Iterator[Case]:
    data = tga.make(4, 4, tga.gradient(4, 4)).build()
    types = {"skin": 0, "wall": 2, "pic": 3, "sky": 4, "sprite": 6}
    for t, number in types.items():
        yield find(
            f"img.type.tga_{t}",
            "IMG-03",
            f"a TGA picture looked up as a {t}",
            data,
            Ok({"width": "4", "height": "4", "type": str(number)}),
            itype=t,
            folder="env" if t == "sky" else "pics",
        )
    index = bytes(range(16))
    transparent = bytes([255] * 16)
    yield find(
        "img.type.pcx_pic",
        "IMG-03",
        "a PCX picture looked up as a 2D picture",
        pcx.make(4, 4, index).build(),
        Ok({"width": "4", "height": "4", "alpha": "0"}),
        ext="pcx",
        itype="pic",
        folder="pics",
    )
    yield find(
        "img.type.pcx_index_255",
        "IMG-03",
        "a PCX picture whose indexes are 255: transparent",
        pcx.make(4, 4, transparent).build(),
        Ok({"width": "4", "height": "4", "alpha": "1"}),
        ext="pcx",
        itype="pic",
        folder="pics",
    )
    big = pcx.make(80, 70, bytes(80 * 70))
    yield find(
        "img.type.pcx_pic_large",
        "IMG-03",
        "a PCX picture of 80 by 70 (too large for the scrap)",
        big.build(),
        Ok({"width": "80", "height": "70"}),
        ext="pcx",
        itype="pic",
        folder="pics",
    )
    yield find(
        "img.type.unknown_extension",
        "IMG-03",
        "a name that ends in neither .tga, .pcx, .png nor .jpg: no image",
        data,
        Refuse(r"^$"),
        "drop",
        ext="bin",
        itype="wall",
        ask="bin",
    )


def replacement_cases() -> Iterator[Case]:
    orig = tga.make(8, 8, distinct(8, 8, alpha=False)).build()
    orig_alpha = tga.make(8, 8, distinct(8, 8)).build()
    big = distinct(16, 16, alpha=False)
    big_alpha = distinct(16, 16)
    jpg = png.jpeg_grey(2, 2)  # 16 by 16
    bad_png = png.make(16, 16, big)[:60]
    good_png = png.make(16, 16, big)
    long_chunk = good_png[:41] + (0x7FFFFFFF).to_bytes(4, "big") + good_png[45:]

    def used(w: int, alpha: str, upload: str) -> Ok:
        return Ok({"width": "8", "height": "8", "upload": upload, "alpha": alpha}) if w else Ok()

    cases = (
        (
            "png_replaces",
            "a PNG of 16 by 16 beside an original of 8 by 8: it is drawn, the picture keeps the original's size",
            orig,
            {"png": good_png},
            used(8, "0", "16x16"),
        ),
        (
            "png_alpha_replaces",
            "a PNG with alpha beside an opaque original",
            orig,
            {"png": png.make(16, 16, big_alpha)},
            used(8, "1", "16x16"),
        ),
        ("jpeg_replaces", "a JPEG beside an opaque original: it is drawn", orig, {"jpg": jpg}, used(8, "0", "16x16")),
        (
            "jpeg_not_over_alpha",
            "a JPEG beside an original with alpha: the original stays",
            orig_alpha,
            {"jpg": jpg},
            used(8, "1", "8x8"),
        ),
        (
            "png_over_alpha",
            "a PNG beside an original with alpha: the PNG replaces it",
            orig_alpha,
            {"png": good_png},
            used(8, "0", "16x16"),
        ),
        (
            "png_before_jpeg",
            "a PNG and a JPEG beside an original: the PNG",
            orig,
            {"png": png.make(32, 32, distinct(32, 32, alpha=False)), "jpg": jpg},
            used(8, "0", "32x32"),
        ),
        ("corrupt_png", "a damaged PNG beside an original: the original", orig, {"png": bad_png}, used(8, "0", "8x8")),
        (
            "corrupt_png_valid_jpeg",
            "a damaged PNG and a JPEG beside an original: the JPEG",
            orig,
            {"png": bad_png, "jpg": jpg},
            used(8, "0", "16x16"),
        ),
        (
            "png_chunk_too_long",
            "a PNG whose data chunk is longer than the file, beside an original: the original",
            orig,
            {"png": long_chunk},
            used(8, "0", "8x8"),
        ),
    )
    for label, doc, original, extras, want in cases:
        yield find(f"img.rep.{label}", "IMG-REP", doc, original, want, "n/a", extras=extras)
    yield find(
        "img.rep.png_only",
        "IMG-REP",
        "a PNG and no original: the size is the PNG's",
        good_png,
        Ok({"width": "16", "height": "16", "upload": "16x16", "alpha": "0"}),
        "n/a",
        ext="png",
        ask="tga",
    )
    yield find(
        "img.rep.jpeg_only",
        "IMG-REP",
        "a JPEG and no original",
        jpg,
        Ok({"width": "16", "height": "16", "upload": "16x16", "alpha": "0"}),
        "n/a",
        ext="jpg",
        ask="tga",
    )
    yield find(
        "img.rep.corrupt_png_only",
        "IMG-REP",
        "a damaged PNG and no original: no image",
        bad_png,
        Refuse(r"can.t decode \S+\.png: a chunk is longer than the file"),
        "n/a",
        ext="png",
        ask="tga",
    )
    pcx_orig = pcx.make(8, 8, bytes(range(64)))
    yield find(
        "img.rep.png_for_pcx",
        "IMG-REP",
        "a PNG beside an original PCX of the same name",
        pcx_orig.build(),
        used(8, "0", "16x16"),
        "n/a",
        ext="pcx",
        itype="skin",
        extras={"png": good_png},
    )
    for label, colour, depth in (
        ("rgb", png.RGB, 8),
        ("grey", png.GREY, 8),
        ("rgba16", png.RGB_ALPHA, 16),
        ("grey_alpha", png.GREY_ALPHA, 8),
    ):
        alpha = "1" if colour in (png.RGB_ALPHA, png.GREY_ALPHA) else "0"
        yield find(
            f"img.rep.png_{label}",
            "IMG-REP",
            f"a {label} PNG beside an original",
            orig,
            used(8, alpha, "16x16"),
            "n/a",
            extras={"png": png.make(16, 16, big_alpha, colour, depth)},
        )


def cases() -> Iterator[Case]:
    yield from png_cases()
    yield from png_refusal_cases()
    yield from jpeg_cases()
    yield from name_cases()
    yield from size_cases()
    yield from folder_cases()
    yield from replacement_cases()
