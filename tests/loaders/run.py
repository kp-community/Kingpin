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
"""run.py: the loader tests' commands (tests/README.md, "The loader tests"). selftest: the Construct formats against
the maps the replay tests generate, and against themselves."""

import argparse
import struct
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(TESTS), str(TESTS / "replay")]  # loaders.*, and gen.* of the replay tests

from gen import content  # noqa: E402
from loaders.formats import bsp  # noqa: E402
from loaders.formats.common import FormatError, Layout, block_checksum, md4  # noqa: E402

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


def check_layouts() -> list[str]:
    """a map laid out in other ways (lumps in another order, unaligned, with gaps, trailing bytes, and two lumps that
    share bytes) parses to a layout that builds the same file"""
    small = bsp.minimal(lit=True)
    small.pop = small.lump_bytes(bsp.LUMP_PLANES)[:8]  # the unused lump holds the planes' first bytes
    standard = small.build()
    planes_at = int.from_bytes(standard[8 + bsp.LUMP_PLANES * 8 :][:4], "little")
    layouts = {
        "reversed": Layout(order=list(reversed(range(bsp.HEADER_LUMPS)))),
        "unaligned": Layout(align=1),
        "gaps": Layout(gaps={bsp.LUMP_NODES: bytes([7]) * 5, bsp.LUMP_FACES: bytes([255]) * 3}),
        "trailing": Layout(trailing=b"trailing bytes"),
        "shared": Layout(at={bsp.LUMP_POP: planes_at}),
    }
    problems = []
    for name, layout in layouts.items():
        problems += check_round_trip(f"minimal, layout {name}", small.build(layout))
    return problems


def check_generated() -> list[str]:
    """every map the replay tests generate: build(parse(file)) is the file"""
    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        content.build(Path(tmp))
        maps = sorted(Path(tmp, "main", "maps").glob("*.bsp"))
        for path in maps:
            data = path.read_bytes()
            if path.name not in UNREADABLE:
                problems += check_round_trip(path.name, data)
                continue
            try:
                bsp.parse(data)
            except FormatError:
                continue
            problems.append(f"{path.name}: parse() takes a file that has a lump outside it")
        print(f"{len(maps)} generated maps")
    return problems


def selftest() -> int:
    """the formats against the generated maps and against known values; 0 when all hold"""
    problems = check_checksums() + check_minimal() + check_layouts() + check_generated()
    for line in problems:
        print(f"FAIL {line}")
    return 1 if problems else 0


def main() -> int:
    p = argparse.ArgumentParser(description="The loader tests (tests/README.md).")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("selftest", help="check the formats against the generated maps")
    a = p.parse_args()
    if a.cmd == "selftest":
        return selftest()
    return 2


if __name__ == "__main__":
    sys.exit(main())
