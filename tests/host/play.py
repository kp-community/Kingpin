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
"""play.py: plays demos in the headless test host (kphost) and checks each one."""

import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ALL_SKIPPED = 77  # CTest's SKIP_RETURN_CODE
# the server messages a demo holds before its first frame (qcommon/qcommon.h): the ones read here, and the frame
SVC_LAYOUT, SVC_INVENTORY, SVC_HUD, SVC_NOP = 5, 6, 7, 8
SVC_PRINT, SVC_STUFFTEXT, SVC_SERVERDATA, SVC_CONFIGSTRING, SVC_CENTERPRINT = 12, 13, 14, 15, 17
SVC_SPAWNBASELINE, SVC_FRAME = 16, 22
MAX_ITEMS = 256
CS_MODELSKINS, MAX_MODELS = 928, 256  # game/q_shared.h
GENERATED_MAP = "gen_rooms"
RECORD_FROM, RECORD_TO = 100, 400  # the frames of the closed-loop session the generated demo holds


def run_host(kphost: str, game: str, args: list[str], log: Path) -> int:
    """runs kphost from the game folder (the engine's basedir)"""
    with log.open("w") as f:
        p = subprocess.run([kphost, *args], cwd=game, stdout=f, stderr=subprocess.STDOUT, check=False)  # noqa: S603
        return p.returncode


def home_with_demo(out: Path, demo: Path) -> Path:
    """a new home folder for one play, with the demo in its demos folder"""
    home = out / "home"
    shutil.rmtree(home, ignore_errors=True)
    demos = home / ".kingpin" / "main" / "demos"
    demos.mkdir(parents=True)
    shutil.copyfile(demo, demos / demo.name)
    return home


# ---- the demo's own configstrings ----


def read_string(msg: bytes, pos: int) -> tuple[bytes, int]:
    end = msg.index(b"\0", pos)
    return msg[pos:end], end + 1


class DemoReader:
    """the configstrings of a demo's messages up to its first frame"""

    def __init__(self) -> None:
        self.found: dict[int, bytes] = {}
        self.loaded = False  # past the baselines: the client has loaded the map

    def message(self, msg: bytes) -> bool:
        """reads one message; true at the first frame. A message the reader cannot follow to its end (a baseline, a
        sound, a temporary entity) is left at that point."""
        i = 0
        while i < len(msg):
            cmd = msg[i]
            i += 1
            if cmd == SVC_FRAME:
                return True
            if cmd == SVC_SPAWNBASELINE:
                self.loaded = True
                break
            i = self.command(cmd, msg, i)
            if i < 0:
                break
        return False

    def command(self, cmd: int, msg: bytes, i: int) -> int:
        """reads one command at i; returns where the next one starts, -1 for a command it does not read"""
        if cmd == SVC_CONFIGSTRING:
            (index,) = struct.unpack_from("<h", msg, i)
            self.found[index], i = read_string(msg, i + 2)
            if self.loaded and CS_MODELSKINS <= index < CS_MODELSKINS + MAX_MODELS:
                i += 1  # Kingpin: a skin list sent once the client has loaded the map is followed by a name's length
        elif cmd == SVC_SERVERDATA:
            _, i = read_string(msg, i + 9)  # protocol, server count, attract loop; the game folder
            _, i = read_string(msg, i + 2)  # the player number; the level's name
        elif cmd in (SVC_STUFFTEXT, SVC_CENTERPRINT, SVC_LAYOUT):
            _, i = read_string(msg, i)
        elif cmd == SVC_PRINT:
            _, i = read_string(msg, i + 1)
        elif cmd == SVC_INVENTORY:
            i += 2 * MAX_ITEMS
        elif cmd not in (SVC_NOP, SVC_HUD):
            return -1
        return i


def demo_configstrings(demo: Path) -> dict[int, bytes]:
    """the configstrings a demo sets before its first frame (the client's once it is active)"""
    data = demo.read_bytes()
    reader = DemoReader()
    pos = 0
    while pos + 4 <= len(data):
        (size,) = struct.unpack_from("<i", data, pos)
        if size < 0 or reader.message(data[pos + 4 : pos + 4 + size]):
            break
        pos += 4 + size
    return reader.found


def quoted(s: bytes) -> str:
    """the string as the host writes it (tests/host/client.c)"""
    out = []
    for c in s:
        if c in b'"\\':
            out.append("\\" + chr(c))
        elif c < 0x20 or c > 0x7E:  # noqa: PLR2004
            out.append(f"\\x{c:02x}")
        else:
            out.append(chr(c))
    return '"' + "".join(out) + '"'


def configstring_lines(found: dict[int, bytes]) -> list[str]:
    return [f"cs {i} {quoted(s)}" for i, s in sorted(found.items()) if s]


# ---- checking a demo ----


def check_demo(kphost: str, game: str, demo: Path, out: Path) -> bool:
    """plays the demo twice, each time in a new home folder: it must play to its end both times with the same digest,
    and the client's configstrings once it is active must be those the demo starts with"""
    plays = []
    for n in (1, 2):
        play = out / f"play{n}"
        play.mkdir(parents=True, exist_ok=True)
        home = home_with_demo(play, demo)
        args = ["--home", str(home.resolve()), "--demo", demo.name, "--digest", str((play / "digest.txt").resolve())]
        args += ["--configstrings", str((play / "configstrings.txt").resolve())]
        code = run_host(kphost, game, args, play / "console.log")
        if code:
            print(f"{demo.name}: FAIL: play {n} ended with {code} (see {play / 'console.log'})")
            return False
        plays.append(play)

    digest = [(p / "digest.txt").read_text() for p in plays]
    if digest[0] != digest[1]:
        print(f"{demo.name}: FAIL: the two plays give different digests ({plays[0]}, {plays[1]})")
        return False
    held = (plays[0] / "configstrings.txt").read_text().splitlines()
    expected = configstring_lines(demo_configstrings(demo))
    if held != expected:
        missing = sorted(set(expected) - set(held))
        extra = sorted(set(held) - set(expected))
        print(f"{demo.name}: FAIL: the client's configstrings differ: {len(missing)} missing, {len(extra)} other")
        for line in missing[:10]:
            print(f"  demo:   {line}")
        for line in extra[:10]:
            print(f"  client: {line}")
        return False
    frames = len(digest[0].splitlines()) - 1
    print(
        f"{demo.name}: ok: played to its end twice, {frames} frames, same digest, the demo's {len(held)} configstrings"
    )
    return True


def cmd_generated(a: argparse.Namespace) -> int:
    """records a demo in a closed-loop session on the generated content (the stub game's server, the client connected
    through the packet queue), then checks it"""
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    rec = out / "record"
    rec.mkdir(parents=True)
    args = ["--home", str((rec / "home").resolve()), "--at", str(RECORD_FROM), "record generated"]
    args += ["--at", str(RECORD_TO), "stop", "--at", str(RECORD_TO + 1), "quit", "+map", GENERATED_MAP]
    code = run_host(a.kphost, a.game, args, rec / "console.log")
    demo = rec / "home" / ".kingpin" / "main" / "demos" / "generated.dm2"
    if code or not demo.is_file():
        print(f"recording: FAIL: kphost ended with {code}, demo {'written' if demo.is_file() else 'missing'}")
        return 1
    return 0 if check_demo(a.kphost, a.game, demo, out / "play") else 1


def cmd_demos(a: argparse.Namespace) -> int:
    """checks every demo of a folder on a game folder; skipped without either"""
    if not a.game or not a.demos:
        print("skipped: no game folder (KP_GAME_DIR) or no demo folder (KP_DEMO_DIR)")
        return ALL_SKIPPED
    demos = sorted(Path(a.demos).glob("*.dm2"))
    if not demos:
        print(f"skipped: no .dm2 files in {a.demos}")
        return ALL_SKIPPED
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    failed = [d.name for d in demos if not check_demo(a.kphost, a.game, d, out / d.stem)]
    print(
        f"{len(demos) - len(failed)} of {len(demos)} demos passed" + (f"; failed: {' '.join(failed)}" if failed else "")
    )
    return 1 if failed else 0


def cmd_configstrings(a: argparse.Namespace) -> int:
    for line in configstring_lines(demo_configstrings(Path(a.demo))):
        print(line)
    return 0


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    g = sub.add_parser("generated", help="record a demo on the generated content and check it")
    d = sub.add_parser("demos", help="check every demo of a folder")
    for s in (g, d):
        s.add_argument("--kphost", required=True)
        s.add_argument("--game", required=s is g, default="", help="the game folder (with main/)")
        s.add_argument("--out", required=True, help="where the plays' files go")
    d.add_argument("--demos", default="", help="a folder of .dm2 files")
    g.set_defaults(run=cmd_generated)
    d.set_defaults(run=cmd_demos)
    c = sub.add_parser("configstrings", help="print the configstrings a demo starts with")
    c.add_argument("demo")
    c.set_defaults(run=cmd_configstrings)
    a = p.parse_args()
    code: int = a.run(a)
    return code


if __name__ == "__main__":
    sys.exit(main())
