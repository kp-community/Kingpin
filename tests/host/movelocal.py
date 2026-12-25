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

  movelocal.py --kphost EXE --game DIR --out DIR

The client scene player_walk (the player walks on the floor, the local client predicts each step) is played four times
in the headless test host, on the generated content. The move.module events are read from each play's structured log
(home/.kingpin/last-run.log, the lines with ev=move.module):

  control   sv_movement empty: the client-state log's hashes are those of the scene's hash file, and no module was
            touched (no move.module event);
  module    sv_movement names the test movement module (tests/movecode), written into the home folder: the server
            loads it (one event with its SHA-256, and its console line), the local client predicts with the server's
            module with no miss the control does not have (pred_err is zero in every tick where the control's is), and
            the stub game's player is moved by the module as by Pmove (the same origins as the control's);
  variant   the module with one of Pmove's constants changed (pm_accelerate 10 -> 5): the server loads it, the player
            walks otherwise than the control (so the server ran the module), and the client's prediction misses in no
            tick the control's does not (so it predicted with the same module: PM_Step would miss);
  damaged   the module with its first byte changed: the server refuses it (the event with a reason, and its console
            line) and runs Pmove: the same walk as the control's.

The test module is the engine's own Pmove compiled to WebAssembly, so its walk is the control's. Exit 77 where kphost is
not built (it builds on Linux only)."""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

import clscenes
import play

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile

SKIP = 77
HERE = Path(__file__).resolve().parent
SCENE = "player_walk"
MODULE_PATH = "movecode/move.wasm"  # the module's file in the home folder's main folder, and the sv_movement value
EVENT = "move.module"  # the record of a module a side loaded or refused
# pmove.c's pm_stopspeed 100, pm_maxspeed 300, pm_duckspeed 100, pm_accelerate 10, in the module's data, in order
CONSTANTS = bytes.fromhex("0000c842 00009643 0000c842 00002041")
VARIANT = bytes.fromhex("0000c842 00009643 0000c842 0000a040")  # pm_accelerate 5


@dataclass
class Walk:
    """what a play's client-state log shows of the walk"""

    origins: list[str]  # the player state's origin each time it changed (the server's, in 1/8 units)
    predicted: set[str]  # the distinct predicted origins
    misses: set[str]  # the ticks whose prediction error is not zero


@dataclass
class Play:
    """one play with a module: its name, the module's bytes, whether the server must load it, and whether the player
    must walk as in the control"""

    name: str
    data: bytes
    loaded: bool
    as_control: bool


def tokens(line: str) -> dict[str, str]:
    """the key=value words of a log line"""
    return dict(w.split("=", 1) for w in line.split() if "=" in w)


def walk_of(clrec: Path) -> Walk:
    """the walk in a client-state log"""
    walk = Walk([], set(), set())
    for line in clrec.read_text(errors="replace").splitlines():
        if line.startswith("ps "):
            found = tokens(line).get("origin")
            if found:
                walk.origins.append(found)
        elif line.startswith("tick "):
            fields = tokens(line)
            walk.predicted.add(fields.get("pred_org", ""))
            if any(float(v) != 0 for v in fields.get("pred_err", "0").split(",")):
                walk.misses.add(line.split()[1])
    return walk


def events(play_dir: Path) -> list[dict[str, str]]:
    """the move.module events in a play's structured log, as their key=value words"""
    log = play_dir / "home" / ".kingpin" / "last-run.log"
    if not log.is_file():
        return []
    return [t for t in (tokens(x) for x in log.read_text(errors="replace").splitlines()) if t.get("ev") == EVENT]


def variant_of(module: bytes) -> bytes:
    """the module with pm_accelerate changed; its constants must be in it once"""
    if module.count(CONSTANTS) != 1:
        msg = f"the test module holds pmove.c's movement constants {module.count(CONSTANTS)} times, not once"
        raise ValueError(msg)
    return module.replace(CONSTANTS, VARIANT)


def check_module(p: Play, play_dir: Path, control: Walk, sha: str) -> list[str]:
    """what is wrong in a play with a module: the server's record of it, its console line, the walk"""
    found = events(play_dir)
    want = "loaded" if p.loaded else "refused"
    mine = [e for e in found if e.get("side") == "server" and e.get("result") == want]
    if len(mine) != 1:
        return [f"{p.name}: the log shows {len(mine)} server {EVENT} events with result={want} (all: {found})"]
    problems = []
    if p.loaded and mine[0].get("sha256") != sha:
        problems.append(f"{p.name}: the module's sha256 is {mine[0].get('sha256')}, the file's is {sha}")
    if not p.loaded and not mine[0].get("reason", "").strip('"'):
        problems.append(f"{p.name}: the refusal names no reason")
    line = f"Movement module {MODULE_PATH} {'loaded (' if p.loaded else 'refused on the server: '}"
    console = (play_dir / "console.log").read_text(errors="replace").splitlines()
    if not any(x.startswith(line) for x in console):
        problems.append(f"{p.name}: the console shows no line starting {line!r}")
    walk = walk_of(play_dir / "clrec.txt")
    if walk.misses != control.misses:
        extra = sorted(walk.misses - control.misses, key=int)
        problems.append(f"{p.name}: the client's prediction missed in ticks the control's did not: {extra[:10]}")
    if p.as_control and len(walk.predicted) < len(control.predicted):
        problems.append(
            f"{p.name}: the client predicted {len(walk.predicted)} places, the control {len(control.predicted)}"
        )
    same = walk.origins == control.origins
    if same != p.as_control:
        problems.append(
            f"{p.name}: the player's origins {'equal' if same else 'differ from'} the control's (see {play_dir})"
        )
    return problems


def run(a: argparse.Namespace) -> list[str]:
    """plays the control, then the module, its variant and the damaged module; what is wrong"""
    kphost, out = str(Path(a.kphost).resolve()), Path(a.out)
    scene = play.write_scene(SCENE, out)
    problems = []
    code, _ = play.play_scene(kphost, a.game, scene, out / "control")
    if code:
        return [f"control: the play ended with {code} (see {out / 'control' / 'console.log'})"]
    held = play.Hashes(HERE / "hashes" / "scenes", generated=True)
    play_set = play.scene_set(clscenes.SCENES[SCENE]())
    result = play.check_hashes(SCENE, out / "control", scene, a.game, held, play_set=play_set)
    if not result.startswith("ok"):
        problems.append(f"control: {result}")
    if events(out / "control"):
        problems.append(f"control: the log shows {EVENT} events with sv_movement empty")
    control = walk_of(out / "control" / "clrec.txt")
    if len(control.predicted) < 2:  # noqa: PLR2004
        problems.append("control: the scene does not walk with prediction")
    module = modfile.module_bytes()
    plays = (
        Play("module", module, loaded=True, as_control=True),
        Play("variant", variant_of(module), loaded=True, as_control=False),
        Play("damaged", bytes([module[0] ^ 1, *module[1:]]), loaded=False, as_control=True),  # its magic number
    )
    for p in plays:
        code, _ = play.play_scene(
            kphost,
            a.game,
            scene,
            out / p.name,
            extra=["+set", "sv_movement", MODULE_PATH],
            home_files={MODULE_PATH: p.data},
        )
        if code:
            problems.append(f"{p.name}: the play ended with {code} (see {out / p.name / 'console.log'})")
        else:
            problems += check_module(p, out / p.name, control, modfile.sha256_hex(p.data))
    return problems


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--kphost", required=True)
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    a = p.parse_args()
    if not Path(a.kphost).is_file():
        print(f"movelocal: {a.kphost} is not built: skipped")
        return SKIP
    problems = run(a)
    for line in problems:
        print(f"FAIL: {line}")
    if not problems:
        print("movelocal: the control, the module, its variant and the damaged module played as they must")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
