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
"""run.py: the loader tests' commands (tests/README.md, "The loader tests"). selftest: the Construct formats against
the maps, models and sprites the replay tests generate, and against themselves. cases: writes the case files and the
manifest. check: runs kploader on a group of them (or reads its results) and compares. list: the groups. coverage:
every partition id of the tables has a case."""

import argparse
import dataclasses
import functools
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable, Iterable, Mapping
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from urllib.parse import unquote

TESTS = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(TESTS), str(TESTS / "replay")]  # loaders.*, and gen.* of the replay tests

from gen import bsp as gen_bsp  # noqa: E402
from gen import bspxlight, content, formats, kerb, kindwall, ramp  # noqa: E402
from loaders import cases as case_list  # noqa: E402
from loaders.cases import BESIDE, ERR_FATAL, Answers, Case, Drop, Ok, Query, Refuse  # noqa: E402
from loaders.formats import alias, bsp, bspx, cmquery, pak, pcx, sidecar, sp2, tga  # noqa: E402
from loaders.formats.alias import quote  # noqa: E402
from loaders.formats.common import FormatError, Layout, block_checksum, md4  # noqa: E402
from loaders.seeds import write_seeds  # noqa: E402
from loaders.tags import VOCABULARY, describe  # noqa: E402

# RFC 1320's test suite
MD4_VECTORS = (
    (b"", "31d6cfe0d16ae931b73c59d7e0c089c0"),
    (b"a", "bde52cb31de33e46245e05fbdbd6fb24"),
    (b"abc", "a448017aaf21d8525fc10ae87aa6729d"),
    (b"message digest", "d9130a8164549fe818874806e1c7014b"),
    (b"abcdefghijklmnopqrstuvwxyz", "d79e1c308aa5bbcdeea8ed63df412da9"),
    (b"1234567890" * 8, "e33b4ddc9c38f2199c3e7b164fcc0536"),
)


# the generated maps the format refuses: a header cut short, a lump that starts past the end
UNREADABLE = ("gen_bad_short.bsp", "gen_bad_lump.bsp")
SKIPPED = 77  # check and worst: no case of the group or file is for the side (CTest's SKIP_RETURN_CODE)
ANSWERS = Path(__file__).resolve().parent / "answers"  # the collision answers each group pins, GROUP.txt
LAYOUTS = 2  # the record sets of a map file: IBSP and QBSP
FILES_JSON = "files.json"  # in the cases folder: each case's file, which a case's fields may name ({file})
# in the cases folder: the partition ids of its cases and the names of its valid map cases, which coverage, bspfacts and
# selftest read instead of making every case again
INDEX_JSON = "index.json"
# the engine loaders kpcmodel runs (cmrun.c); a group's other engine cases need the whole engine (kphost)
KPCMODEL_LOADERS = ("cmap", "cmap_cache", "ctrace")
WORKERS = min(4, os.cpu_count() or 1)  # the selftest's processes: the large maps take seconds each

# runs a function over items, one result each, in order: the builtin map, or a pool's
Item = tuple[str, bytes]
Pmap = Callable[[Callable[[Item], list[str]], Iterable[Item]], Iterable[list[str]]]


def first_difference(a: bytes, b: bytes) -> str:
    """where two files first differ, and in which lump"""
    n = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
    where = f"byte {n} (of {len(a)} and {len(b)})"
    if n >= bsp.HEADER_SIZE:
        return where
    return f"{where}, in the header ({'the ident or version' if n < 8 else 'lump ' + bsp.LUMP_NAMES[(n - 8) // 8]})"  # noqa: PLR2004


def check_round_trip(name: str, data: bytes) -> list[str]:
    """the file parsed and built again, and its lumps' contents once more through the lists"""
    again = bsp.parse(data).build()
    if again != data:
        return [f"{name}: build(parse(file)) differs from the file at {first_difference(data, again)}"]
    return []


def check_checksums() -> list[str]:
    """the MD4 digests of RFC 1320's test suite, and the checksum as the exclusive or of a digest's words"""
    problems = [
        f"md4({text[:16]!r}) is {md4(text).hex()}, not {digest}"
        for text, digest in MD4_VECTORS
        if md4(text).hex() != digest
    ]
    words = struct.unpack("<4I", bytes.fromhex(MD4_VECTORS[2][1]))
    if block_checksum(b"abc") != words[0] ^ words[1] ^ words[2] ^ words[3]:
        problems.append("block_checksum(b'abc') is not the exclusive or of the digest's four words")
    return problems


def check_minimal() -> list[str]:
    """the smallest maps build, parse and build again, with the same lumps"""
    problems = []
    for lit in (False, True):
        small = bsp.minimal(lit=lit)
        data = small.build()
        problems += check_round_trip(f"minimal(lit={lit})", data)
        again = bsp.parse(data)
        problems += [
            f"minimal(lit={lit}): lump {bsp.LUMP_NAMES[lump]} has another count after parse"
            for lump in range(bsp.HEADER_LUMPS)
            if again.count(lump) != small.count(lump)
        ]
    return problems


def refusal(call: Callable[[], object]) -> str | None:
    """the message of the FormatError the call raises (None: it returns)"""
    try:
        call()
    except FormatError as e:
        return str(e)
    return None


def laid_out() -> tuple[bsp.Bsp, dict[str, Layout]]:
    """the minimal map, its unused lump holding the planes' first bytes, and the other ways the selftest lays it out:
    lumps in another order, unaligned, with gaps, trailing bytes, and two lumps that share bytes"""
    small = bsp.minimal(lit=True)
    small.pop = small.lump_bytes(bsp.LUMP_PLANES)[:8]
    planes_at = int.from_bytes(small.build()[8 + bsp.LUMP_PLANES * 8 :][:4], "little")
    return small, {
        "reversed": Layout(order=list(reversed(range(bsp.HEADER_LUMPS)))),
        "unaligned": Layout(align=1),
        "gaps": Layout(gaps={bsp.LUMP_NODES: bytes([7]) * 5, bsp.LUMP_FACES: bytes([255]) * 3}),
        "trailing": Layout(trailing=b"trailing bytes"),
        "shared": Layout(at={bsp.LUMP_POP: planes_at}),
    }


def check_layouts() -> list[str]:
    """a map laid out in other ways parses to a layout that builds the same file"""
    small, layouts = laid_out()
    problems = []
    for name, layout in layouts.items():
        problems += check_round_trip(f"minimal, layout {name}", small.build(layout))
    return problems


@functools.cache
def generated() -> dict[str, bytes]:
    """every file replay/run.py content writes, by its path in the game folder"""
    with tempfile.TemporaryDirectory() as tmp:
        content.build(Path(tmp))
        main = Path(tmp, "main")
        return {p.relative_to(main).as_posix(): p.read_bytes() for p in sorted(main.rglob("*")) if p.is_file()}


def generated_maps() -> dict[str, bytes]:
    """the generated maps, by file name"""
    return {
        Path(rel).name: data for rel, data in generated().items() if rel.startswith("maps/") and rel.endswith(".bsp")
    }


def generated_problems(item: Item) -> list[str]:
    """a generated map: build(parse(file)) is the file (a damaged one: parse() refuses it)"""
    name, data = item
    if name not in UNREADABLE:
        return check_round_trip(name, data)
    try:
        bsp.parse(data)
    except FormatError:
        return []
    return [f"{name}: parse() takes a file that has a lump outside it"]


def check_generated(pmap: Pmap = map) -> list[str]:
    """every map the replay tests generate: build(parse(file)) is the file"""
    maps = generated_maps()
    print(f"{len(maps)} generated maps")
    return [
        p for problems in pmap(generated_problems, sorted(maps.items(), key=lambda m: -len(m[1]))) for p in problems
    ]


def twin_problems(item: Item) -> list[str]:
    """the QBSP twin of a map is lossless, and build(parse(twin)) is the twin"""
    name, data = item
    twin = bsp.twin(data)
    return [f"{name}: {p}" for p in bsp.lossless(data, twin)] + check_round_trip(f"{name}, twin", twin)


def check_twins(pmap: Pmap = map) -> list[str]:
    """the QBSP twin (bsp.twin) of each map is lossless, and build(parse(twin)) is the twin: the minimal maps, the other
    layouts (two lumps that share bytes have no twin: widen() refuses them), the extremes of every narrower field, a map
    with a lump of the twelve that is not whole records and another version, and every IBSP map the replay tests
    generate that parse() takes but the maps at the limits (check_generator_qbsp() compares their twins, once); widen()
    refuses a widened lump that is not whole records"""
    small, layouts = laid_out()
    shared = small.build(layouts.pop("shared"))
    files = {"minimal(lit=False)": bsp.minimal(lit=False).build(), "minimal(lit=True)": small.build()}
    files |= {f"minimal, layout {name}": small.build(layout) for name, layout in layouts.items()}
    files["extremes"] = bsp.extremes().build()
    damaged = bsp.minimal(lit=True)
    damaged.raw[bsp.LUMP_PLANES] = b"123"
    damaged.version = 39
    files["minimal, damaged planes, version 39"] = damaged.build()
    files |= {
        name: data
        for name, data in generated_maps().items()
        if name not in UNREADABLE and Path(name).stem not in {**content.QBSP_ROOMS, **content.LIMIT_MAPS}
    }
    problems = [p for found in pmap(twin_problems, sorted(files.items(), key=lambda f: -len(f[1]))) for p in found]
    short = bsp.minimal(lit=True)
    short.raw[bsp.LUMP_NODES] = short.lump_bytes(bsp.LUMP_NODES)[:-1]
    for name, data in (
        ("two lumps that share bytes", shared),
        ("a nodes lump that is not whole records", short.build()),
    ):
        if refusal(functools.partial(bsp.twin, data)) is None:
            problems.append(f"widen() takes a map with {name}")
    problems += check_empty_lump_twin()
    print(f"{len(files)} QBSP twins")
    return problems


def check_empty_lump_twin() -> list[str]:
    """a map with an empty lump whose header entry is (0, 0) has a QBSP twin that keeps the entry, and narrow() of the
    twin builds the original file"""
    small = bsp.minimal(lit=False)
    data = small.build(Layout(at={bsp.LUMP_POP: 0}))
    name = "a map with an empty lump at offset 0"
    if int.from_bytes(data[8 + bsp.LUMP_POP * 8 :][:8], "little") != 0:
        return [f"{name}: the lump's header entry is not (0, 0)"]
    try:
        twin = bsp.twin(data)
        back = bsp.narrow(bsp.parse(twin)).build()
    except FormatError as e:
        return [f"{name}: {e}"]
    problems = []
    if twin[8 + bsp.LUMP_POP * 8 :][:8] != bytes(8):
        problems.append(f"{name}: the twin's header does not keep (0, 0) for the lump")
    if back != data:
        problems.append(f"{name}: narrow() of its twin differs from the map at {first_difference(data, back)}")
    return problems


def check_limit_twins(maps: Mapping[str, bytes]) -> list[str]:
    """the twin of each map at the limits (content.LIMIT_MAPS) written in the IBSP layout, and of each scene's own map
    (content.SCENE_MAPS), is its builder's QBSP form"""
    problems = []
    for name, scene_builder in content.SCENE_MAPS.items():
        want, got = scene_builder(qbsp=True), bsp.twin(maps[f"{name}.bsp"])
        if got != want:
            problems.append(f"{name}: its twin and its builder's QBSP form differ at {first_difference(want, got)}")
    for name, (builder, size, qbsp) in content.LIMIT_MAPS.items():
        if qbsp:  # written as QBSP already: the builder would be compared with itself
            continue
        want, got = builder(size, qbsp=True), bsp.twin(maps[f"{name}.bsp"])
        if got != want:
            problems.append(f"{name}: its twin and its builder's QBSP form differ at {first_difference(want, got)}")
    return problems


def check_generator_qbsp() -> list[str]:
    """the replay generator's own QBSP writer and widen() write the same file for every generated map, which checks
    each against the other: the two-room maps (content.ROOMS) by name, the overlay maps as the copies of one of them
    that they are; the damaged maps (gen_bad_*) are a two-room map with bytes changed after it is packed, and the world
    limit maps (gen_t3_*, gen/limits.py) are written in the IBSP layout only, so the generator has no QBSP form of
    either, and check_twins() checks their twins. The QBSP maps the generator writes (content.QBSP_ROOMS) are the
    twins of their two-room maps, and each map at the limits (content.LIMIT_MAPS) written in the IBSP layout, and each
    scene's own map (content.SCENE_MAPS), has its builder's QBSP form as its twin, as the ramp's and the kerb's maps
    (gen/ramp.py, gen/kerb.py) have; check_bspx_maps() checks the maps of gen/bspxlight.py, and check_kind_maps()
    those of gen/kindwall.py"""
    problems = []
    maps = generated_maps()
    rooms = [maps[f"{name}.bsp"] for name in content.ROOMS]
    for name, kwargs in content.ROOMS.items():
        want = gen_bsp.two_rooms(**kwargs, qbsp=True)
        got = bsp.twin(maps[f"{name}.bsp"])
        if got != want:
            problems.append(f"{name}: widen() and the generator's QBSP file differ at {first_difference(want, got)}")
    for name, ibsp in content.QBSP_ROOMS.items():
        want, got = bsp.twin(maps[f"{ibsp}.bsp"]), maps[f"{name}.bsp"]
        if got != want:
            problems.append(f"{name}: it and the twin of {ibsp} differ at {first_difference(want, got)}")
    for name, want in {**ramp.maps(qbsp=True), **kerb.maps(qbsp=True)}.items():
        got = bsp.twin(maps[f"{name}.bsp"])
        if got != want:
            problems.append(f"{name}: widen() and the generator's QBSP file differ at {first_difference(want, got)}")
    known_names = {
        **content.QBSP_ROOMS,
        **content.LIMIT_MAPS,
        **content.SCENE_MAPS,
        **bspxlight.maps(),
        **kindwall.maps(),
        **ramp.maps(),
        **kerb.maps(),
    }
    for name, data in maps.items():
        known = data in rooms or Path(name).stem in known_names
        if not known and not name.startswith(("gen_bad_", "gen_t3_")):
            problems.append(f"{name}: the generator writes no QBSP form of it to compare with")
    return problems


FINE_LUMP_MAPS = 2  # the fine-lightmap scene's maps with the lump: gen_finelm and gen_finelm_twin_b


def check_fine_lightmaps(name: str, data: bytes) -> list[str]:
    """a map of the fine-lightmap scene (gen/bspxlight.py fine_maps()) with a DECOUPLED_LM lump: the reference
    (formats/bspx.py) gives every face whose record has a fine lightmap that fine lightmap"""
    b = bsp.parse(data)
    b.bspx = bsp.bspx_lumps(data)
    lumps = dict(b.bspx or [])
    records = bspx.fine_records(lumps[bspx.DLM_NAME], len(b.faces))
    if records is None:
        return [f"{name}: the reference ignores its fine lightmaps (the lump's length)"]
    given = {i for i, rec in enumerate(records) if rec.offset != bspx.DLM_NONE}
    taken = set(b.fine_frames())
    return [] if taken == given else [f"{name}: the reference takes the fine lightmaps of faces {taken}, not {given}"]


def check_kind_maps() -> list[str]:
    """the draw-path map's maps (gen/kindwall.py): the twin of each is the generator's QBSP form of it"""
    maps = generated_maps()
    problems = []
    for name, want in kindwall.maps(qbsp=True).items():
        got = bsp.twin(maps[f"{name}.bsp"])
        if got != want:
            problems.append(f"{name}: widen() and the generator's QBSP file differ at {first_difference(want, got)}")
    return problems


def check_bspx_maps() -> list[str]:
    """the maps of the BSPX lighting scenes (gen/bspxlight.py): the twin of each is the generator's QBSP form of it (so
    widen() writes its BSPX directory again after the wider lumps), the reference (formats/bspx.py) takes every grid
    they hold, and every fine lightmap (check_fine_lightmaps)"""
    problems = []
    maps = generated_maps()
    grids = fine = 0
    for name, want in bspxlight.maps(qbsp=True).items():
        data = maps[f"{name}.bsp"]
        got = bsp.twin(data)
        if got != want:
            problems.append(f"{name}: widen() and the generator's QBSP file differ at {first_difference(want, got)}")
        lumps = dict(bsp.bspx_lumps(data) or [])
        if bspx.LGRID_NAME in lumps:
            grids += 1
            why = bspx.lightgrid(lumps[bspx.LGRID_NAME])[1]
            if why:
                problems.append(f"{name}: the reference ignores its light grid: {why}")
        if bspx.DLM_NAME in lumps:
            fine += 1
            problems += check_fine_lightmaps(name, data)
    if grids != len(bspxlight.grids()):
        problems.append(f"{grids} generated maps hold a light grid, not {len(bspxlight.grids())}")
    if fine != FINE_LUMP_MAPS:
        problems.append(f"{fine} generated maps hold fine lightmaps, not {FINE_LUMP_MAPS}")
    print(f"{grids} generated light grids, {fine} generated maps with fine lightmaps")
    return problems


MANY_RECORDS = 0x10001  # one record more than a 16-bit index reaches


def check_builders() -> list[str]:
    """the two map builders' BSPX directory and lumps of more than 65,535 records: the directory starts after the last
    lump, rounded up to 4, lists each lump's name, offset and length, and the file parses and builds again; the replay
    generator writes the same directory; fill() and the generator's fill repeat a lump's last record"""
    problems = []
    lumps = [(b"LMSHIFT", b"\x04"), (b"N" * bsp.BSPX_NAMELEN, b"three")]
    m = bsp.minimal(lit=True)
    plain = m.build()
    m.bspx = lumps
    data = m.build()
    at = len(plain) + -len(plain) % 4
    count = struct.unpack_from("<i", data, at + 4)[0] if len(data) >= at + 8 else -1
    if not data.startswith(plain) or data[at : at + 4] != b"BSPX" or count != len(lumps):
        problems.append("bsp: the BSPX directory is not after the last lump")
    for k, (name, blob) in enumerate(lumps if count == len(lumps) else []):
        entry = at + 8 + (bsp.BSPX_NAMELEN + 8) * k
        ofs, length = struct.unpack_from("<ii", data, entry + bsp.BSPX_NAMELEN)
        if data[entry : entry + bsp.BSPX_NAMELEN].rstrip(b"\0") != name or data[ofs : ofs + length] != blob:
            problems.append(f"bsp: BSPX entry {k} does not name its lump")
    problems += check_round_trip("minimal with a BSPX directory", data)
    rooms = gen_bsp.two_rooms()
    if gen_bsp.two_rooms(bspx=lumps) != rooms + bsp.bspx_directory(len(rooms), lumps):
        problems.append("the replay generator's BSPX directory differs from bsp.bspx_directory()")
    big = bsp.minimal()
    bsp.fill(big, bsp.LUMP_PLANES, MANY_RECORDS)
    planes = bsp.parse(big.build()).planes
    if len(planes) != MANY_RECORDS or planes[-1] != big.planes[1]:
        problems.append("bsp.fill() does not repeat the last plane up to 65,537 planes")
    g = gen_bsp.Bsp()
    g.plane(2, 0.0)
    packed = bsp.parse(g.pack("", b"", [], [], fill={bsp.LUMP_PLANES: MANY_RECORDS}))
    if len(packed.planes) != MANY_RECORDS or packed.planes[-1] != packed.planes[1]:
        problems.append("the replay generator's fill does not repeat the last plane up to 65,537 planes")
    return problems


def struct_codes(fmt: str) -> list[str]:
    """a struct format's codes, one for each value ("<2h" gives h, h)"""
    return [code for count, code in re.findall(r"(\d*)([a-zA-Z])", fmt) for _ in range(int(count or 1))]


def slots(record: object) -> list[tuple[str, object]]:
    """a record's fields and values in field order, an array's once for each element"""
    out: list[tuple[str, object]] = []
    for f in dataclasses.fields(record):  # type: ignore[arg-type]
        v = getattr(record, f.name)
        out += [(f.name, x) for x in v] if isinstance(v, list) else [(f.name, v)]
    return out


# the record sizes of the seven widened lumps, IBSP and QBSP, as the map formats give them
RECORD_SIZES = {
    bsp.LUMP_NODES: (28, 44),
    bsp.LUMP_FACES: (20, 28),
    bsp.LUMP_LEAFS: (28, 52),
    bsp.LUMP_LEAFFACES: (2, 4),
    bsp.LUMP_LEAFBRUSHES: (2, 4),
    bsp.LUMP_EDGES: (4, 8),
    bsp.LUMP_BRUSHSIDES: (4, 8),
}
# an IBSP field's struct code and its QBSP one: what narrow() checks a value against (bsp.KINDS)
KIND_OF_CODES = {("H", "I"): "u16", ("h", "i"): "s16", ("h", "f"): "bound"}
BOUNDARIES = {
    "h": (-(2**15), -1, 2**15 - 1),
    "H": (0, 2**15 - 1, 2**15, 2**16 - 1),
    "i": (-(2**31), -1, 2**31 - 1),
    "I": (0, 2**31 - 1, 2**31, 2**32 - 1),
    "B": (0, 255),
    "f": (-1.5, 2.0),
}


def check_qbsp_records() -> list[str]:
    """the records of the seven widened lumps against WIDENED's struct formats, in both layouts: the record sizes of
    the map formats; the Construct record reads and writes each field's width, sign and order (a record of zeros but
    one field at each boundary value of its code, packed with the format, must parse to the packed values and build
    the same bytes); and bsp.KINDS names exactly the fields whose code widens, with the kind of that widening"""
    problems = []
    for lump, formats_ in bsp.WIDENED.items():
        name = bsp.LUMP_NAMES[lump]
        for records, fmt, size in zip(("IBSP", "QBSP"), formats_, RECORD_SIZES[lump], strict=True):
            item = bsp.RECORDS[records][lump]
            if item is None or struct.calcsize(fmt) != size or item.sizeof() != size:
                problems.append(f"lump {name}: the {records} record is not {size} bytes")
                continue
            codes = struct_codes(fmt)
            for at, code in enumerate(codes):
                for v in BOUNDARIES[code]:
                    values: list[object] = [0] * len(codes)
                    values[at] = v
                    packed = struct.pack(fmt, *values)
                    parsed = item.parse(packed)
                    got = [parsed] if lump in bsp.NUMBER_LUMPS else [x for _, x in slots(parsed)]
                    if got != values or item.build(parsed) != packed:
                        problems.append(f"lump {name}, {records} value {at} ({code}) = {v}: read as {got}")
        item = bsp.LUMP_ITEMS[lump]
        if lump in bsp.RECORD_PAIRS and item is not None:
            zero = item.parse(bytes(item.sizeof()))
            pairs = zip([n for n, _ in slots(zero)], *map(struct_codes, formats_), strict=True)
            kinds = {field: KIND_OF_CODES.get((old, new), "?") for field, old, new in pairs if old != new}
            if kinds != bsp.KINDS[lump]:
                problems.append(f"lump {name}: the narrower fields are {kinds}, KINDS has {bsp.KINDS[lump]}")
    return problems


def check_codecs() -> list[str]:
    """bsp.Codec reads and writes each lump's record as its Construct record does, in both layouts: the same values
    from a record of zeros and from one of the bytes 1, 2, 3 ... (none of their floats is a NaN), and the same bytes"""
    problems = []
    for records, items in bsp.RECORDS.items():
        for lump, item in enumerate(items):
            codec = bsp.CODECS[records][lump]
            if item is None or codec is None:
                continue
            for data in (bytes(item.sizeof()), bytes(range(1, item.sizeof() + 1))):
                mine, theirs = codec.parse(data), item.parse(data)
                if mine != [theirs] or codec.build(theirs) != data or item.build(mine[0]) != data:
                    problems.append(
                        f"lump {bsp.LUMP_NAMES[lump]} ({records}): the codec reads {mine}, Construct {theirs}"
                    )
    return problems


def check_lossless_detects() -> list[str]:
    """lossless() reports a file that is not the twin: each byte of the minimal map's twin changed in turn, a byte
    added at the end, the extremes' twin with a signed field widened as unsigned (cluster -1 as 65535) and with its leaf
    faces in another order"""
    problems = []
    small = bsp.minimal(lit=True).build()
    good = bsp.twin(small)
    missed = [k for k in range(len(good)) if not bsp.lossless(small, good[:k] + bytes([good[k] ^ 1]) + good[k + 1 :])]
    if missed:
        problems.append(f"lossless() does not see a change of byte {missed[0]} of the twin ({len(missed)} such)")
    if not bsp.lossless(small, good + b"\0"):
        problems.append("lossless() does not see a byte added to the twin")
    extremes = bsp.extremes()
    source = extremes.build()
    unsigned = bsp.widen(extremes)
    unsigned.leafs = [dataclasses.replace(r, cluster=r.cluster & 0xFFFF) for r in unsigned.leafs]
    reordered = bsp.widen(extremes)
    reordered.leaffaces = reordered.leaffaces[::-1]
    for what, wrong in (("a signed field widened as unsigned", unsigned), ("leaf faces in another order", reordered)):
        if not bsp.lossless(source, wrong.build()):
            problems.append(f"lossless() does not see {what}")
    return problems


def check_narrow_refusals() -> list[str]:
    """narrow() refuses each narrower field (bsp.KINDS) and each number of the leaf faces and leaf brushes at a value
    the IBSP field cannot hold, and names the lump and the field; it refuses a widened lump that is not whole records"""
    outside = {"u16": (0x10000, 2**32 - 1), "s16": (-0x8001, 0x8000), "bound": (0.5, -0x8001, 0x8000)}
    problems = []

    def refused(twin: bsp.Bsp, what: str, *names: str) -> None:
        message = refusal(functools.partial(bsp.narrow, twin))
        if message is None:
            problems.append(f"narrow() takes {what}")
        elif not all(n in message for n in names):
            problems.append(f"the refusal of {what} does not name {' and '.join(names)}: {message}")

    for lump, kinds in bsp.KINDS.items():
        lump_name = bsp.LUMP_NAMES[lump]
        for field_name, kind in kinds.items():
            for v in outside[kind]:
                twin = bsp.widen(bsp.minimal(lit=True))
                twin.brushsides = [bsp.QBrushside(0, 0)]  # the minimal map has none
                record = getattr(twin, lump_name)[0]
                value = getattr(record, field_name)
                if isinstance(value, list):
                    value[0] = v
                else:
                    setattr(record, field_name, v)
                refused(twin, f"{lump_name} {field_name} = {v}", lump_name, field_name)
    for lump in bsp.NUMBER_LUMPS:
        twin = bsp.widen(bsp.minimal(lit=True))
        setattr(twin, bsp.LUMP_NAMES[lump], [0x10000])
        refused(twin, f"{bsp.LUMP_NAMES[lump]} 65536", bsp.LUMP_NAMES[lump])
    twin = bsp.parse(bsp.twin(bsp.minimal(lit=True).build()))
    twin.raw[bsp.LUMP_NODES] = twin.lump_bytes(bsp.LUMP_NODES)[:-1]
    refused(bsp.parse(twin.build()), "a nodes lump that is not whole records", "nodes")
    return problems


# the selftest checks the twins of the cases up to this size: the larger ones are the counts at their limits, whose
# fields the extremes cover, and take minutes; run.py twins checks them all
TWIN_LIMIT = 16 * 1024


def valid_map(c: Case) -> bool:
    """a map case some loader takes or answers queries on (an Ok or Answers result)"""
    return c.bsp is not None and (isinstance(c.ref, Ok) or isinstance(c.engine, Ok | Answers))


def twinned(
    limit: int | None = None, maps: Mapping[str, bytes] | None = None
) -> tuple[dict[str, tuple[bytes, bytes]], int]:
    """the valid map cases (maps: their files by case name; default: made now) that have a QBSP twin, by name with
    their file and its twin: IBSP, in whole records and with no lumps sharing bytes, of at most `limit` bytes; and how
    many valid maps have none"""
    if maps is None:
        maps = {c.name: c.data for c in case_list.all_cases() if valid_map(c)}
    out = {}
    for name, data in maps.items():
        if data[:4] != bsp.IDENT or (limit is not None and len(data) > limit):
            continue
        try:
            out[name] = (data, bsp.twin(data))
        except FormatError:
            continue
    return out, len(maps) - len(out)


def check_case_twins(cases: Path | None) -> list[str]:
    """the QBSP twin of each valid map case up to TWIN_LIMIT bytes is lossless (cases: the folder run.py cases wrote;
    default: the cases are made now)"""
    twins, others = twinned(TWIN_LIMIT, valid_maps(cases) if cases else None)
    problems = [f"{name}: {p}" for name, (data, qbsp) in twins.items() for p in bsp.lossless(data, qbsp)]
    if not twins:
        problems.append("no valid map case has a QBSP twin")
    print(f"{len(twins)} case twins ({others} valid cases have none or are larger)")
    return problems


def write_twins(out: Path) -> int:
    """the QBSP twins of every valid map case, of any size, as OUT/NAME.qbsp.bsp, each checked lossless"""
    out.mkdir(parents=True, exist_ok=True)
    twins, _ = twinned()
    failed = 0
    for name, (data, qbsp) in twins.items():
        problems = bsp.lossless(data, qbsp)
        failed += bool(problems)
        for line in problems:
            print(f"FAIL {name}: {line}")
        (out / f"{name}.qbsp.bsp").write_bytes(qbsp)
    print(f"{len(twins)} twins in {out}")
    return 1 if failed else 0


def check_models() -> list[str]:
    """the smallest models, and every model and sprite the replay tests generate: build(parse(file)) is the file"""
    problems = []
    for mdx in (False, True):
        small = alias.minimal(mdx=mdx, frames=3, objects=2)
        data = small.build()
        if alias.parse(data).build() != data:
            problems.append(f"minimal model (mdx={mdx}): build(parse(file)) differs from the file")
        if alias.parse(small.build(Layout(align=1))).build(Layout(align=1)) != small.build(Layout(align=1)):
            problems.append(f"minimal model (mdx={mdx}), unaligned: build(parse(file)) differs from the file")
    data = sp2.minimal(["a.tga", "b.tga"]).build()
    if sp2.parse(data).build() != data:
        problems.append("minimal sprite: build(parse(file)) differs from the file")
    count = 0
    for rel, data in generated().items():
        suffix = Path(rel).suffix
        if suffix not in (".md2", ".mdx", ".sp2"):
            continue
        count += 1
        again = sp2.parse(data).build() if suffix == ".sp2" else alias.parse(data).build()
        if again != data:
            problems.append(
                f"{Path(rel).name}: build(parse(file)) differs from the file at {first_difference(data, again)}"
            )
    print(f"{count} generated models and sprites")
    return problems


def check_pictures() -> list[str]:
    """the pictures the replay tests generate (PCX and TGA) decode, by the formats' own decoders, to the pixels they
    were made from, and the formats' builders make files those decoders read the same way"""
    problems = []
    pal = formats.palette()
    indexes = [(x * 7 + y * 13) % 256 for y in range(6) for x in range(9)]
    d = pcx.decode(formats.pcx(9, 6, indexes, pal))
    if isinstance(d, str) or d.pixels != bytes(indexes) or d.palette != b"".join(bytes(c) for c in pal):
        problems.append("the generated PCX does not decode to its indexes and palette")
    mine = pcx.decode(pcx.make(9, 6, bytes(indexes)).build())
    if isinstance(mine, str) or mine.pixels != bytes(indexes):
        problems.append("pcx.make() does not decode to its indexes")
    rgba = [
        ((x * 37 + y * 11) % 256, (x * 5 + y * 71) % 256, (x * 3) % 256, 255 - x) for y in range(5) for x in range(7)
    ]
    t = tga.decode(formats.tga(7, 5, rgba))
    if t.status != "ok" or t.pixels != b"".join(bytes(p) for p in rgba):
        problems.append("the generated TGA does not decode to its pixels")
    for rle in (False, True):
        for bits in (24, 32):
            made = tga.decode(tga.make(7, 5, rgba, bits=bits, rle=rle).build())
            want = b"".join(bytes(p if bits == 32 else (*p[:3], 255)) for p in rgba)  # noqa: PLR2004
            if made.status != "ok" or made.pixels != want:
                problems.append(f"tga.make(bits={bits}, rle={rle}) does not decode to its pixels")
    return problems


def check_paks() -> list[str]:
    """build(parse(file)) is the file for paks of no files, one and several, and the lookup rules the cases rely on"""
    problems = []
    for label, p in (
        ("empty", pak.Pak()),
        ("one file", pak.minimal()),
        ("three files", pak.minimal(["a", "b/c.txt", "MODELS/D.MD2"])),
    ):
        data = p.build()
        if pak.parse(data).build() != data:
            problems.append(f"pak ({label}): build(parse(file)) differs from the file")
    p = pak.minimal(["MODELS/D.MD2"])
    if p.lookup("models/d.md2") is None or p.names() != ["MODELS/D.MD2"]:
        problems.append("pak: a lookup of a name in other letters does not find its entry")
    cut = pak.Pak([pak.Entry("", raw=bytes(range(0x41, 0x41 + pak.NAME_SIZE)))])
    if len(cut.names()[0]) != pak.NAME_SIZE - 1:
        problems.append("pak: a name field with no zero is not cut to 55 characters")
    print("3 generated paks")
    return problems


def selftest(cases: Path | None) -> int:
    """the formats against the generated maps and models and against known values; 0 when all hold (cases: the folder
    run.py cases wrote, whose valid maps check_case_twins() reads; default: the cases are made now). The large maps take
    seconds each, so the checks of the maps run in worker processes: the maps at the limits start first, in one worker,
    beside the rest"""
    maps = generated_maps()  # made once here: the workers are given the files, not the generator
    with ProcessPoolExecutor(WORKERS) as pool:
        limits = pool.submit(
            check_limit_twins, {f"{n}.bsp": maps[f"{n}.bsp"] for n in {**content.LIMIT_MAPS, **content.SCENE_MAPS}}
        )
        problems = (
            check_checksums()
            + check_minimal()
            + check_layouts()
            + check_generated(pool.map)
            + check_twins(pool.map)
            + check_generator_qbsp()
            + check_bspx_maps()
            + check_kind_maps()
            + check_builders()
            + check_qbsp_records()
            + check_codecs()
            + check_lossless_detects()
            + check_narrow_refusals()
            + check_case_twins(cases)
            + check_models()
            + check_pictures()
            + check_paks()
            + limits.result()
        )
    for line in problems:
        print(f"FAIL {line}")
    return 1 if problems else 0


# ---- cases: the files, and the manifest kploader reads ----


def case_extras(c: Case, *, hand_only: bool) -> Mapping[str, bytes]:
    """the files written beside a case's: with hand_only, a collision case's queries are the ones with a hand value (and
    the load that starts them)"""
    if not (hand_only and isinstance(c.engine, Answers)):
        return c.extras
    kept = [q.line for i, q in enumerate(c.engine.queries) if q.hand or q.near or q.setup or i == 0]
    return {**c.extras, "queries": ("\n".join(kept) + "\n").encode()}


def write_cases(out: Path, only: list[Case] | None = None, *, hand_only: bool = False) -> list[Case]:
    """OUT/game/main/<folder>/c<number>.<ext> for each case, the files the renderer needs to start (the palette), the
    home folder the loaders may write to, OUT/cases.txt: a line for each case and side, OUT/files.json: each case's
    file, which check reads, and OUT/index.json: the partition ids and the valid map cases, which coverage, bspfacts and
    selftest read. hand_only: a collision case's queries file keeps only the queries that have a hand value
    (to measure what the hand-worked answers alone reach; the answers then do not match their numbers)"""
    shutil.rmtree(out, ignore_errors=True)
    main = out / "game" / "main"
    (out / "home").mkdir(parents=True)
    (main / "pics").mkdir(parents=True)
    (main / "pics" / "colormap.pcx").write_bytes(formats.pcx(256, 1, list(range(256)), formats.palette()))
    for rel, body in sidecar.fixtures().items():
        (main / rel).parent.mkdir(parents=True, exist_ok=True)
        (main / rel).write_bytes(body)
    cases = case_list.all_cases() if only is None else only
    files = case_list.file_names(cases)
    asked = case_list.asked_names(cases)
    lines = ["loadercases 1"]
    for c in cases:
        path = main / files[c.name]
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(c.data)
        for rel, body in c.files.items():
            dest = path.parent / rel[len(BESIDE) :] if rel.startswith(BESIDE) else main / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(body)
        for ext, extra in case_extras(c, hand_only=hand_only).items():
            path.with_suffix("." + ext).write_bytes(extra)
        for side, loader in (("ref", c.loader), ("engine", c.engine_loader)):
            if c.expect(side) is not None:
                line = f"case {c.name} side={side} loader={loader} file={asked[c.name]} group={c.group}"
                if c.itype:
                    line += f" itype={c.itype}"
                if c.args:
                    line += " args=" + ",".join(f"{k}:{quote(v)}" for k, v in c.args.items())
                if c.cvars and side == "ref":
                    line += " cvars=" + ",".join(f"{k}:{v}" for k, v in c.cvars.items())
                lines.append(line)
    (out / "cases.txt").write_text("\n".join(lines) + "\n", newline="\n")
    (out / FILES_JSON).write_text(json.dumps({c.name: files[c.name] for c in cases}), newline="\n")
    index = {"parts": sorted({c.part for c in cases}), "maps": [c.name for c in cases if valid_map(c)]}
    (out / INDEX_JSON).write_text(json.dumps(index), newline="\n")
    return cases


# ---- check: the results against what each case says ----

FIELD = re.compile(r'(\w+)=("[^"]*"|\S+)')


def parse_results(text: str) -> dict[str, dict[str, str]]:
    """kploader's lines (result NAME key=value ...; a quoted value loses its quotes) by case name"""
    out: dict[str, dict[str, str]] = {}
    for line in text.splitlines():
        words = line.split(" ", 2)
        if len(words) >= 2 and words[0] == "result":  # noqa: PLR2004 (the word and the name)
            fields = words[2] if len(words) > 2 else ""  # noqa: PLR2004
            out[words[1]] = {k: v.strip('"') for k, v in FIELD.findall(fields)}
    return out


def parse_answers(text: str) -> dict[str, dict[int, str]]:
    """the lines "answer NAME N KIND key=value ..." of a collision case: what follows the number, by case and number"""
    out: dict[str, dict[int, str]] = {}
    for line in text.splitlines():
        words = line.split(" ", 3)
        if len(words) == 4 and words[0] == "answer":  # noqa: PLR2004 (the word, the name, the number and the answer)
            out.setdefault(words[1], {})[int(words[2])] = words[3]
    return out


def read_golden(group: str) -> dict[str, str]:
    """the answers a group pins: "NAME N answer" lines of answers/GROUP.txt, by "NAME N" """
    path = ANSWERS / f"{group}.txt"
    out: dict[str, str] = {}
    if path.exists():
        for line in path.read_text().splitlines():
            name, number, rest = line.split(" ", 2)
            out[f"{name} {number}"] = rest  # a number may carry @platform: that platform's answer
    return out


def hand_difference(i: int, query: Query, answer: str) -> str:
    """what the answer to query number i has that the query's hand values do not expect (empty: nothing)"""
    kind, fields = cmquery.parse_answer(answer)
    for key, value in query.hand.items():
        have = fields.get(key)
        if have != value:
            got_text, want_text = cmquery.decimal(have or "nothing"), cmquery.decimal(value)
            return f"query {i} ({query.line}): {kind} {key} is {got_text}, expected {want_text}"
    for key, (floats, tolerance) in query.near.items():
        far = cmquery.far_from(fields.get(key), floats, tolerance)
        if far:
            return f"query {i} ({query.line}): {kind} {key} {far}"
    return ""


def pinned_answer(golden: dict[str, str], name: str, i: int, platform: str) -> str | None:
    """the answer pinned for query i of a case: this platform's own if the file has one, else the common one"""
    return golden.get(f"{name} {i}@{platform}", golden.get(f"{name} {i}"))


def answer_difference(
    want: Answers, got: dict[int, str], name: str, golden: dict[str, str] | None, platform: str = ""
) -> str:
    """what the answers of a case have that its queries do not expect: a missing answer, a hand value that is not the
    answer's, then (with golden) a line that is not the pinned one"""
    for i, query in enumerate(want.queries):
        if i not in got:
            return f"query {i} ({query.line}) has no answer"
        why = hand_difference(i, query, got[i])
        if why:
            return why
    if golden is not None:
        for i, query in enumerate(want.queries):
            pinned = pinned_answer(golden, name, i, platform)
            if pinned is None:
                return f"query {i} ({query.line}) has no pinned answer (bless the group)"
            if pinned != got[i]:
                return f"query {i} ({query.line}): the answer changed ({cmquery.differences(pinned, got[i])})"
    extra = sorted(k for k in got if k >= len(want.queries))
    return f"answers {extra} have no query" if extra else ""


def refusal_difference(want: Drop, result: dict[str, str]) -> str:
    """what a refusal has that the case does not expect"""
    verdict = "fatal" if want.level == ERR_FATAL else "drop"
    if result.get("verdict") != verdict:
        return f"expected a refusal ({want.msg}), the loader gave: {result.get('verdict')}"
    if int(result.get("level", "-1")) != want.level:
        return f"refused at level {result.get('level')}, expected {want.level}"
    if not re.search(want.msg, result.get("msg", "")):
        return f"refused with: {result.get('msg')} (expected: {want.msg})"
    return ""


def nothing_difference(want: Refuse, result: dict[str, str]) -> str:
    """what a result has that a loader giving nothing back (and saying why) does not"""
    if result.get("verdict") != "none":
        return f"expected the loader to give nothing back ({want.msg}), it gave: {result.get('verdict')}"
    if not re.search(want.msg, result.get("msg", "")):
        return f"the loader said: {result.get('msg')} (expected: {want.msg})"
    for key, value in want.fields.items():
        if result.get(key) != value:
            return f"{key}: the loader says {result.get(key)}, expected {value}"
    return ""


def difference(case: Case, side: str, file: str, result: dict[str, str]) -> str:
    """what the result has that the case does not expect (empty: it is what the case says)"""
    want = case.expect(side)
    if isinstance(want, Drop):
        return refusal_difference(want, result)
    if isinstance(want, Refuse):
        return nothing_difference(want, result)
    if result.get("verdict") != "ok":
        return f"expected the file to load, the loader gave: {result.get('verdict')} {result.get('msg', '')}"
    for key, value in case.fields(side, file).items():
        got = result.get(key)
        if value.startswith("re:"):  # a regular expression over the value with its %XX decoded
            if got is None or not re.search(value[3:], unquote(got)):
                return f"{key}: the loader says {got}, expected a match of {value[3:]}"
        elif got != value:
            return f"{key}: the loader says {got}, expected {value}"
    return ""


def compare(
    side: str,
    cases: list[Case],
    results: dict[str, dict[str, str]],
    status: str,
    files: dict[str, str],
    *,
    answers: dict[str, dict[int, str]] | None = None,
    golden: dict[str, str] | None = None,
) -> int:
    """prints FAIL, KNOWN and FIXED lines and a summary; 1 when something failed. answers: the answer lines of the
    collision cases; golden: the lines they must be (None: only their hand values are checked)"""
    failed = known = 0
    cases = [c for c in cases if c.expect(side) is not None]
    for c in cases:
        result = results.get(c.name)
        want = c.expect(side)
        if result is None:
            why = f"no result ({status})"
        elif isinstance(want, Answers):
            why = answer_difference(want, (answers or {}).get(c.name, {}), c.name, golden, result.get("platform", ""))
        else:
            why = difference(c, side, files[c.name], result)
        if c.open and result is not None:
            if why:
                known += 1
                print(f"KNOWN {c.open}: {c.name}: {why}")
            else:
                failed += 1
                print(f"FIXED {c.open}: {c.name}: remove the mark")
        elif why:
            failed += 1
            print(f"FAIL {c.name}: {why}")
        elif c.known and isinstance(c.expect(side), Drop | Refuse):
            known += 1
            print(f"KNOWN {c.known}: {c.name} (as it is today)")
    print(f"{side}: {len(cases)} cases: {len(cases) - failed - known} as expected, {known} known, {failed} failed")
    return 1 if failed else 0


def results_file(args: argparse.Namespace, out: Path) -> Path:
    """the results file of a program on a group: one for each program, as two programs run a side's group at once
    (kphost and kpcmodel the engine side of a cm_* group, in their CTest tests), and a file the other also wrote would
    lose results. Without --exe the side's own program's (kploader, kphost) of an earlier run"""
    program = Path(args.exe).stem if args.exe else {"ref": "kploader", "engine": "kphost"}[args.side]
    return out / f"results-{program}-{args.group}.txt"


def run_loader(args: argparse.Namespace, out: Path, results: Path) -> str:
    """the program of the side on the group (kploader, or kphost from the game folder); what to say when it
    leaves no result"""
    if args.side == "ref":
        return run_program(args, [args.exe, "--cases", str(out), "--group", args.group, "--out", str(results)], None)
    # the engine refuses a long home folder, so it gets a short one of its own in the temporary folder, whatever the
    # depth of the build tree, and a different one for each run
    with tempfile.TemporaryDirectory(prefix="kpl") as home:
        command = [
            args.exe,
            "--home",
            home,
            "--loader-cases",
            str(out / "cases.txt"),
            "--loader-out",
            str(results),
            "--loader-group",
            args.group,
        ]
        return run_program(args, command, out / "game")


def run_program(args: argparse.Namespace, command: list[str], cwd: Path | None) -> str:
    """runs the loader's command; what to say when it leaves no result"""
    try:
        run = subprocess.run(command, capture_output=True, text=True, check=False, cwd=cwd, timeout=args.timeout)  # noqa: S603
    except subprocess.TimeoutExpired:
        return f"{Path(args.exe).name} did not finish in {args.timeout:g} s"
    said = run.stdout.strip().splitlines()[-1] if run.stdout.strip() else ""  # the program's count of the cases it ran
    print(said)
    return f"{Path(args.exe).name} exited with {run.returncode} ({said or 'no count'}): {run.stderr.strip()[-300:]}"


def check(args: argparse.Namespace) -> int:
    """the loader of a side (--exe) on a group, then its results against the cases; or the results of an earlier run"""
    out = Path(args.cases)
    line = f"^case .* side={re.escape(args.side)} .* group={re.escape(args.group)}( |$)"
    if not re.search(line, (out / "cases.txt").read_text(), re.MULTILINE):
        print(f"{args.group}: no case for the {args.side} side")
        return SKIPPED
    cases = case_list.load(args.group)
    if args.exe and Path(args.exe).stem == "kpcmodel":
        cases = [c for c in cases if c.engine_loader in KPCMODEL_LOADERS]
    results = results_file(args, out)
    status = "no results file"
    if args.exe:
        status = run_loader(args, out, results)
    text = results.read_text() if results.exists() else ""
    parsed = parse_results(text)
    answers = parse_answers(text)
    if args.bless:
        return bless(args, out, cases, results)
    golden = read_golden(args.group) if any(isinstance(c.expect(args.side), Answers) for c in cases) else None
    code = compare(args.side, cases, parsed, status, read_files(out), answers=answers, golden=golden)
    return code or stale_golden(args.group, cases, golden)


def stale_golden(group: str, cases: list[Case], golden: dict[str, str] | None) -> int:
    """a pinned answer of a case or query the group no longer has"""
    if golden is None:
        return 0
    have = {f"{c.name} {i}" for c in cases if isinstance(c.engine, Answers) for i in range(len(c.engine.queries))}
    stale = sorted(k for k in golden if k.split("@")[0] not in have)
    for key in stale:
        print(f"FAIL {group}.txt: {key} is pinned and no query makes it")
    return 1 if stale else 0


def bless(args: argparse.Namespace, out: Path, cases: list[Case], results: Path) -> int:
    """writes the group's answers file from this run, when every hand value holds and a second run gives the same
    answers. With --variants only this platform's own lines are written: for each query whose answer is not the common
    one, the line of this platform (and none for a query whose answer is the common one)"""
    if not args.exe:
        print("bless needs --exe")
        return 1
    answers = parse_answers(results.read_text())
    parsed = parse_results(results.read_text())
    if compare(args.side, cases, parsed, "bless", read_files(out), answers=answers):
        print("not blessed: a hand value fails")
        return 1
    run_loader(args, out, results)
    if parse_answers(results.read_text()) != answers:
        print("not blessed: a second run gave other answers")
        return 1
    platform = next((r["platform"] for r in parsed.values() if "platform" in r), "")
    pinned = read_golden(args.group)
    lines = []
    for c in cases:
        if not isinstance(c.engine, Answers):
            continue
        for i in range(len(c.engine.queries)):
            key, answer = f"{c.name} {i}", answers[c.name][i]
            if args.variants:
                if pinned.get(key) != answer:
                    pinned[f"{key}@{platform}"] = answer
                else:
                    pinned.pop(f"{key}@{platform}", None)
            else:
                pinned[key] = answer
            lines += [f"{k} {pinned[k]}" for k in sorted(pinned) if k.split("@")[0] == key]  # the common line first
    ANSWERS.mkdir(exist_ok=True)
    (ANSWERS / f"{args.group}.txt").write_text("\n".join(lines) + "\n", newline="\n")
    print(f"blessed {len(lines)} answers of {args.group}")
    return 0


def worst(args: argparse.Namespace) -> int:
    """one file at the loaders' limits: made in its own folder (nothing else is written), loaded, and checked"""
    cases = case_list.worst_cases(args.name)
    if not cases:
        print(f"no worst-case file {args.name}")
        return 1
    if not any(c.expect(args.side) is not None for c in cases):
        print(f"{args.name}: nothing to load on the {args.side} side")
        return SKIPPED
    out = Path(args.dir)
    t0 = time.monotonic()
    write_cases(out, cases)
    print(f"made {len(cases)} cases in {time.monotonic() - t0:.1f} s, {sum(len(c.data) for c in cases)} bytes")
    args.group = case_list.WORST
    args.cases = str(out)
    results = results_file(args, out)
    t0 = time.monotonic()
    status = run_loader(args, out, results)
    print(f"loaded in {time.monotonic() - t0:.1f} s")
    parsed = parse_results(results.read_text()) if results.exists() else {}
    return compare(args.side, cases, parsed, status, case_list.file_names(cases))


def facts_text(data: bytes, layout: int) -> str:
    """the facts of a map file's header for a layout (0 IBSP, 1 QBSP) as kpbspfacts prints them after the file's name,
    worked out from the Construct-parsed header with unbounded integers: the result, the ident and version as numbers,
    and for each lump its offset, length, record size, whole records, inside and whole"""
    if len(data) < bsp.HEADER_SIZE:
        return "-1 0 0"
    header = bsp.dheader_t.parse(data[: bsp.HEADER_SIZE])
    out = [f"0 {int.from_bytes(header.ident, 'little', signed=True)} {header.version}"]
    for i, lump in enumerate(header.lumps):
        ofs, length, size = lump.fileofs, lump.filelen, bsp.item_size(i, ("IBSP", "QBSP")[layout])
        inside = ofs >= 0 and length >= 0 and ofs + length <= len(data)
        whole = length >= 0 and length % size == 0
        out.append(f"{ofs},{length},{size},{length // size if length >= 0 else 0},{int(inside)},{int(whole)}")
    return " ".join(out)


def facts_difference(got: str, data: bytes, layout: int) -> str:
    """what kpbspfacts printed for a file and a layout against facts_text: empty when equal, else a difference"""
    want = facts_text(data, layout)
    if got == want:
        return ""
    for i, (a, b) in enumerate(zip(got.split(), want.split(), strict=False)):
        if a != b:
            return f"field {i} is {a}, expected {b}"
    return f"{len(got.split())} fields, expected {len(want.split())}"


def twin_facts_difference(original: str, twin: str) -> str:
    """the twin read as QBSP must have, lump by lump, the original's count, inside and whole, and its version"""
    o, t = original.split(), twin.split()
    if len(o) != len(t) or o[0] != t[0]:
        return "the two do not both have a header"
    if o[0] == "0" and o[2] != t[2]:
        return f"version {t[2]} for the twin, {o[2]} for the file"
    for i in range(3, len(o)):
        _, _, _, count, inside, whole = o[i].split(",")
        _, _, _, tcount, tinside, twhole = t[i].split(",")
        if (count, inside, whole) != (tcount, tinside, twhole):
            return f"lump {i - 3}: the twin has {tcount}, {tinside}, {twhole}; the file {count}, {inside}, {whole}"
    return ""


def run_bspfacts(exe: str, files: dict[str, bytes], work: Path) -> dict[str, list[str]]:
    """kpbspfacts over files (written to work under names of their own): for each, its two lines without the name"""
    names = {}
    for i, (name, data) in enumerate(files.items()):
        (work / f"f{i:05d}.bsp").write_bytes(data)
        names[f"f{i:05d}.bsp"] = name
    done = subprocess.run([exe, *sorted(names)], cwd=work, capture_output=True, text=True, check=False)  # noqa: S603
    if done.returncode:
        msg = f"kpbspfacts ended with {done.returncode}: {done.stderr.strip()}"
        raise FormatError(msg)
    out: dict[str, list[str]] = {names[n]: [] for n in names}
    for line in done.stdout.splitlines():
        name, _, rest = line.split(" ", 2)
        out[names[name]].append(rest)
    return out


def bspfacts(args: argparse.Namespace) -> int:
    """kpbspfacts on every map of the cases folder, in both layouts, against facts_text; then on the QBSP twin of each
    valid map case: the same counts, inside and whole as the original"""
    maps = {n: d for n, d in game_files(Path(args.cases)).items() if n.endswith(".bsp")}
    named = read_files(Path(args.cases))
    twins, _ = twinned(None if args.all else TWIN_LIMIT, valid_maps(Path(args.cases)))
    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        files = {**maps, **{f"twin:{n}": t for n, (_, t) in twins.items()}}
        try:
            got = run_bspfacts(args.exe, files, work)
        except FormatError as e:
            print(f"FAIL {e}")
            return 1
        for name, data in files.items():
            if len(got[name]) != LAYOUTS:
                problems.append(f"{name}: kpbspfacts printed {len(got[name])} lines, not {LAYOUTS}")
                continue
            for layout in range(LAYOUTS):
                why = facts_difference(got[name][layout], data, layout)
                if why:
                    problems.append(f"{name} (layout {layout}): {why}")
        for n in twins:
            original = got[named[n]]
            if len(original) == LAYOUTS and len(got[f"twin:{n}"]) == LAYOUTS:
                why = twin_facts_difference(original[0], got[f"twin:{n}"][1])
                if why:
                    problems.append(f"{n}: {why}")
    for line in problems:
        print(f"FAIL {line}")
    print(f"{len(maps)} maps and {len(twins)} twins, both layouts: {len(problems)} problems")
    return 1 if problems else 0


# ---- twins-compare: each map case and its QBSP twin, in both loaders ----

TWIN = ".twin"  # appended to a case's name (and the file name it fixes) for its QBSP twin
MIN_STEM = 4  # a file's stem is replaced in a value only when it is this long (a short one would match words)
NOT_COMPARED = ("checksum",)  # results that are of the file's own bytes: the twin's file is another file
CHECKSUM_ANSWER = re.compile(r"\bchecksum=\d+")  # a load's answer holds the file's checksum
LAYOUT_WORDS = re.compile(r"\b[IQ]BSP\b")  # what a refusal says about the layout of the map file


def twin_case(c: Case, twin: bytes) -> Case:
    """the case for the QBSP twin of c's map: the same expectations and queries, the twin's bytes"""
    base, dot, ext = c.path.rpartition(".")
    return dataclasses.replace(c, name=c.name + TWIN, data=twin, path=f"{base}{TWIN}{dot}{ext}" if c.path else "")


def twin_text(value: str, file: str) -> str:
    """a result's value with what is the file's own (its name) and the layout's (IBSP, QBSP) taken out"""
    value = value.replace(file, "FILE")
    stem = Path(file).stem
    return LAYOUT_WORDS.sub("BSP", value.replace(stem, "FILE") if len(stem) >= MIN_STEM else value)


def twin_result_difference(a: dict[str, str], b: dict[str, str], files: tuple[str, str]) -> str:
    """what the result for the twin has that the original's does not (empty: the same, apart from the file's own
    values and the layout's words in a refusal)"""
    for key in sorted(a.keys() | b.keys()):
        if key.startswith(NOT_COMPARED):
            continue
        have, got = a.get(key), b.get(key)
        if (have, got) != (None, None) and (
            have is None or got is None or twin_text(have, files[0]) != twin_text(got, files[1])
        ):
            return f"{key}: the file gives {have}, its twin {got}"
    return ""


def twin_answers_difference(a: dict[int, str], b: dict[int, str]) -> str:
    """the first query whose answer for the twin is not the original's (empty: all are)"""
    if not a:
        return "no answers"
    for i in sorted(a.keys() | b.keys()):
        have, got = (CHECKSUM_ANSWER.sub("checksum=FILE", x[i]) if i in x else None for x in (a, b))
        if have != got:
            return f"query {i}: the file gives {a.get(i)}, its twin {b.get(i)}"
    return ""


def twin_run(args: argparse.Namespace, out: Path, side: str, group: str, exe: str) -> tuple[str, str]:
    """a loader program (kploader on the ref side, kpcmodel on the engine side) on a group of the twins folder: its
    results text, and what to say when it left none"""
    ns = argparse.Namespace(exe=exe, side=side, group=group, timeout=args.timeout)
    results = results_file(ns, out)
    status = run_loader(ns, out, results)
    return (results.read_text() if results.exists() else ""), status


def twins_compare(args: argparse.Namespace) -> int:
    """each valid map case up to TWIN_LIMIT bytes (all: of any size) and its QBSP twin loaded by the renderer's loader
    and the collision loader: the same results (counts, values, refusals, answers). A difference is a FAIL line with the
    case's name; 77 when no case has a twin"""
    twins, _ = twinned(None if args.all else TWIN_LIMIT)
    if not twins:
        print("no valid map case has a QBSP twin")
        return SKIPPED
    by_name = {c.name: c for c in case_list.all_cases()}
    cases = [by_name[n] for n in twins]
    pairs = [(c, twin_case(c, twins[c.name][1])) for c in cases]
    out = Path(args.dir)
    write_cases(out, cases + [t for _, t in pairs])
    files = case_list.file_names(cases + [t for _, t in pairs])
    failed = compared = 0
    for side, exe in (("ref", args.ref_exe), ("engine", args.cm_exe)):
        runs: dict[str, tuple[dict[str, dict[str, str]], dict[str, dict[int, str]], str]] = {}
        for group in sorted({c.group for c in cases}):
            if any(c.group == group and c.expect(side) is not None for c in cases):
                text, status = twin_run(args, out, side, group, exe)
                runs[group] = (parse_results(text), parse_answers(text), status)
        for original, twin in pairs:
            if original.expect(side) is None or (side == "engine" and original.engine_loader not in KPCMODEL_LOADERS):
                continue
            results, answers, status = runs[original.group]
            compared += 1
            names = (original.name, twin.name)
            if names[0] not in results or names[1] not in results:
                why = f"no result ({status})"
            elif isinstance(original.expect(side), Answers):
                why = twin_result_difference(results[names[0]], results[names[1]], (files[names[0]], files[names[1]]))
                why = why or twin_answers_difference(answers.get(names[0], {}), answers.get(names[1], {}))
            else:
                why = twin_result_difference(results[names[0]], results[names[1]], (files[names[0]], files[names[1]]))
            if why:
                failed += 1
                print(f"FAIL {original.name} ({side}): {why}")
    print(f"{len(pairs)} twins, {compared} comparisons: {failed} differ")
    return 1 if failed else 0


def read_files(folder: Path) -> dict[str, str]:
    """each case's file, as write_cases wrote them into the cases folder"""
    files: dict[str, str] = json.loads((folder / FILES_JSON).read_text())
    return files


def read_index(folder: Path) -> dict[str, list[str]]:
    """the partition ids and the valid map cases of the cases folder, as write_cases wrote them"""
    index: dict[str, list[str]] = json.loads((folder / INDEX_JSON).read_text())
    return index


def valid_maps(folder: Path) -> dict[str, bytes]:
    """the files of the valid map cases in the cases folder, by case name"""
    files = read_files(folder)
    return {n: (folder / "game" / "main" / files[n]).read_bytes() for n in read_index(folder)["maps"]}


def game_files(cases: Path) -> dict[str, bytes]:
    """the files below OUT/game/main that run.py cases wrote (the game name of each, with its bytes)"""
    main = cases / "game" / "main"
    return {p.relative_to(main).as_posix(): p.read_bytes() for p in sorted(main.rglob("*")) if p.is_file()}


def tags(out: Path, cases: Path | None) -> int:
    """one JSON line a file of the case folder: its kind and its tags (vocabulary 1), sorted by name"""
    with tempfile.TemporaryDirectory() as tmp:
        folder = cases or Path(tmp)
        if not cases:
            write_cases(folder)
        files = game_files(folder)
    lines = []
    for rel, data in files.items():
        kind, found, err = describe(rel, data)
        lines.append(
            json.dumps(
                {"v": VOCABULARY, "name": rel, "kind": kind, "bytes": len(data), "tags": found, "err": err},
                separators=(",", ":"),
            )
        )
    out.write_text("\n".join(lines) + "\n", newline="\n")
    print(f"{len(lines)} files in {out}")
    return 0


def seeds(out: Path, cases: Path | None) -> int:
    """the case files as inputs for a fuzzer, a folder for each harness"""
    with tempfile.TemporaryDirectory() as tmp:
        folder = cases or Path(tmp)
        if not cases:
            write_cases(folder)
        files = game_files(folder)
    count = write_seeds(files, out)
    for target, n in count.items():
        print(f"{target}: {n}")
    print(f"{sum(count.values())} inputs in {out}")
    return 0


def coverage(cases: Path | None) -> int:
    """every partition id the cases declare has a case (cases: the folder run.py cases wrote; default: made now)"""
    have = set(read_index(cases)["parts"]) if cases else {c.part for c in case_list.all_cases()}
    missing = [p for p in case_list.DECLARED_PARTS if p not in have]
    undeclared = sorted(have - set(case_list.DECLARED_PARTS))
    for p in missing:
        print(f"FAIL {p}: no case")
    for p in undeclared:
        print(f"FAIL {p}: a case of a partition DECLARED_PARTS does not list")
    print(f"{len(case_list.DECLARED_PARTS)} partitions, {len(missing)} without a case")
    return 1 if missing or undeclared else 0


TIMEOUT_HELP = "seconds the program may run (default: no limit); the cases it did not reach then have no result"


def main() -> int:  # noqa: C901, PLR0911, PLR0915
    p = argparse.ArgumentParser(description="The loader tests (tests/README.md).")
    sub = p.add_subparsers(dest="cmd", required=True)
    st = sub.add_parser("selftest", help="check the formats against the generated maps")
    st.add_argument("--cases", help="the folder run.py cases wrote (default: the cases are made for the run)")
    c = sub.add_parser("cases", help="write the case files and the manifest")
    c.add_argument("dir")
    c.add_argument("--hand-only", action="store_true", help="collision cases: only the queries with a hand value")
    k = sub.add_parser("check", help="run a loader program on a group and compare its results")
    k.add_argument("--cases", required=True, help="the folder run.py cases wrote")
    k.add_argument("--group", required=True)
    k.add_argument("--side", choices=["ref", "engine"], default="ref", help="ref: kploader, engine: kphost")
    k.add_argument(
        "--exe",
        help="kploader, kphost or kpcmodel; without it the results of kploader's or kphost's earlier run are read",
    )
    k.add_argument("--timeout", type=float, help=TIMEOUT_HELP)
    k.add_argument("--bless", action="store_true", help="write the group's pinned collision answers from this run")
    k.add_argument(
        "--variants", action="store_true", help="with --bless: write only this platform's lines where it differs"
    )
    w = sub.add_parser("worst", help="make, load and check one file at the loaders' limits")
    w.add_argument("name")
    w.add_argument("--dir", required=True, help="the folder to make it in (emptied first)")
    w.add_argument("--side", choices=["ref", "engine"], default="ref")
    w.add_argument("--exe", required=True)
    w.add_argument("--timeout", type=float, help=TIMEOUT_HELP)
    li = sub.add_parser("list", help="list the groups")
    li.add_argument("--names", action="store_true", help="the names only")
    li.add_argument("--worst", action="store_true", help="the names of the files at the limits")
    tg = sub.add_parser("tags", help="the tags of the case files, one JSON line a file")
    tg.add_argument("out")
    tg.add_argument("--cases", help="the folder run.py cases wrote (default: made for the run)")
    sd = sub.add_parser("seeds", help="the case files as inputs for a fuzzer")
    sd.add_argument("dir")
    sd.add_argument("--cases", help="the folder run.py cases wrote (default: made for the run)")
    tw = sub.add_parser("twins", help="the QBSP twins of the valid map cases, as files, each checked lossless")
    tw.add_argument("dir")
    tc = sub.add_parser("twins-compare", help="each map case and its QBSP twin give the same results in both loaders")
    tc.add_argument("--dir", required=True, help="the folder to write the twins' cases in (emptied first)")
    tc.add_argument("--ref-exe", required=True, help="kploader")
    tc.add_argument("--cm-exe", required=True, help="kpcmodel")
    tc.add_argument("--timeout", type=float, help=TIMEOUT_HELP)
    tc.add_argument("--all", action="store_true", help="the twins of the maps of any size (minutes)")
    bf = sub.add_parser(
        "bspfacts", help="qcommon/bsplump.c's facts on every map case and its QBSP twin, against Python's own"
    )
    bf.add_argument("--exe", required=True, help="kpbspfacts")
    bf.add_argument("--cases", required=True, help="the folder run.py cases wrote")
    bf.add_argument("--all", action="store_true", help="the twins of the maps of any size (a few minutes)")
    cv = sub.add_parser("coverage", help="every declared partition has a case")
    cv.add_argument("--cases", help="the folder run.py cases wrote (default: the cases are made for the run)")
    a = p.parse_args()
    if a.cmd == "selftest":
        return selftest(Path(a.cases) if a.cases else None)
    if a.cmd == "cases":
        print(f"{len(write_cases(Path(a.dir), hand_only=a.hand_only))} cases in {a.dir}")
        return 0
    if a.cmd == "check":
        return check(a)
    if a.cmd == "worst":
        return worst(a)
    if a.cmd == "tags":
        return tags(Path(a.out), Path(a.cases) if a.cases else None)
    if a.cmd == "seeds":
        return seeds(Path(a.dir), Path(a.cases) if a.cases else None)
    if a.cmd == "twins":
        return write_twins(Path(a.dir))
    if a.cmd == "twins-compare":
        return twins_compare(a)
    if a.cmd == "bspfacts":
        return bspfacts(a)
    if a.cmd == "list":
        if a.worst:
            print(chr(10).join(case_list.worst_names()))
            return 0
        for g in case_list.groups():
            print(g if a.names else f"{g}: {len(case_list.load(g))} cases")
        return 0
    return coverage(Path(a.cases) if a.cases else None)


if __name__ == "__main__":
    sys.exit(main())
