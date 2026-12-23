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
"""cm_areas.py: the areas and their portals (CM_AreasConnected, CM_SetAreaPortalState, CM_WriteAreaBits, the portal
state file), on the cma_* maps of formats/cmworld.py: areas 0 to n - 1, each with the area portal records its list
holds (a portal joining two areas has a record in each list, with the same number). Every portal starts closed. A
flood number is given to each area that is not 0 when the portals are flooded, and two areas are connected when
theirs are the same; area 0 is never started from, so it has its own number, 0, unless a flood reaches it."""

import hashlib
import struct
from collections.abc import Iterator

from gen import bsp as gen_bsp
from loaders.cases import Case, Query, ctrace
from loaders.formats import bsp
from loaders.formats import cmworld as w


def conn(a: int, b: int, *, want: bool) -> Query:
    return Query(f"conn {a} {b}", {"c": "1" if want else "0"})


def done(line: str) -> Query:
    """a query that changes the map's state and answers only that it did: what it did is what the queries after it
    show"""
    return Query(line, golden="an action: its effect is what the following queries show", setup=True)


def portal(number: int, value: int = 1) -> Query:
    return done(f"portal {number} {value}")


def bits(area: int, count: int, row: str) -> Query:
    return Query(f"areabits {area}", {"n": str(count), "bits": row, "guard": "ok"})


def block(words: dict[int, int], count: int = 1024) -> dict[str, str]:
    """what the portal state's answer holds for these nonzero words of count (1,024 unless the map has more area portal
    records): the digest of the words, the list, and the count where it is not 1,024"""
    data = bytearray(4 * count)
    for index, value in words.items():
        struct.pack_into("<i", data, 4 * index, value)
    listed = ",".join(f"{i}:{v}" for i, v in sorted(words.items())) or "-"
    got = {"sha": hashlib.sha256(bytes(data)).hexdigest()[:16], "nz": listed}
    return got if count == 1024 else got | {"words": str(count)}  # noqa: PLR2004 (the state every map keeps)


def drops(line: str, msg: str) -> Query:
    return Query(line, {"drop": "1", "msg": msg})


def chain() -> bsp.Bsp:
    """cma_chain: areas 0 to 3; portal 0 joins 1 and 2, portal 1 joins 2 and 3 (area 0 has none)"""
    return w.areas(4, w.both([(0, 1, 2), (1, 2, 3)]))


def flood_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.ar.chain",
        "CM-AR-1",
        "areas 1, 2 and 3 in a chain: connected to themselves, not to each other while the portals are closed, joined "
        "by an open portal, transitive through two, and apart again when one closes",
        chain(),
        [
            conn(1, 1, want=True),
            conn(1, 2, want=False),
            portal(0),
            conn(1, 2, want=True),
            conn(2, 3, want=False),
            conn(1, 3, want=False),
            portal(1),
            conn(1, 3, want=True),
            conn(3, 1, want=True),
            portal(0, 0),
            conn(1, 2, want=False),
            conn(2, 3, want=True),
            portal(1, 0),
            conn(2, 3, want=False),
        ],
    )
    yield ctrace(
        "cm.ar.area_zero",
        "CM-AR-2",
        "area 0 is never started from: it is connected to itself and to no other area while no portal leads into it, "
        "whatever is open; a portal that leads into it joins it to the area the flood came from",
        chain(),
        [conn(0, 0, want=True), conn(0, 1, want=False), portal(0), portal(1), conn(0, 3, want=False)],
    )
    yield ctrace(
        "cm.ar.area_zero_joined",
        "CM-AR-2",
        "areas 0 and 1 with a portal listed in both: open, area 0 is joined to area 1",
        w.areas(2, w.both([(0, 0, 1)])),
        [conn(0, 1, want=False), portal(0), conn(0, 1, want=True), bits(0, 1, "03"), bits(1, 1, "03")],
    )
    yield ctrace(
        "cm.ar.area_zero_one_way",
        "CM-AR-2",
        "a portal listed only in area 1's records, leading into area 0: open, the flood from area 1 reaches area 0 and "
        "joins it, with no error (a flood started from area 0 would have numbered it first, and the one from area 1 "
        "would then be refused as a reflood)",
        w.areas(2, {1: [(0, 0)]}),
        [conn(0, 1, want=False), portal(0), conn(0, 1, want=True), bits(1, 1, "03")],
    )
    yield ctrace(
        "cm.ar.range",
        "CM-AR-3",
        "an area that is not one (-1, the count) is refused, as is a connection test of it; with map_noareas set every "
        "pair is connected and nothing is refused",
        chain(),
        [
            drops("conn -1 0", "area > numareas"),
            drops("conn 0 4", "area > numareas"),
            drops("conn 4 0", "area > numareas"),
            drops("conn 0 -1", "area > numareas"),
            done("cvar map_noareas 1"),
            conn(-1, 0, want=True),
            conn(99, 100, want=True),
            conn(1, 2, want=True),
            done("cvar map_noareas 0"),
            conn(1, 2, want=False),
        ],
    )
    yield ctrace(
        "cm.ar.set_state",
        "CM-AR-4",
        "opening and closing: open, close, open twice, close an open one; a value of 2 is stored as 2 (any "
        "non-zero opens)",
        chain(),
        [
            portal(0),
            conn(1, 2, want=True),
            portal(0, 0),
            conn(1, 2, want=False),
            portal(0),
            portal(0),
            conn(1, 2, want=True),
            portal(1, 2),
            conn(2, 3, want=True),
            Query("wportal", block({0: 1, 1: 2})),
            portal(0, 0),
            portal(0, 0),
            conn(1, 2, want=False),
        ],
    )
    yield ctrace(
        "cm.ar.set_range",
        "CM-AR-5",
        "a portal number outside the records' count (4: two portals of two records each) is refused, -1 too; one "
        "inside it is taken though no area uses it",
        chain(),
        [
            drops("portal -1 1", "areaportal > numareaportals"),
            drops("portal 4 1", "areaportal > numareaportals"),
            portal(3),
            Query("wportal", block({3: 1})),
        ],
    )


def shape_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.ar.star",
        "CM-AR-6",
        "a star: area 1 joined to areas 2, 3 and 4 by portals 0, 1 and 2; each opened in turn joins its area to the "
        "centre, and the leaves are joined through it",
        w.areas(5, w.both([(0, 1, 2), (1, 1, 3), (2, 1, 4)])),
        [
            portal(0),
            conn(1, 2, want=True),
            conn(2, 3, want=False),
            portal(1),
            conn(2, 3, want=True),
            conn(2, 4, want=False),
            portal(2),
            conn(3, 4, want=True),
        ],
    )
    yield ctrace(
        "cm.ar.cycle",
        "CM-AR-6",
        "a cycle of areas 1, 2, 3 with all three portals open: the flood reaches an area it has been to and goes on "
        "(it is the same flood), so no error",
        w.areas(4, w.both([(0, 1, 2), (1, 2, 3), (2, 3, 1)])),
        [
            portal(0),
            portal(1),
            portal(2),
            conn(1, 3, want=True),
            conn(2, 3, want=True),
            portal(1, 0),
            conn(2, 3, want=True),
        ],
    )
    yield ctrace(
        "cm.ar.self_portal",
        "CM-AR-6",
        "a portal that leads to its own area: open, nothing changes",
        w.areas(3, {1: [(0, 1)]}),
        [portal(0), conn(1, 1, want=True), conn(1, 2, want=False)],
    )
    yield ctrace(
        "cm.ar.shared_number",
        "CM-AR-6",
        "one portal number in the records of two pairs of areas: opening it joins both pairs",
        w.areas(5, {1: [(0, 2)], 2: [(0, 1)], 3: [(0, 4)], 4: [(0, 3)]}),
        [conn(1, 2, want=False), conn(3, 4, want=False), portal(0), conn(1, 2, want=True), conn(3, 4, want=True)],
    )
    yield ctrace(
        "cm.ar.one_way_up",
        "CM-AR-7",
        "a portal that is listed only in area 1's records, leading to area 2 (higher): the flood from 1 reaches 2 and "
        "the areas are joined, no error",
        w.areas(3, {1: [(0, 2)]}),
        [portal(0), conn(1, 2, want=True)],
    )
    yield ctrace(
        "cm.ar.one_way_down",
        "CM-AR-7",
        "a portal listed only in area 2's records, leading to area 1 (lower, flooded first): opening it is refused "
        "with a reflooded error, the portal stays open, and the areas are as the partial flood left them (not joined)",
        w.areas(3, {2: [(0, 1)]}),
        [
            drops("portal 0 1", "FloodArea_r: reflooded"),
            conn(1, 2, want=False),
            Query("wportal", block({0: 1})),
            drops("portal 0 1", "FloodArea_r: reflooded"),
            portal(0, 0),
            conn(1, 2, want=False),
            Query("wportal", block({})),
        ],
    )
    yield ctrace(
        "cm.ar.number_high",
        "CM-AR-8",
        "area portal records numbered 5 with only 2 records: opening 5 is refused, but a portal state read from a file "
        "that has it open floods it",
        w.areas(3, {1: [(5, 2)], 2: [(5, 1)]}),
        [
            drops("portal 5 1", "areaportal > numareaportals"),
            conn(1, 2, want=False),
            done("rportal 5:1"),
            conn(1, 2, want=True),
            Query("wportal", block({5: 1})),
        ],
    )


def bit_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.ab.area_zero",
        "CM-AB-1",
        "the bit row of area 0 has every area's bit, joined or not: 4 areas, one byte; 9 areas, two; 256 areas, 32",
        chain(),
        [bits(0, 1, "0f"), portal(0), bits(0, 1, "0f")],
    )
    yield ctrace(
        "cm.ab.area_zero_nine",
        "CM-AB-1",
        "area 0's row of a map of 9 areas",
        w.areas(9),
        [bits(0, 2, "ff01")],
    )
    yield ctrace(
        "cm.ab.area_zero_256",
        "CM-AB-1",
        "area 0's row of a map of 256 areas: 32 bytes, all set",
        w.areas(256),
        [bits(0, 32, "ff" * 32)],
    )
    yield ctrace(
        "cm.ab.flood",
        "CM-AB-2",
        "the row of area k has the bits of the areas in its flood: with portal 0 open, area 1's has 1 and 2; area 3's "
        "has 3; area 0's bit is in area 0's row only",
        chain(),
        [portal(0), bits(1, 1, "06"), bits(2, 1, "06"), bits(3, 1, "08"), portal(1), bits(3, 1, "0e")],
    )
    for count, size in ((1, 1), (8, 1), (9, 2), (256, 32)):
        full = "ff" * size if count in (8, 256) else ("01" if count == 1 else "ff01")
        yield ctrace(
            f"cm.ab.count_{count}",
            "CM-AB-3",
            f"{count} areas: the row is {size} byte(s) long and nothing after it is written",
            w.areas(count),
            [bits(0, size, full)],
        )
    yield ctrace(
        "cm.ab.no_areas",
        "CM-AB-4",
        "with map_noareas set every byte of the row is 255, the bits past the last area too",
        w.areas(9),
        [done("cvar map_noareas 1"), bits(0, 2, "ffff"), bits(1, 2, "ffff")],
    )


def file_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.ps.toggles",
        "CM-PS-2",
        "the portal state after toggles: the words of the opened portals (a value of 2 as 2), the closed ones zero",
        chain(),
        [portal(0), portal(1, 2), Query("wportal", block({0: 1, 1: 2})), portal(0, 0), Query("wportal", block({1: 2}))],
    )
    yield ctrace(
        "cm.ps.read",
        "CM-PS-3",
        "a portal state block read from a file: the areas are flooded from it, and written back it is the same words",
        chain(),
        [
            done("rportal 0:1,1:1"),
            conn(1, 3, want=True),
            Query("wportal", block({0: 1, 1: 1})),
            done("rportal -"),
            conn(1, 3, want=False),
            Query("wportal", block({})),
        ],
    )


def count_cases() -> Iterator[Case]:
    for count in (9, 256):
        yield ctrace(
            f"cm.ar.areas_{count}",
            "CM-AR-9",
            f"a map of {count} areas, none joined: each is connected to itself and, area 0 apart, to no other",
            w.areas(count),
            [conn(count - 1, count - 1, want=True), conn(1, count - 1, want=False), conn(0, count - 1, want=False)],
        )


def row_rooms(rooms: int) -> bsp.Bsp:
    """many_areas (tests/replay/gen/bsp.py): rooms in a row, room k in area k + 1; portal p joins areas p and p + 1, and
    each area lists the portal to the area before it, then the one to the area after it"""
    return bsp.parse(gen_bsp.many_areas(rooms))


def row_text(row: bytes) -> str:
    """a row as the answer writes it (cmquery.c): its bytes in hex up to 64, else its length, the start of its SHA-256
    and its first and last 16 bytes"""
    if len(row) <= 64:  # noqa: PLR2004 (the answer's own rule)
        return row.hex()
    return f"len{len(row)}:{hashlib.sha256(row).hexdigest()[:16]}:{row[:16].hex()}.{row[-16:].hex()}"


def area_row(count: int, flood: range) -> str:
    """the bit row of a map of count areas with the areas of flood set"""
    row = bytearray((count + 7) >> 3)
    for a in flood:
        row[a >> 3] |= 1 << (a & 7)
    return row_text(bytes(row))


def wide_cases() -> Iterator[Case]:
    rooms = 3000  # gen_areas: 3,001 areas, past 256 and past the 2,040 a frame's 255 bytes hold
    areas = rooms + 1
    size = (areas + 7) >> 3
    yield ctrace(
        "cm.ar.wide_rows",
        "CM-AB-2",
        f"{rooms} rooms in a row (gen_areas, QBSP), each its own area: with every portal open one flood holds them "
        "all; with portal 2,500 closed the row splits there, past 2,040 (the area bits of a frame of 255 bytes); "
        "connections across 256 and 2,040, and the rows of areas on each side",
        bsp.parse(gen_bsp.many_areas(rooms, qbsp=True)),
        [
            *(portal(p) for p in range(1, rooms)),
            conn(1, rooms, want=True),
            conn(256, 2041, want=True),
            bits(1, size, area_row(areas, range(1, areas))),
            portal(2500, 0),
            conn(1, 2500, want=True),
            conn(2500, 2501, want=False),
            conn(257, 2041, want=True),
            conn(2041, 3000, want=False),
            conn(2600, 3000, want=True),
            bits(2041, size, area_row(areas, range(1, 2501))),
            bits(2600, size, area_row(areas, range(2501, areas))),
            bits(0, size, area_row(areas, range(areas))),
        ],
    )


def own_portals(count: int, last: int) -> bsp.Bsp:
    """two areas, area 1 listing count area portal records that lead back to it, numbered from 0, the last one last"""
    numbers = [*range(count - 1), last]
    return w.areas(2, {1: [(n, 1) for n in numbers]})


def state_cases() -> Iterator[Case]:
    yield ctrace(
        "cm.ps.records_1024",
        "CM-PS-3",
        "a map of 1,024 area portal records: the portal state is the 1,024 words of every map, the last portal in "
        "the last word",
        own_portals(1024, 1023),
        [
            portal(1023),
            Query("wportal", block({1023: 1})),
            done("rportal 1023:2"),
            Query("wportal", block({1023: 2})),
        ],
    )
    long_block = block({1024: 1}, 1025)
    yield ctrace(
        "cm.ps.records_1025",
        "CM-PS-3",
        "a map of 1,025 area portal records: the portal state holds a word for each, the one past 1,024 too, and is "
        "read back as long",
        own_portals(1025, 1024),
        [
            portal(1024),
            Query("wportal", long_block),
            done("rportal - words=1025"),
            Query("wportal", block({}, 1025)),
            done("rportal 1024:1 words=1025"),
            Query("wportal", long_block),
        ],
    )
    for count, number in ((1025, 1025), (2, 1024)):
        msg = f"Map area portal {count - 1} has a bad number"
        yield ctrace(
            f"cm.ar.portal_number_{count}_{number}",
            "CM-AR-5",
            f"a map of {count} area portal records, the last numbered {number}: refused, a portal's number must be "
            "below the portal states kept (1,024, or the count of records where it is more)",
            own_portals(count, number),
            [Query("load . cl=0 flush=1", {"drop": "1", "msg": msg})],
            load=False,
        )
    yield ctrace(
        "cm.ar.portal_number_2_1023",
        "CM-AR-5",
        "a map of 2 area portal records, the last numbered 1,023: the last of the 1,024 portal states, taken",
        own_portals(2, 1023),
        [portal(1), Query("wportal", block({1: 1}))],
    )


def long_cases() -> Iterator[Case]:
    rooms = 255  # 256 areas
    every = range(1, rooms)
    yield ctrace(
        "cm.ar.long_flood",
        "CM-AR-1",
        f"{rooms} rooms in a row, each its own area, joined by doors with area portals: with every portal open one "
        "flood goes from the first room to the last; closing the middle one splits the row there, opening it again "
        "joins it",
        row_rooms(rooms),
        [
            *(portal(p) for p in every),
            conn(1, rooms, want=True),
            bits(1, 32, "fe" + "ff" * 31),
            bits(rooms, 32, "fe" + "ff" * 31),
            portal(128, 0),
            conn(1, 128, want=True),
            conn(1, 129, want=False),
            conn(129, rooms, want=True),
            bits(129, 32, "00" * 16 + "fe" + "ff" * 15),
            portal(128),
            conn(1, rooms, want=True),
        ],
    )


def cases() -> Iterator[Case]:
    yield from flood_cases()
    yield from shape_cases()
    yield from bit_cases()
    yield from file_cases()
    yield from count_cases()
    yield from long_cases()
    yield from wide_cases()
    yield from state_cases()
