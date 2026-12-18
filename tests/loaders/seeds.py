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
# ruff: noqa: C901, PLR0912, E501
"""seeds.py: the case files as inputs for a fuzzer. Each file goes to the kp-tools harness that reads its kind, in the framing
that harness expects: the file itself, a byte that names the file it is loaded as, or a short length of an original model (0:
none) before the file. Only files the cases already hold are written (see tests/README.md, "The loader tests")."""

import hashlib
import struct
from pathlib import Path

from loaders.tags import kind_of

MAX_SEED = 1024 * 1024  # a harness reads no more than this

NO_ORIGINAL = struct.pack("<H", 0)  # [short n][n bytes: the original]: n = 0, no original model
RIMAGE_BYTE = {"pcx": 0, "tga": 1, "wal": 2}  # the name the image harness loads the file under
# the kpframes harness: [frame count / 4][flags: 1 names present, 2 files for `use`], then the text, a zero byte, the used files
KPFRAMES_HEAD = bytes([12, 3])
RMODEL_BYTE = {"md2": 0, "mdx": 1, "sp2": 2}  # the same for the model harness

TARGETS = (
    "wav", "ogg", "image", "rimage", "cmap", "rmap", "rmodel", "mdx", "md3", "gltf", "props", "frames", "kpframes", "sndset", "casing",
)  # fmt: skip


def seeds_of(rel: str, data: bytes) -> list[tuple[str, bytes]]:
    """(target, input) for every harness that reads the file whose game name is rel"""
    kind = kind_of(rel)
    out: list[tuple[str, bytes]] = []
    if kind == "wav":
        out.append(("wav", data))
    elif kind == "ogg":
        out.append(("ogg", data))
    elif kind in ("png", "jpg"):
        out.append(("image", data))
    elif kind in RIMAGE_BYTE:
        out.append(("rimage", bytes([RIMAGE_BYTE[kind]]) + data))
    elif kind == "bsp":
        out += [("cmap", data), ("rmap", data)]
    elif kind in RMODEL_BYTE:
        out.append(("rmodel", bytes([RMODEL_BYTE[kind]]) + data))
        if kind != "sp2":
            out.append(("mdx", data))
    elif kind == "md3":
        out.append(("md3", NO_ORIGINAL + data))
    elif kind == "glb":
        out.append(("gltf", NO_ORIGINAL + data))
    elif kind == "props":
        if rel.lower().startswith("sound/"):
            out.append(("sndset", data))
        else:
            out.append(("props", NO_ORIGINAL + data))
    elif kind == "frames":
        out.append(("frames", NO_ORIGINAL + data))
        out.append(("kpframes", KPFRAMES_HEAD + data + b"\0"))
    elif kind == "eject":
        out.append(("casing", data))
    return [(target, blob) for target, blob in out if len(blob) <= MAX_SEED]


def write_seeds(files: dict[str, bytes], out: Path) -> dict[str, int]:
    """OUT/TARGET/<first 16 hex digits of the SHA-1> for each distinct input; returns how many each target got"""
    count = dict.fromkeys(TARGETS, 0)
    for rel in sorted(files):
        for target, blob in seeds_of(rel, files[rel]):
            path = out / target / hashlib.sha1(blob).hexdigest()[:16]  # noqa: S324 (a file name, not a check)
            if not path.exists():
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(blob)
                count[target] += 1
    return count
