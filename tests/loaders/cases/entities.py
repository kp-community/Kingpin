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
"""entities.py: the entity string of a map (table 2.4 of the design): the collision map keeps it and hands it to the
game as it is, up to its first zero byte: entity text the engine never reads, bytes it does not look at, the size."""

from collections.abc import Iterator

from loaders.cases import Case, Drop, Ok
from loaders.formats import bsp

WORLD = b'{\n"classname" "worldspawn"\n}\n'


def entity_map(text: bytes) -> bsp.Bsp:
    b = bsp.minimal()
    b.entities = text
    return b


def loads(name: str, part: str, doc: str, text: bytes) -> Case:
    """a map whose entity string is `text`, which the collision loader keeps (the length and hash of what the game
    gets, up to the first zero byte, are the values the case checks)"""
    b = entity_map(text)
    return Case(name, part, doc, b.build(), None, "accept", engine=Ok(), bsp=b)


def content_cases() -> Iterator[Case]:
    yield loads("ent.content.worldspawn_only", "ENT-01", "the world alone", WORLD + b"\0")
    things = b"".join(
        b'{\n"classname" "gen_thing_%d"\n"origin" "%d 0 0"\n"gen_key_%d" "a value"\n}\n' % (i, 16 * i, i)
        for i in range(40)
    )
    yield loads(
        "ent.content.invented_classnames",
        "ENT-01",
        "forty entities of invented classes and keys",
        WORLD + things + b"\0",
    )
    keys = (
        b'{\n"classname" "worldspawn"\n' + b"".join(b'"gen_world_key_%d" "%d"\n' % (i, i) for i in range(126)) + b"}\n"
    )
    yield loads("ent.content.many_world_keys", "ENT-01", "a world with 126 keys of its own", keys + b"\0")
    many = b"".join(b'{\n"classname" "gen_item_%d"\n}\n' % i for i in range(2048))
    yield loads("ent.content.many_entities", "ENT-01", "2048 entities", WORLD + many + b"\0")


def byte_cases() -> Iterator[Case]:
    yield loads(
        "ent.bytes.crlf",
        "ENT-02",
        "line ends of carriage return and line feed",
        WORLD.replace(b"\n", b"\r\n") + b"\0",
    )
    yield loads(
        "ent.bytes.high_bytes",
        "ENT-02",
        "bytes 0x80 to 0xFF in a value",
        b'{\n"classname" "worldspawn"\n"message" "' + bytes(range(0x80, 0x100)) + b'"\n}\n\0',
    )
    yield loads(
        "ent.bytes.control_bytes",
        "ENT-02",
        "control bytes 1 to 31 in a value",
        b'{"classname" "worldspawn" "x" "' + bytes(range(1, 32)) + b'"}\0',
    )
    yield loads("ent.bytes.unbalanced_open", "ENT-02", "a brace never closed", b'{\n"classname" "worldspawn"\n\0')
    yield loads("ent.bytes.unbalanced_close", "ENT-02", "a brace closed twice", WORLD + b"}\n\0")
    yield loads("ent.bytes.no_braces", "ENT-02", "text with no braces", b'"classname" "worldspawn"\n\0')
    yield loads(
        "ent.bytes.long_token",
        "ENT-02",
        "a value of 300 characters",
        b'{\n"classname" "worldspawn"\n"gen_long" "' + b"x" * 300 + b'"\n}\n\0',
    )
    yield loads(
        "ent.bytes.long_key",
        "ENT-02",
        "a key of 300 characters",
        b'{\n"classname" "worldspawn"\n"' + b"k" * 300 + b'" "1"\n}\n\0',
    )
    yield loads(
        "ent.bytes.embedded_zero",
        "ENT-02",
        "a zero byte inside the string: the game gets the text before it",
        WORLD + b'\0{\n"classname" "gen_hidden"\n}\n\0',
    )
    yield loads("ent.bytes.zero_first", "ENT-02", "a string whose first byte is zero", b"\0" + WORLD)
    yield loads("ent.bytes.no_terminator", "ENT-02", "text with no zero byte at its end", WORLD)


def size_cases() -> Iterator[Case]:
    limit = bsp.MAX_MAP_ENTSTRING
    fill = limit - len(WORLD)
    yield loads("ent.size.empty", "ENT-03", "an entity lump of no bytes", b"")
    yield loads("ent.size.one_zero_byte", "ENT-03", "an entity lump of one zero byte", b"\0")
    yield loads("ent.size.limit", "ENT-03", f"an entity lump of {limit} bytes, with no zero byte", WORLD + b" " * fill)
    yield loads(
        "ent.size.limit_minus_1", "ENT-03", "an entity lump of one byte under the limit", WORLD + b" " * (fill - 1)
    )
    yield loads(
        "ent.size.limit_ending_in_zero",
        "ENT-03",
        "an entity lump of the limit's size that ends with a zero byte",
        WORLD + b" " * (fill - 1) + b"\0",
    )
    b = entity_map(WORLD + b" " * (fill + 1))
    yield Case(
        "ent.size.over",
        "ENT-03",
        f"an entity lump of {limit + 1} bytes",
        b.build(),
        None,
        "drop",
        engine=Drop(r"Map has too large entity lump"),
        bsp=b,
    )


def cases() -> Iterator[Case]:
    yield from content_cases()
    yield from byte_cases()
    yield from size_cases()
