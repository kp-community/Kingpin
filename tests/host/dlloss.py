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
"""dlloss.py: a map download that loses the datagram with its last chunk (kingpin.exe on Windows, the null renderer, the
retail game). tests/README.md, "The download test".

A listen server runs a deathmatch on a map the client does not have: a copy, under another name, of the retail map
kpdm1 (taken out of the retail pak, which is a pak: the server sends a map only from a folder, and the copy's name is
one the client's paks do not hold). The client connects through udprelay.py, which drops the datagram that carries the
last chunk of the file, once. The client asks for the chunk again (nextdl2 N, after the scheduler's timeout), and the
server must still have the file to send it: the client then holds the whole file, byte for byte. A server that frees
the file when the last chunk has gone out leaves the client waiting for ever (the file stays at the chunks before, as
a .tm2 file). Both engines run on 127.0.0.1 in new folders; nothing is changed in the game folder.
"""

import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import udprelay

SKIP = 77  # ctest's skip code: no retail data
MAP = "maps/kpdm1.bsp"
COPY = "dltest"  # the map's name on the server
SERVER_PORT, RELAY_PORT = 27940, 27941
WAIT = (
    'alias w5 "wait;wait;wait;wait;wait"\n'
    'alias w20 "w5;w5;w5;w5"\n'
    'alias w100 "w20;w20;w20;w20;w20"\n'
    'alias w1000 "w100;w100;w100;w100;w100;w100;w100;w100;w100;w100"\n'
)
ENGINE = (
    "ip 127.0.0.1",
    "in_script 1",
)  # on the command line: the rest of a session's settings are in its script (the engine takes few words there)
SETTINGS = ("s_initsound 0", "cd_nocd 1", "logfile 2", "cl_maxfps 60", "r_maxfps 60", "con_loglevel warn")


def read_from_pak(pak: Path, name: str) -> bytes | None:
    """a file of a pak (PACK: 12 byte header, entries of 56 name bytes, offset and length)"""
    data = pak.read_bytes()
    magic, ofs, length = struct.unpack_from("<4sii", data)
    if magic != b"PACK":
        return None
    for i in range(length // 64):
        raw, pos, size = struct.unpack_from("<56sii", data, ofs + i * 64)
        if raw.split(b"\0")[0].decode("latin-1") == name:
            return data[pos : pos + size]
    return None


def start(a: argparse.Namespace, root: Path, script: str, extra: tuple[str, ...]) -> subprocess.Popen[bytes]:
    """an engine process in a new folder with the retail game folder as its cddir"""
    (root / "main").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(a.kingpin, root / "kingpin.exe")
    shutil.copyfile(a.renderer, root / "ref_gl.dll")
    shutil.copyfile(Path(a.kingpin).with_name("SDL3.dll"), root / "SDL3.dll")
    (root / "main" / "t.cfg").write_text("".join(f"set {s}\n" for s in (*SETTINGS, *extra)) + script)
    args = [str(root / "kingpin.exe"), "+set", "cddir", str(Path(a.game).resolve())]
    for s in ENGINE:
        args += ["+set", *s.split()]
    log = (root / "stdout.txt").open("w")
    return subprocess.Popen([*args, "+exec", "t.cfg"], cwd=root, stdout=log, stderr=subprocess.STDOUT)  # noqa: S603


def stop(p: subprocess.Popen[bytes]) -> None:
    p.terminate()
    try:
        p.wait(20)
    except subprocess.TimeoutExpired:
        p.kill()


def check(a: argparse.Namespace) -> int:
    pak = Path(a.game) / "main" / "Pak0.pak"
    data = read_from_pak(pak, MAP) if pak.is_file() else None
    if data is None:
        print(f"no {MAP} in {pak}: skipped")
        return SKIP
    sha = hashlib.sha256(data).hexdigest()
    relay = udprelay.Relay(RELAY_PORT, SERVER_PORT)
    relay.drop_final_chunk = len(data)
    relay.start()
    procs: list[subprocess.Popen[bytes]] = []
    with tempfile.TemporaryDirectory(prefix="kpdl-", ignore_cleanup_errors=True) as base:
        sroot, croot = Path(base) / "server", Path(base) / "client"
        (sroot / "main" / "maps").mkdir(parents=True)
        (sroot / "main" / "maps" / f"{COPY}.bsp").write_bytes(data)
        got = croot / "main" / "maps" / f"{COPY}.bsp"
        partial = croot / "main" / "maps" / f"{COPY}.tm2"
        try:
            server = (
                "maxclients 4",
                "deathmatch 1",
                "allow_download 1",
                "allow_download_maps 1",
                f"port {SERVER_PORT}",
            )
            procs.append(start(a, sroot, WAIT + f"map {COPY}\n" + "w1000\n" * 600, server))
            time.sleep(8)  # the map loads
            procs.append(start(a, croot, f"connect 127.0.0.1:{RELAY_PORT}\n", ("deathmatch 0",)))
            deadline = time.monotonic() + a.seconds
            while time.monotonic() < deadline and not got.is_file():
                time.sleep(1)
        finally:
            for p in reversed(procs):
                stop(p)
            relay.stop()
        if not got.is_file():
            size = partial.stat().st_size if partial.is_file() else 0
            print(f"FAIL: the map was not downloaded in {a.seconds} s: its last chunk went out once and was dropped,")
            print(f"{size} of {len(data)} bytes are on disk")
            return 1
        if hashlib.sha256(got.read_bytes()).hexdigest() != sha:
            print("FAIL: the downloaded map is not the server's")
            return 1
    if relay.final_chunk_dropped != 1:
        print(f"FAIL: the relay dropped the last chunk {relay.final_chunk_dropped} times, not once")
        return 1
    print(f"ok: the map ({len(data)} bytes) arrived intact after its last chunk was dropped once")
    return 0


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--kingpin", required=True, help="the engine (kingpin.exe)")
    p.add_argument("--renderer", required=True, help="the null renderer (ref_null.dll)")
    p.add_argument("--game", required=True, help="the retail game folder")
    p.add_argument("--seconds", type=int, default=90, help="how long the download may take")
    return check(p.parse_args())


if __name__ == "__main__":
    sys.exit(main())
