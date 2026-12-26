# Copyright (C) 2026 The Community Kingpin contributors  # noqa: INP001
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
"""modfile.py: the movement modules' bytes, read from the headers build.py writes, for the tests written in Python."""

import hashlib
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
HEADER = HERE / "move_wasm.h"
VEHICLE_HEADER = HERE / "vehicle" / "vehicle_wasm.h"


def header_bytes(header: Path, prefix: str) -> bytes:
    """The module of a header build.py wrote (its names start with prefix), checked against the length and SHA-256
    the header names."""
    text = header.read_text(encoding="utf-8")
    length = re.search(rf"#define {prefix}_LENGTH (\d+)", text)
    digest = re.search(rf'#define {prefix}_SHA256 "([0-9a-f]{{64}})"', text)
    array = f"{prefix.lower()}["
    if not length or not digest or array not in text:
        msg = f"{header}: no length, SHA-256 or array"
        raise ValueError(msg)
    data = bytes(int(h, 16) for h in re.findall(r"0x([0-9a-f]{2})", text[text.index(array) :]))
    if len(data) != int(length.group(1)) or hashlib.sha256(data).hexdigest() != digest.group(1):
        msg = f"{header}: the bytes do not match the length and SHA-256 the header names"
        raise ValueError(msg)
    return data


def module_bytes() -> bytes:
    """The test module of move_wasm.h, checked against its length and SHA-256."""
    return header_bytes(HEADER, "MOVE_WASM")


def vehicle_bytes() -> bytes:
    """The example vehicle module of vehicle/vehicle_wasm.h, checked against its length and SHA-256."""
    return header_bytes(VEHICLE_HEADER, "VEHICLE_WASM")


def write_module(path: Path) -> bytes:
    """Writes the module to path; returns its bytes."""
    data = module_bytes()
    path.write_bytes(data)
    return data


def sha256_hex(data: bytes | None = None) -> str:
    """The SHA-256 of data (by default the module) as hex."""
    return hashlib.sha256(module_bytes() if data is None else data).hexdigest()


# pmove.c's pm_stopspeed 100, pm_maxspeed 300, pm_duckspeed 100 and pm_accelerate 10, in the module's data, in order
CONSTANTS = bytes.fromhex("0000c842 00009643 0000c842 00002041")
VARIANT = bytes.fromhex("0000c842 00009643 0000c842 0000a040")  # pm_accelerate 5
QCOMMON = HERE.parents[1] / "qcommon"


def variant() -> bytes:
    """The module with pm_accelerate changed: a module that moves a player otherwise than Pmove. Its constants must be
    in it once."""
    data = module_bytes()
    if data.count(CONSTANTS) != 1:
        msg = f"the test module holds pmove.c's movement constants {data.count(CONSTANTS)} times, not once"
        raise ValueError(msg)
    return data.replace(CONSTANTS, VARIANT)


def defined(header: str, name: str) -> str:
    """The value of a #define of a header in qcommon/ (a string's without its quotes)."""
    found = re.search(rf"#define\s+{name}\s+(\S+)", (QCOMMON / header).read_text(encoding="utf-8"))
    if not found:
        msg = f"{QCOMMON / header}: no {name}"
        raise ValueError(msg)
    return found.group(1).strip('"')


def store_path(data: bytes) -> str:
    """The path a client stores a module under in its game folder (Movecode_StorePath)."""
    digits = 2 * int(defined("movecode.h", "MOVECODE_STORE_ID"))
    return f"kpmove/{hashlib.sha256(data).hexdigest()[:digits]}.wasm"


def max_file() -> int:
    """The longest module file, in bytes."""
    return int(defined("kpmovecode.h", "KPM_MAX_FILE"))


def extension() -> str:
    """The name of the movement modules' KPNP extension."""
    return defined("net_kpnp.h", "NETKPNP_EXT_MOVECODE")
