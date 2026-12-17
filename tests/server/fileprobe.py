#!/usr/bin/env python3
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
"""fileprobe.py: the conformance probe of the file service extension on the real search path.

It copies the generated game folder, adds a pak file (pak9.pak) and the folder kp_probe to its main game directory (the
files tests/game/gamelib.c's FileProbe expects, among them sparse loose files of 64 MiB, of 64 MiB and a byte and of
4 GiB and 5 bytes) and plays the scenario join_leave against the stub game library with KP_EXTPROBE=file. The library's
Init runs the checks and ends the scenario with an error if one fails; kphost fails if a buffer the library left
outstanding is still there when the game ends."""

import argparse
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

MAX = 64 * 1024 * 1024


def pak_file(entries: dict[str, bytes]) -> bytes:
    """a pak file: the header, the files and the directory (dpackfile_t: a 56-byte name, the position and the length)"""
    body = b""
    directory = b""
    for name, data in entries.items():
        directory += struct.pack("<56sii", name.encode(), 12 + len(body), len(data))
        body += data
    return struct.pack("<4sii", b"PACK", 12 + len(body), len(directory)) + body + directory


def sparse(path: Path, size: int, last: bytes) -> None:
    """a file of size bytes that is zeros but for its last byte"""
    with path.open("wb") as f:
        f.seek(size - 1)
        f.write(last)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--svplay", required=True)
    ap.add_argument("--kphost", required=True)
    ap.add_argument("--kpgame", required=True)
    ap.add_argument("--game", required=True, help="the generated game folder")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    game = out / "game"
    shutil.copytree(a.game, game)
    probe = game / "main" / "kp_probe"
    probe.mkdir(parents=True)
    (game / "main" / "pak9.pak").write_bytes(
        pak_file({"kp_probe/in_pak.txt": b"in the pak\n", "kp_probe/dup.txt": b"pak"})
    )
    (probe / "loose.txt").write_bytes(b"loose\n")
    (probe / "dup.txt").write_bytes(b"loose")
    (probe / "empty.txt").write_bytes(b"")
    sparse(probe / "max.bin", MAX, b"m")
    sparse(probe / "big.bin", MAX + 1, b"b")
    sparse(probe / "huge.bin", 4 * 1024**3 + 5, b"h")  # a length that wraps in 32 bits to 5

    cmd = [
        sys.executable, "-B", a.svplay, "scenarios", "--kphost", a.kphost, "--game", str(game),
        "--out", str(out / "run"), "--only", "join_leave", "--game-library", a.kpgame,
    ]  # fmt: skip
    p = subprocess.run(cmd, env={**os.environ, "KP_EXTPROBE": "file"}, capture_output=True, text=True, check=False)  # noqa: S603
    sys.stdout.write(p.stdout + p.stderr)
    return p.returncode


if __name__ == "__main__":
    sys.exit(main())
