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
"""memsource.py: the spec of the test host's asset sources (tests/loaders/assets.c): the words that say what its
registration lays into the list of sources at each assembly. A spec is words joined by "|"; each word is a name and its
arguments joined by "~". The memory source holds the assets the mem, memfile and read words name; src inserts it, folder
and pack insert upstream's kinds of source, move reorders the list, lookup asks the engine for a file while the list is
being made."""

SERVER = "S"  # an asset a server could have sent (KP_ORIGIN_SERVER)
LOCAL = "L"  # the installation's and the player's own (KP_ORIGIN_LOCAL)

_SAFE = frozenset(b"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./-")


def esc(text: str | bytes) -> str:
    """a text as the spec has it: %XX for each byte that is not a letter, a digit or one of _ . / -"""
    data = text.encode() if isinstance(text, str) else text
    return "".join(chr(b) if b in _SAFE else f"%{b:02X}" for b in data)


def _flags(flags: tuple[str, ...]) -> str:
    return "~" + "+".join(flags) if flags else ""


def mem(name: str, origin: str, text: str | bytes, *flags: str) -> str:
    """the memory source has name, holding text, with the origin"""
    return f"mem~{name}~{origin}~{esc(text)}{_flags(flags)}"


def memfile(name: str, origin: str, file: str, *flags: str) -> str:
    """the memory source has name, holding the bytes of file (a path below the case's folder)"""
    return f"memfile~{name}~{origin}~{file}{_flags(flags)}"


def read(name: str, origin: str, source: str, *flags: str) -> str:
    """the memory source has name, made from the asset source that the sources after it have: its origin is the lesser
    of the origin given and the origin of what it read"""
    return f"read~{name}~{origin}~{source}{_flags(flags)}"


def src(index: int | str, prefix: str = "") -> str:
    """inserts the memory source at index (a number, "end" or "pak:NAME"), asked only for the names that begin with
    prefix (all names when it is empty)"""
    return f"src~{index}~{prefix}" if prefix else f"src~{index}"


def folder(index: int | str, path: str, origin: str) -> str:
    """inserts upstream's folder at path (below the case's folder) with the origin"""
    return f"folder~{index}~{path}~{origin}"


def pack(index: int | str, path: str, origin: str) -> str:
    """inserts upstream's pack file at path (below the case's folder) with the origin"""
    return f"pack~{index}~{path}~{origin}"


def raw_folder(index: int | str, path: str, origin: str) -> str:
    """inserts the folder with the path as written: relative to the engine's base folder, or absolute"""
    return f"rawfolder~{index}~{esc(path)}~{origin}"


def raw_pack(index: int | str, path: str, origin: str) -> str:
    """inserts the pack file with the path as written: relative to the engine's base folder, or absolute"""
    return f"rawpack~{index}~{esc(path)}~{origin}"


def home_pack(index: int | str, path: str, origin: str) -> str:
    """copies the file at path (below the case's folder) into the engine's home folder and inserts that pack by its
    absolute path: a short one, whatever the depth of the case's folder"""
    return f"homepack~{index}~{esc(path)}~{origin}"


def home_folder(index: int | str, name: str, origin: str, file: str, length: int) -> str:
    """makes a folder of exactly length characters below the engine's home folder, copies the file at path (below the
    case's folder) into it as name, and inserts that folder by its absolute path"""
    return f"homefolder~{index}~{esc(name)}~{origin}~{esc(file)}~{length}"


def base(path: str) -> str:
    """the engine's base folder is path below the case's folder until the case ends (give it first)"""
    return f"base~{path}"


def named(index: int | str, name: str) -> str:
    """the entry at index has this name in the list the registration sees"""
    return f"name~{index}~{name}"


def move(source: int | str, target: int | str) -> str:
    """moves the entry at source to target"""
    return f"move~{source}~{target}"


def join(index: int | str, with_: int | str) -> str:
    """puts the entry at index (a folder or pack the module inserted) in the group of the entry at with_"""
    return f"join~{index}~{with_}"


def lookup(name: str) -> str:
    """the registration asks FS_LoadFile for name while the list is made: it finds nothing"""
    return f"lookup~{name}"


def cvar(name: str, value: str) -> str:
    """sets the variable when the list is made"""
    return f"set~{name}~{value}"


def spec(*words: str) -> str:
    """the words as one spec"""
    return "|".join(words)
