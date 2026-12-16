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
"""pak.py: the pak file (PACK) as qcommon/qfiles.h has it: a 12-byte header (ident, directory offset, directory length),
the files' bytes, and a directory of 64-byte entries (a 56-byte name, the file's position and length). A Pak container,
its builder and parser, and what a lookup through the search path must give for each name of a pak."""

import hashlib
import struct
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field

from construct import Bytes, Int32sl
from construct_typed import DataclassMixin, DataclassStruct, csfield

from loaders.formats.common import FormatError

IDENT = b"PACK"
HEADER_SIZE = 12
NAME_SIZE = 56  # the name field of a directory entry: a name of 55 characters and its end
ENTRY_SIZE = 64
MAX_FILES = 4096  # MAX_FILES_IN_PACK
INT_MAX, INT_MIN = 2**31 - 1, -(2**31)


@dataclass
class DirEntry(DataclassMixin):
    name: bytes = csfield(Bytes(NAME_SIZE))
    filepos: int = csfield(Int32sl)
    filelen: int = csfield(Int32sl)


dpackfile_t = DataclassStruct(DirEntry)


@dataclass
class Entry:
    """a file of the pak: its name (text, or the 56 bytes of the field when raw is given), its bytes, and the position
    and length the directory says when they are not the ones the builder gives it (pos, length)"""

    name: str
    data: bytes = b""
    raw: bytes | None = None
    pos: int | None = None
    length: int | None = None

    def field(self) -> bytes:
        """the 56 bytes of the name field"""
        return self.raw if self.raw is not None else self.name.encode().ljust(NAME_SIZE, b"\0")

    def stored(self) -> str:
        """the name as the loader keeps it: up to its end (a field with no zero in it loses its last byte)"""
        return self.field()[: NAME_SIZE - 1].split(b"\0")[0].decode("latin-1")


def content(name: str, size: int = 8) -> bytes:
    """the bytes a generated file of this name holds: its name, repeated and cut to the size"""
    return (name.encode() * (size // max(len(name), 1) + 1))[:size]


def sha8(data: bytes) -> str:
    """what the engine's loader reports of a file's bytes: the first 8 hex digits of its SHA-256"""
    return hashlib.sha256(data).hexdigest()[:8]


@dataclass
class Pak:
    """a pak: the entries and the header and directory as the file is to say them. header: values written over the
    derived ones (ident, dirofs, dirlen); gap: bytes between the last file and the directory; trailing: bytes after
    the directory; directory_first: the directory follows the header and the files follow it"""

    entries: list[Entry] = field(default_factory=list)
    ident: bytes = IDENT
    header: dict[str, int] = field(default_factory=dict)
    gap: bytes = b""
    trailing: bytes = b""
    directory_first: bool = False

    def offsets(self) -> list[int]:
        """where build() puts each entry's bytes"""
        pos = HEADER_SIZE + (len(self.entries) * ENTRY_SIZE if self.directory_first else 0)
        out = []
        for e in self.entries:
            out.append(pos)
            pos += len(e.data)
        return out

    def build(self, header: Mapping[str, int] | None = None) -> bytes:
        """the file: header, each entry's bytes one after the other, the directory (or the directory, then the
        bytes); header values given here and the container's are written over the derived ones"""
        body = b"".join(e.data for e in self.entries)
        directory = b"".join(
            bytes(
                dpackfile_t.build(
                    DirEntry(e.field(), pos if e.pos is None else e.pos, len(e.data) if e.length is None else e.length)
                )
            )
            for e, pos in zip(self.entries, self.offsets(), strict=True)
        )
        dirofs = HEADER_SIZE if self.directory_first else HEADER_SIZE + len(body) + len(self.gap)
        values = {"dirofs": dirofs, "dirlen": len(directory)} | self.header | dict(header or {})
        head = self.ident + struct.pack("<2i", values["dirofs"], values["dirlen"])
        if self.directory_first:
            return head + directory + body + self.gap + self.trailing
        return head + body + self.gap + directory + self.trailing

    def data_of(self, name: str, built: bytes) -> bytes:
        """the bytes a lookup of this name reads from the built file: where its directory entry says"""
        for e, pos in zip(self.entries, self.offsets(), strict=True):
            if e.stored().lower() == name.lower():
                start = pos if e.pos is None else e.pos
                return built[start : start + (len(e.data) if e.length is None else e.length)]
        msg = f"no entry {name}"
        raise KeyError(msg)

    def names(self) -> list[str]:
        """the names the loader keeps, in directory order"""
        return [e.stored() for e in self.entries]

    def found_entries(self) -> dict[str, Entry]:
        """the entry a lookup of each name finds, by the name in lower case: the first with that name"""
        found: dict[str, Entry] = {}
        for e in self.entries:
            found.setdefault(e.stored().lower(), e)
        return found

    def lookup(self, name: str) -> Entry | None:
        """the first entry a lookup of this name finds (names match without regard to case)"""
        return self.found_entries().get(name.lower())


def found(items: Sequence[tuple[str, bytes]]) -> str:
    """what the engine's loader reports for files it read: name=length:sha8 for each, comma-separated ('-' for none)"""
    return ",".join(f"{n}={len(d)}:{sha8(d)}" for n, d in items) or "-"


def parse(data: bytes) -> Pak:
    """a pak file read back into a container whose build() gives the file (the files one after the other from byte 12,
    the directory after them)"""
    if len(data) < HEADER_SIZE or data[:4] != IDENT:
        msg = "not a pak: no PACK header"
        raise FormatError(msg)
    dirofs, dirlen = struct.unpack_from("<2i", data, 4)
    if dirlen < 0 or dirlen % ENTRY_SIZE or dirofs < HEADER_SIZE or dirofs > len(data) - dirlen:
        msg = f"the directory ({dirlen} bytes at {dirofs}) is not inside a {len(data)}-byte file"
        raise FormatError(msg)
    entries = []
    pos = HEADER_SIZE
    for i in range(dirlen // ENTRY_SIZE):
        e = dpackfile_t.parse(data[dirofs + i * ENTRY_SIZE : dirofs + (i + 1) * ENTRY_SIZE])
        if e.filepos != pos or e.filelen < 0 or e.filepos + e.filelen > dirofs:
            msg = f"entry {i} ({e.filelen} bytes at {e.filepos}) is not the next file before the directory"
            raise FormatError(msg)
        entries.append(Entry("", data[pos : pos + e.filelen], raw=e.name))
        pos += e.filelen
    return Pak(entries, gap=data[pos:dirofs], trailing=data[dirofs + dirlen :])


def minimal(names: Sequence[str] = ("models/gen/x.md2",)) -> Pak:
    """the smallest pak the loader takes that holds files: an entry for each name, each holding its name"""
    return Pak([Entry(n, content(n)) for n in names])
