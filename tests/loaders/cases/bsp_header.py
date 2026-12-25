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
"""bsp_header.py: the map's header and the places of its lumps, on the renderer's map loader and the collision map
loader: the file's length, the ident and version, a lump inside the file or not, a lump that is not a whole number of
records, an empty lump's offset, the lumps in another order or off a 4-byte boundary, the lumps one loader does not
read, the checksum, loading a map again, and a map with an overlay."""

import hashlib
import random
import struct
from collections.abc import Iterator

from gen import bsp as gen_bsp
from loaders.cases import Case, Drop, Expect, Ok, cm_areas
from loaders.formats import bsp, cmworld
from loaders.formats.common import Layout, block_checksum
from loaders.formats.gltf import triangle

FUNNY = r"funny lump size in maps/c\d+\.bsp"  # the renderer's message names the file
FUNNY_CM = r"funny lump size"  # the collision loader's does not
SHORT = r"maps/c\d+\.bsp is shorter than a map's header"
UNKNOWN = r"unknown fileid for maps/c\d+\.bsp"

# the lumps the renderer's map loader reads
READ = (
    bsp.LUMP_VERTEXES,
    bsp.LUMP_EDGES,
    bsp.LUMP_SURFEDGES,
    bsp.LUMP_LIGHTING,
    bsp.LUMP_PLANES,
    bsp.LUMP_TEXINFO,
    bsp.LUMP_FACES,
    bsp.LUMP_LEAFFACES,
    bsp.LUMP_VISIBILITY,
    bsp.LUMP_LEAFS,
    bsp.LUMP_NODES,
    bsp.LUMP_MODELS,
)
# the lumps the collision map loader reads
CM_READ = (
    bsp.LUMP_ENTITIES,
    bsp.LUMP_PLANES,
    bsp.LUMP_VISIBILITY,
    bsp.LUMP_NODES,
    bsp.LUMP_TEXINFO,
    bsp.LUMP_LEAFS,
    bsp.LUMP_LEAFBRUSHES,
    bsp.LUMP_MODELS,
    bsp.LUMP_BRUSHES,
    bsp.LUMP_BRUSHSIDES,
    bsp.LUMP_AREAS,
    bsp.LUMP_AREAPORTALS,
)
RECORDS = tuple(i for i in READ if bsp.item_size(i) > 1)
# the lumps the renderer does not read
UNREAD = (
    bsp.LUMP_ENTITIES,
    bsp.LUMP_LEAFBRUSHES,
    bsp.LUMP_BRUSHES,
    bsp.LUMP_BRUSHSIDES,
    bsp.LUMP_POP,
    bsp.LUMP_AREAPORTALS,
)


def base() -> bsp.Bsp:
    """a lit map with a visibility lump: every lump the renderer reads has something in it"""
    b = bsp.minimal(lit=True)
    b.visibility = struct.pack("<3i", 1, 12, 12) + b"\xff"  # one cluster, its two rows (one byte) in the lump
    return b


def last(lump: int) -> Layout:
    """the lump at the end of the file, which ends with it"""
    return Layout(order=[i for i in range(bsp.HEADER_LUMPS) if i != lump] + [lump])


def name_of(lump: int) -> str:
    return bsp.LUMP_NAMES[lump]


def ok(name: str, part: str, doc: str, b: bsp.Bsp, data: bytes | None = None) -> Case:
    """a map both loaders take, with the values the map says it has"""
    return Case(name, part, doc, b.build() if data is None else data, Ok(), "accept", engine=Ok(), bsp=b)


def refused(
    name: str,
    part: str,
    doc: str,
    data: bytes,
    msg: str,
    *,
    was: str,
    engine: Expect | None = None,
    b: bsp.Bsp | None = None,
    known: str = "",
) -> Case:
    """a file the renderer refuses; engine: what the collision map loader does with it (None: it is not run); b: the
    map, for the values an Ok result of the collision loader has"""
    return Case(name, part, doc, data, Drop(msg), was, engine=engine, bsp=b, known=known)


def cm_funny(lump: int) -> Expect:
    """what the collision loader makes of a damaged lump: the refusal when it reads the lump, else nothing"""
    return Drop(FUNNY_CM) if lump in CM_READ else Ok()


def length_cases() -> Iterator[Case]:
    data = base().build()
    for n in (0, 1, 8, 159):
        yield refused(
            f"bsp.hdr.length_{n}",
            "BSP-HDR-01",
            f"a file of {n} bytes, the start of a map: shorter than the header",
            data[:n],
            UNKNOWN if n < 4 else SHORT,  # noqa: PLR2004 (the ident's size): the renderer picks the loader by the ident
            was="accept-unsafe",
            engine=Drop(SHORT),
        )
    yield ok("bsp.hdr.valid", "BSP-HDR-01", "a map of one face, the smallest the loaders take", base())
    for name, rooms in (("rooms", gen_bsp.two_rooms()), ("rooms_unlit", gen_bsp.two_rooms(lit=False))):
        b = bsp.parse(rooms)
        yield ok(f"bsp.hdr.{name}", "BSP-HDR-01", f"the generated two-room map ({name}), as it is written", b, rooms)


def ident_cases() -> Iterator[Case]:
    for label, ident, msg in (
        ("ibsq", b"IBSQ", UNKNOWN),
        ("zeros", bytes(4), UNKNOWN),
        ("idp2", b"IDP2", r"maps/c\d+\.bsp has wrong version number \(38 should be 8\)"),  # the ident of a model
    ):
        b = base()
        b.ident = ident
        yield refused(
            f"bsp.hdr.ident_{label}",
            "BSP-HDR-02",
            f"a map whose ident is {ident!r}",
            b.build(),
            msg,
            was="drop",
            engine=Drop(r"Map is neither IBSP nor QBSP"),
            b=b,
        )


def version_cases() -> Iterator[Case]:
    for v in (37, 39, 0, -1, 0x7FFFFFFF):
        b = base()
        b.version = v
        wrong = rf"maps/c\d+\.bsp has wrong version number \({v} should be 38\)"
        yield refused(
            f"bsp.hdr.version_{'minus1' if v == -1 else v}",
            "BSP-HDR-03",
            f"a map of version {v}",
            b.build(),
            wrong,
            was="drop",
            engine=Drop(wrong),
        )


def lump_place_cases() -> Iterator[Case]:
    """each lump the renderer reads at the end of the file, and outside it in the ways an offset and a length can be"""
    for lump in READ:
        n, size = name_of(lump), bsp.item_size(lump)
        b = base()
        length = len(b.lump_bytes(lump))
        at_end = last(lump)
        yield ok(
            f"bsp.lump.{n}_ends_the_file",
            "BSP-LUMP-01",
            f"the {n} lump is the last in the file and ends with it",
            b,
            b.build(at_end),
        )
        outside: tuple[tuple[str, dict[int, int], dict[int, int]], ...] = (
            ("one_byte_past_the_end", {}, {lump: length + 1}),
            ("offset_minus_1", {lump: -1}, {}),
            ("length_minus_1", {}, {lump: -1}),
            ("offset_wraps_the_sum", {lump: 0x7FFFFFFF}, {lump: size}),
        )
        for label, fileofs, filelen in outside:
            yield refused(
                f"bsp.lump.{n}_{label}",
                "BSP-LUMP-01",
                f"the {n} lump: {label.replace('_', ' ')}",
                b.build(at_end, fileofs=fileofs, filelen=filelen),
                FUNNY,
                was="accept-unsafe",
                engine=cm_funny(lump),
                b=b,
            )


def lump_items_cases() -> Iterator[Case]:
    """each lump of records with a length that is not a whole number of them (the bytes after it are in the file)"""
    for lump in RECORDS:
        n, size = name_of(lump), bsp.item_size(lump)
        b = base()
        length = len(b.lump_bytes(lump))
        spare = Layout(trailing=bytes(8))
        for label, new in (
            ("one_byte_over", length + 1),
            ("one_byte_short", length - 1),
            ("less_than_one_item", size - 1),
        ):
            yield refused(
                f"bsp.lump.{n}_{label}",
                "BSP-LUMP-02",
                f"the {n} lump of {size}-byte records is {new} bytes long (it has {length})",
                b.build(spare, filelen={lump: new}),
                FUNNY,
                was="drop",
                engine=cm_funny(lump),
                b=b,
            )


def lump_empty_cases() -> Iterator[Case]:
    """an empty lump (the lighting, the visibility: a map may have none) with its offset in the places a file has"""
    for lump in (bsp.LUMP_LIGHTING, bsp.LUMP_VISIBILITY):
        n = name_of(lump)
        b = bsp.minimal(lit=False)
        length = len(b.build())
        for label, ofs in (("zero", 0), ("in_the_header", 100), ("inside", length // 2), ("at_the_end", length)):
            yield ok(
                f"bsp.lump.empty_{n}_offset_{label}",
                "BSP-LUMP-03",
                f"an empty {n} lump at offset {ofs}",
                b,
                b.build(fileofs={lump: ofs}),
            )
        for label, ofs in (("one_past_the_end", length + 1), ("far_past_the_end", 0x7FFFFFF0)):
            yield refused(
                f"bsp.lump.empty_{n}_offset_{label}",
                "BSP-LUMP-03",
                f"an empty {n} lump at offset {ofs}, past the end of the file",
                b.build(fileofs={lump: ofs}),
                FUNNY,
                was="accept",
                engine=cm_funny(lump),
                b=b,
                known="D-3",
            )


def layout_cases() -> Iterator[Case]:
    b = base()
    b.pop = b.lump_bytes(bsp.LUMP_PLANES)[:8]  # the unused lump holds the planes' first bytes
    planes_at = int.from_bytes(b.build()[8 + bsp.LUMP_PLANES * 8 :][:4], "little")
    order = list(range(bsp.HEADER_LUMPS))
    random.Random(38).shuffle(order)  # noqa: S311 (a fixed seed: the same order each run)
    layouts = {
        "standard": ("the lumps in the order of the lump numbers, each at a multiple of 4", Layout()),
        "reversed": ("the lumps in the opposite order", Layout(order=list(reversed(range(bsp.HEADER_LUMPS))))),
        "shuffled": ("the lumps in an order of no pattern", Layout(order=order)),
        "gaps": (
            "bytes between lumps",
            Layout(gaps={bsp.LUMP_NODES: bytes([7]) * 5, bsp.LUMP_FACES: bytes([255]) * 3}),
        ),
        "trailing": ("bytes after the last lump", Layout(trailing=b"trailing bytes")),
        "shared": (
            "the unused lump inside the planes lump: two lumps share bytes",
            Layout(at={bsp.LUMP_POP: planes_at}),
        ),
    }
    for label, (doc, layout) in layouts.items():
        yield ok(f"bsp.lump.layout_{label}", "BSP-LUMP-05", doc, b, b.build(layout))
    yield ok(
        "bsp.lump.layout_unaligned",
        "BSP-LUMP-04",
        "every lump one byte past a multiple of 4, as in some community maps",
        b,
        b.build(off_four(b)),
    )


def off_four(b: bsp.Bsp) -> Layout:
    """the lumps in order, each with data one byte past a multiple of 4"""
    gaps: dict[int, bytes] = {}
    pos = bsp.HEADER_SIZE
    for i in range(bsp.HEADER_LUMPS):
        length = len(b.lump_bytes(i))
        if length:
            gaps[i] = bytes(-(pos - 1) % 4)
            pos += len(gaps[i])
        pos += length
    return Layout(align=1, gaps=gaps)


def unread_cases() -> Iterator[Case]:
    """lumps the renderer does not read hold anything and are anywhere (the collision map reads most of them)"""
    b = base()
    b.pop = bytes(range(64))
    yield ok("bsp.lump.pop_with_bytes", "BSP-LUMP-06", "the lump nothing reads has bytes in it", b)
    b = base()
    b.entities = b"\xff\xfe no terminator, no braces"
    yield ok("bsp.lump.entities_garbage", "BSP-LUMP-06", "an entity string of bytes that are not text", b)
    for lump in UNREAD:
        n = name_of(lump)
        b = base()
        if bsp.item_size(lump) > 1:  # a lump of bytes has no length that is not whole
            yield Case(
                f"bsp.lump.{n}_not_whole_records",
                "BSP-LUMP-06",
                f"the {n} lump is 3 bytes of no record",
                b.build(filelen={lump: 3}),
                Ok(),
                "accept",
                engine=cm_funny(lump),
                was_engine="drop",
                bsp=b,
            )
        yield Case(
            f"bsp.lump.{n}_outside_the_file",
            "BSP-LUMP-06",
            f"the {n} lump lies outside the file",
            b.build(fileofs={lump: 0x10000000}, filelen={lump: 100}),
            Ok(),
            "accept",
            engine=cm_funny(lump),
            was_engine="accept-unsafe",
            bsp=b,
        )
    yield from areas_cases()


AREAS_WHY = "the renderer checks each leaf's area against the areas lump's count, so it refuses a damaged lump"


def areas_cases() -> Iterator[Case]:
    """the renderer reads the areas lump's count to check each leaf's area against it, so a damaged areas lump is
    refused by both loaders"""
    b = base()
    yield Case(
        "bsp.lump.areas_not_whole_records",
        "BSP-LUMP-06",
        "the areas lump is 3 bytes of no record",
        b.build(filelen={bsp.LUMP_AREAS: 3}),
        Drop(FUNNY),
        "accept",
        engine=Drop(FUNNY_CM),
        was_engine="drop",
        bsp=b,
        why=AREAS_WHY,
    )
    yield Case(
        "bsp.lump.areas_outside_the_file",
        "BSP-LUMP-06",
        "the areas lump lies outside the file",
        b.build(fileofs={bsp.LUMP_AREAS: 0x10000000}, filelen={bsp.LUMP_AREAS: 100}),
        Drop(FUNNY),
        "accept",
        engine=Drop(FUNNY_CM),
        was_engine="accept-unsafe",
        bsp=b,
        why=AREAS_WHY,
    )


def checksum_cases() -> Iterator[Case]:
    """the checksum CM_LoadMap returns is the one of the whole file, whatever is in it (the case compares it with the
    block checksum of the generated bytes, computed in Python)"""
    rooms = gen_bsp.two_rooms()
    yield ok("bsp.lump.checksum_small_map", "BSP-LUMP-07", "the checksum of the smallest map", base())
    yield ok(
        "bsp.lump.checksum_rooms", "BSP-LUMP-07", "the checksum of the generated two-room map", bsp.parse(rooms), rooms
    )
    b = base()
    yield ok(
        "bsp.lump.checksum_trailing_bytes",
        "BSP-LUMP-07",
        "the checksum covers bytes after the last lump",
        b,
        b.build(Layout(trailing=bytes(range(200)))),
    )


def cache_cases() -> Iterator[Case]:
    """the map loaded again: the loaded map answers with flushmap 0 even when its file is gone, and flushmap 1 reads
    the file again"""
    b = base()
    data = b.build()
    yield Case(
        "bsp.cm.cache_and_flushmap",
        "BSP-CM-08",
        "a map, then the same name with flushmap 0 after its file is removed, then with flushmap 1",
        data,
        None,
        "accept",
        engine=Ok(
            {
                "checksum_again": str(block_checksum(data)),
                "after_flush": "drop",
                "after_flush_msg": "Couldn't load {file}",
            }
        ),
        bsp=b,
        engine_loader="cmap_cache",
    )


def gamedir_cases() -> Iterator[Case]:
    """a map loaded, then the files its name is read from changed (the game folder, a link) to a different map of the
    same name (the case's alt file), and the name loaded again with flushmap 0: the new file is read, and the old one
    again when the change is undone"""
    b = base()
    data = b.build()
    other = gen_bsp.two_rooms()
    yield Case(
        "bsp.cm.gamedir_change",
        "BSP-CM-09",
        "a map, then a game folder with another map of the same name, then the base folder again, each load with "
        "flushmap 0: the loaded map is the file of the folder in use",
        data,
        None,
        "accept",
        engine=Ok({"checksum_again": str(block_checksum(other)), "checksum_back": str(block_checksum(data))}),
        bsp=b,
        engine_loader="cmap_gamedir",
        extras={"alt": other},
    )
    yield Case(
        "bsp.cm.link_change",
        "BSP-CM-10",
        "a map, then the link command from its name to another map, then the link removed, each load with flushmap 0: "
        "the loaded map is the file the name stands for",
        data,
        None,
        "accept",
        engine=Ok({"checksum_again": str(block_checksum(other)), "checksum_back": str(block_checksum(data))}),
        bsp=b,
        engine_loader="cmap_link",
        extras={"alt": other},
    )


def server_cases() -> Iterator[Case]:
    """a local server holds a map with an area portal open, the link command points the map's name at another file,
    and a client load of the name follows: the server's map stays (its checksum, its portal open); the server's next
    load of the name reads the linked file"""
    b = cm_areas.chain()
    data = b.build()
    other = cmworld.areas(2, cmworld.both([(0, 0, 1)]))
    yield Case(
        "bsp.cm.link_change_server",
        "BSP-CM-11",
        "a map with area portal 0 open as a server holds it, then a link to another file of the name, then a client "
        "load of the name: the server's map and its open portal stay; the server's next load reads the linked file, "
        "and a client load after it shares that map (no second read: its open portal stays)",
        data,
        None,
        "accept",
        engine=Ok(
            {
                "checksum_client": str(block_checksum(data)),
                "connected": "1",
                "checksum_server": str(block_checksum(other.build())),
                "checksum_client_after": str(block_checksum(other.build())),
                "connected_after": "1",
            }
        ),
        bsp=b,
        engine_loader="cmap_server",
        extras={"alt": other.build()},
    )


def overlay_for(data: bytes, hide: tuple[int, ...] = (0,), *, drawn: bool = False) -> bytes:
    """a map overlay (maps/NAME.overlay.glb) made for exactly these bytes of the map: one triangle that hides faces.
    The renderer refuses it once it has checked the map's lumps (the triangle has no material); drawn: the triangle
    has a flat white material, so the renderer takes the overlay"""
    g = triangle(name="piece", extras={"kingpin": {"hide_faces": list(hide)}})
    if drawn:
        white = g.add("materials", {"pbrMetallicRoughness": {"baseColorFactor": [1.0, 1.0, 1.0, 1.0]}})
        g.doc["meshes"][0]["primitives"][0]["material"] = white
    g.doc["asset"]["extras"] = {"kingpin": {"map_sha256": hashlib.sha256(data).hexdigest()}}
    return g.glb()


def overlay_cases() -> Iterator[Case]:
    """a map with an overlay: the overlay reads the faces, texinfo and models lumps before the map's own loader has
    checked them, so it checks them first. The overlay carries the map's hash, which says only that it was made for this
    file. A lump past the end of the file is refused by the map's loader as it is without an overlay; the case fails (or
    a sanitizer reports) if the overlay reads the lump first"""
    b = base()
    data = b.build()
    yield Case(
        "bsp.ovl.valid",
        "BSP-OVL-01",
        "a map with an overlay made for it that hides its one face",
        data,
        Ok(),
        "n/a",
        bsp=b,
        extras={"overlay.glb": overlay_for(data)},
    )
    for lump in (bsp.LUMP_FACES, bsp.LUMP_TEXINFO, bsp.LUMP_MODELS):
        n = name_of(lump)
        past = b.build(fileofs={lump: 0x40000000})
        yield Case(
            f"bsp.ovl.{n}_offset_past_the_end",
            "BSP-OVL-01",
            f"a map whose {n} lump starts far past the end of the file, with an overlay made for it that hides a face",
            past,
            Drop(FUNNY),
            "n/a",
            bsp=b,
            extras={"overlay.glb": overlay_for(past)},
        )


def cases() -> Iterator[Case]:
    yield from length_cases()
    yield from ident_cases()
    yield from version_cases()
    yield from lump_place_cases()
    yield from lump_items_cases()
    yield from lump_empty_cases()
    yield from layout_cases()
    yield from unread_cases()
    yield from checksum_cases()
    yield from cache_cases()
    yield from gamedir_cases()
    yield from server_cases()
    yield from overlay_cases()
