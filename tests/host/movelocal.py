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
"""movelocal.py: a movement module on a listen server, with no KPNP in it (tests/README.md, "The movement module
tests").

  movelocal.py --kphost EXE [--game DIR] --out DIR

The client scene player_walk (the player walks on the floor, the local client predicts each step) is played three times
in the headless test host, on the generated content:

  control   sv_movement empty: the client-state log's hashes are those of the scene's hash file (no module changes
            nothing);
  module    sv_movement names the test movement module (tests/movecode), written into the home folder: the server logs
            the module loaded (the move.module event with its SHA-256), the local client predicts with the server's
            module without a miss (pred_err stays zero) and the stub game's player is moved by the module as by Pmove
            (the same origins as the control's);
  damaged   the module with its first byte changed: the server logs that it refused the file and runs Pmove: the same
            walk as the control's.

The test module is the engine's own Pmove compiled to WebAssembly, so its walk is the control's. --kingpin and
--game-library are accepted, as the test's registration gives them, and not used: the session is the host's. Exit 77
where kphost is not built (it builds on Linux only)."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

import play

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile  # type: ignore[import-not-found]

SKIP = 77
HERE = Path(__file__).resolve().parent
SCENE = "player_walk"
MODULE_PATH = "movecode/move.wasm"  # the module's file in the home folder's main folder, and the sv_movement value
EVENT = "move.module"  # the server's record of a module it loaded or refused


@dataclass
class Walk:
    """what a play's client-state log shows of the walk"""

    origins: list[str]  # the player state's origin each time it changed (the server's, in 1/8 units)
    predicted: set[str]  # the distinct predicted origins
    misses: int  # the ticks whose prediction error is not zero


def tokens(line: str) -> dict[str, str]:
    """the key=value words of a log line"""
    return dict(w.split("=", 1) for w in line.split() if "=" in w)


def walk_of(clrec: Path) -> Walk:
    """the walk in a client-state log"""
    walk = Walk([], set(), 0)
    for line in clrec.read_text(errors="replace").splitlines():
        if line.startswith("ps "):
            found = tokens(line).get("origin")
            if found:
                walk.origins.append(found)
        elif line.startswith("tick "):
            fields = tokens(line)
            walk.predicted.add(fields.get("pred_org", ""))
            if any(float(v) != 0 for v in fields.get("pred_err", "0").split(",")):
                walk.misses += 1
    return walk


def events(console: Path) -> list[dict[str, str]]:
    """the move.module events in a play's console output, as their key=value words"""
    return [tokens(x) for x in console.read_text(errors="replace").splitlines() if EVENT in x]


def play_module(kphost: str, game: str, scene: Path, out: Path, module: bytes) -> int:
    """one play of the scene with sv_movement naming the module, which is written to the home folder; the client-state
    log and the console in out; the exit code (1 also when the console holds a game error)"""
    out.mkdir(parents=True, exist_ok=True)
    args = ["--scene", str(scene.resolve()), "--clrec", str((out / "clrec.txt").resolve())]
    args += ["+set", "null_digest", "digest.txt"]
    for setting in play.SCENE_PROFILE:
        args += ["+set", *setting.split()]
    args += ["+set", "con_loglevel", "info", "+set", "sv_movement", MODULE_PATH]
    code = play.run_host(kphost, game, args, out, home_files={MODULE_PATH: module})
    errors = [x for x in (out / "console.log").read_text(errors="replace").splitlines() if "Game Error" in x]
    if errors and not code:
        print(f"{out.name}: {errors[0]}")
        code = 1
    return code


def check_module(name: str, play_dir: Path, control: Walk, sha: str, *, loaded: bool) -> list[str]:
    """what is wrong in a play with the module (loaded) or the damaged one: the server's record of it, the walk"""
    found = events(play_dir / "console.log")
    want = "loaded" if loaded else "refused"
    mine = [e for e in found if e.get("side") == "server" and e.get("result") == want]
    if len(mine) != 1:
        return [f"{name}: the console shows {len(mine)} server {EVENT} events with result={want} (all: {found})"]
    problems = []
    if loaded and mine[0].get("sha256") != sha:
        problems.append(f"{name}: the module's sha256 is {mine[0].get('sha256')}, the file's is {sha}")
    if not loaded and not mine[0].get("reason"):
        problems.append(f"{name}: the refusal names no reason")
    walk = walk_of(play_dir / "clrec.txt")
    if walk.misses:
        problems.append(f"{name}: the client's prediction missed in {walk.misses} ticks")
    if len(walk.predicted) < len(control.predicted):
        problems.append(
            f"{name}: the client predicted {len(walk.predicted)} places, the control {len(control.predicted)}"
        )
    if walk.origins != control.origins:
        problems.append(f"{name}: the player's origins differ from the control's (see {play_dir / 'clrec.txt'})")
    return problems


def run(a: argparse.Namespace) -> list[str]:
    """plays the control, the module and the damaged module; what is wrong"""
    kphost, out = str(Path(a.kphost).resolve()), Path(a.out)
    scene = play.write_scene(SCENE, out)
    problems = []
    code, _ = play.play_scene(kphost, a.game, scene, out / "control")
    if code:
        return [f"control: the play ended with {code} (see {out / 'control' / 'console.log'})"]
    held = play.Hashes(HERE / "hashes" / "scenes", generated=True)
    result = play.check_hashes(SCENE, out / "control", scene, a.game, held, play_set=play.SCENE_SET)
    if not result.startswith("ok"):
        problems.append(f"control: {result}")
    control = walk_of(out / "control" / "clrec.txt")
    if control.misses or len(control.predicted) < 2:  # noqa: PLR2004
        problems.append("control: the scene does not walk with prediction")
    module = modfile.module_bytes()
    damaged = bytes([module[0] ^ 1, *module[1:]])  # the first byte of the magic number
    for name, data, loaded in (("module", module, True), ("damaged", damaged, False)):
        code = play_module(kphost, a.game, scene, out / name, data)
        if code:
            problems.append(f"{name}: the play ended with {code} (see {out / name / 'console.log'})")
        else:
            problems += check_module(name, out / name, control, modfile.sha256_hex(), loaded=loaded)
    return problems


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--kphost", required=True)
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--kingpin", default="", help="not used")
    p.add_argument("--game-library", default="", help="not used")
    a = p.parse_args()
    if not Path(a.kphost).is_file():
        print(f"movelocal: {a.kphost} is not built: skipped")
        return SKIP
    problems = run(a)
    for line in problems:
        print(f"FAIL: {line}")
    if not problems:
        print("movelocal: the control, the module and the damaged module played as they must")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
