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
"""svfiles.py: the files of the server scenarios about a level's files (svscenes.py, kpnp_files_*): a model with files
of the renderer's other formats and their sidecars beside it (which a server never offers beside an original), a model
that is only a glb with its sidecars, sounds with a space and with a 64-byte path, an empty file and a large one,
written into the play's home folder (the server's writable game folder), so that the server lists them as loose files
of its own. Each is a name, its bytes and what the manifest says of it."""

import hashlib
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "replay"))
from gen import formats

RATE = 25000  # a client's default rate, in bytes a second
MAP = "gen_rooms_q"  # the level of the QBSP layout the file scenarios play
MODEL = "models/kpf/rock"
SOLO = "models/kpf/solo"  # a model that is only a glb, with its .frames and .eject: no original
SOUND_SPACE = "sound/kpf/two words.wav"
SOUND_LONG = "sound/kpf/" + "w" * 50 + ".wav"  # 64 bytes, which a manifest leaves out
SOUND_EMPTY = "sound/kpf/empty.wav"
SOUND_TICK = "sound/kpf/tick.wav"
SOUND_BIG = "sound/kpf/big.wav"
BIG = 12 * RATE  # twelve seconds of the connection
PLAYER = "players/kpf/tris.mdx"
P32 = "models/kpf/p32"  # what a protocol 32 client downloads: small files the server only sends


def sound_name(path: str) -> str:
    """a sound's configuration string, from its file"""
    return path.removeprefix("sound/")


def _model() -> dict[str, bytes]:
    four = [[(0, 0, 2 * f)] for f in range(4)]
    orig = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 24))], four)
    skin = formats.tga(8, 8, formats.checker(8, 8, (200, 60, 60), (240, 220, 220), cell=2))
    png = formats.png(8, 8, formats.checker(8, 8, (60, 200, 60), (240, 240, 240), cell=2))
    return {
        f"{MODEL}.mdx": formats.mdx(orig, [f"{MODEL}.tga"]),
        f"{MODEL}.tga": skin,
        f"{MODEL}.glb": formats.glb_box((-14, -14, 0), (14, 14, 28), png),
        f"{MODEL}.md3": formats.md3(orig, f"{MODEL}.tga"),
        f"{MODEL}.frames": b"# generated\nrange 0 4 md3 0 0.3\n",
        f"{MODEL}.eject": b"# generated\neject 0 0 0\n",
        PLAYER: formats.mdx(orig, [f"{MODEL}.tga"]),
        f"{SOLO}.glb": formats.glb_box((-10, -10, 0), (10, 10, 20), png),
        f"{SOLO}.frames": b"# generated, a model of its own\nrange 0 1 glb 0 0.1\n",
        f"{SOLO}.eject": b"# generated, a model of its own\neject 0 0 4\n",
    }


def _sounds() -> dict[str, bytes]:
    return {
        SOUND_TICK: b"RIFF tick",
        SOUND_SPACE: b"RIFF a name with a space",
        SOUND_LONG: b"RIFF a path of 64 bytes",
        SOUND_EMPTY: b"",
        SOUND_BIG: bytes((i * 7 + i // 251) & 255 for i in range(BIG)),
    }


def _p32() -> dict[str, bytes]:
    """a file's first bytes are a marker no other file has, in one datagram's block of the download (under 1,024
    bytes): a scenario finds it in the datagrams the server sent"""
    out: dict[str, bytes] = {}
    for stem in ("p32", "p32b"):
        for ext in ("glb", "md3", "frames", "eject"):
            out[f"models/kpf/{stem}.{ext}"] = f"MARK-{stem}-{ext} generated".encode()
    return out


def content() -> dict[str, bytes]:
    """every file, by its path under the game folder"""
    return {**_model(), **_sounds(), **_p32()}


def entry(path: str) -> str:
    """what the server's log says of a listed file but its flags: path, length and the first 8 hex digits of its hash"""
    data = content()[path]
    return f"path={path} len={len(data)} hash={hashlib.sha256(data).hexdigest()[:8]}"


def marker(stem: str, ext: str) -> str:
    return f"MARK-{stem}-{ext}"
