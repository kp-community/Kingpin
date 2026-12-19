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
"""modules.py: the calls of the downstream modules (cmake/downstream.cmake), as the example downstream records them
(tests/downstream/README.md): each call prints a "downstream: <module> <call>" line, and the order of those lines is
checked. --modules names the modules the build has, in the order of its build input (none: a build without them, which
must make no call and know none of their commands).

  modules.py dedicated --kingpin EXE --game DIR --out DIR [--modules a,b]
      Linux: a dedicated server (tests/host/dedicated.py's console) whose default.cfg runs a module's command; then a
      game-folder change, the command again and quit. Start-up, the command from the config file, game folder,
      shutdown in reverse order; with the example's identity, its name and version suffix on the start-up line.
  modules.py engine --kingpin EXE --renderer DLL --sdl DLL --game DIR --out DIR [--modules a,b]
      Windows: the engine with the null renderer (tests/host/play.py's engine runs): the renderer's first load, the
      command, vid_restart, a game-folder change and quit, read from qconsole.log (start-up comes before the log
      file is open, and is the dedicated test's).
  modules.py renderer --kpreplay EXE --renderer DLL --scenes DIR --game DIR --out DIR [--gl-driver DLL] [--modules a,b]
      Windows: the renderer played through the recorded video restart (the replay scene state_vid_restart): the
      renderer parts' start-up and MapRegistering (the scene registers a map), shutdown in reverse order, and both
      again.

Every engine process runs with noudp 1 and ip 127.0.0.1."""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "host"))
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "replay"))

TAG = "downstream: "
COMMAND = "example_hello"  # the example module's command
IDENTITY = ("Example Kingpin: Kingpin release", " example 0.1+")  # the example's identity on the start-up line
UPSTREAM = "Kingpin release"
RESTART_SCENE = "state_vid_restart"
GREETING = "example_greeting"  # the example module's console variable
DEFAULTS = ("example_default.cfg", f"set {GREETING} 7\n")  # its defaults file and what it sets
PLAYER = 9  # what the player's config.cfg sets, which wins over the defaults file
# the calls each module leaves out (a member may be NULL)
LEFT_OUT = {"example_second": {"renderer", "mapregistering", "r_assetsources", "r_mapregistering"}}


def greeting(lines: list[str]) -> str | None:
    """the value the engine printed for the example's variable, None when it printed none"""
    for line in lines:
        if line.startswith(f'"{GREETING}" is "'):
            return line.split('"')[3]
    return None


def unknown(lines: list[str]) -> bool:
    """the engine refused the example's command as unknown"""
    return any("Unknown command" in line and COMMAND in line for line in lines)


def calls(lines: list[str]) -> list[str]:
    """the recorded calls, in order"""
    return [line[line.index(TAG) + len(TAG) :].strip() for line in lines if TAG in line]


def each(modules: list[str], call: str, *, reverse: bool = False) -> list[str]:
    """call in every module that has it, in list order or reversed"""
    order = list(reversed(modules)) if reverse else modules
    return [f"{m} {call}" for m in order if call not in LEFT_OUT.get(m, set())]


def compare(what: str, got: list[str], want: list[str], log: Path) -> int:
    if got == want:
        print(f"modules {what}: ok ({len(got)} calls in order)")
        return 0
    print(f"modules {what}: FAIL (see {log})")
    print("  want: " + " | ".join(want))
    print("  got:  " + " | ".join(got))
    return 1


def dedicated_problem(output: list[str], modules: list[str]) -> str | None:
    """what is wrong with the dedicated server's output besides the order of the calls, None when nothing"""
    start = next(line for line in output if UPSTREAM in line)
    named = all(text in start for text in IDENTITY)
    if modules and not named:
        return f"no identity on the start-up line: {start}"
    if not modules and named:
        return f"a build without modules shows the example's identity: {start}"
    if not modules and not unknown(output):
        return f"a build without modules knows {COMMAND}"
    if modules and greeting(output) != str(PLAYER):
        return f"{GREETING} is {greeting(output)!r}: the player's config.cfg must win over the defaults file"
    return None


def dedicated(a: argparse.Namespace, modules: list[str]) -> int:
    from dedicated import Console  # noqa: PLC0415  (Linux only: it reads the server's standard output)

    out = Path(a.out)
    with tempfile.TemporaryDirectory(prefix="kpdm-") as t:
        game, home = Path(t) / "game", Path(t) / "home"
        shutil.copytree(a.game, game)
        home.mkdir()
        (game / "main" / "default.cfg").write_text(f"{COMMAND}\n")  # runs after the modules' start-up
        (game / "main" / DEFAULTS[0]).write_text(DEFAULTS[1])
        (game / "main" / "config.cfg").write_text(f"set {GREETING} {PLAYER}\n")  # the player's own
        c = Console(a.kingpin, game, home)  # dedicated 1, noudp 1, ip 127.0.0.1, public 0
        if not c.wait_for(UPSTREAM):
            c.finish(0)
            c.save(out / "dedicated.log")
            print("modules dedicated: FAIL: no start-up line")
            return 1
        for line in (GREETING, "game kpdm_other", COMMAND, "quit"):
            c.send(line)
        code = c.finish()
        c.save(out / "dedicated.log")
    if code != 0:
        print(f"modules dedicated: FAIL: the server ended with {code!r}, not 0")
        return 1
    problem = dedicated_problem(c.output, modules)
    if problem:
        print(f"modules dedicated: FAIL: {problem}")
        return 1
    hello = ["example hello"] if modules else []
    want = [
        *each(modules, "startup"),
        *hello,
        *each(modules, "gamefolder"),
        *hello,
        *each(modules, "shutdown", reverse=True),
    ]
    return compare("dedicated", calls(c.output), want, out / "dedicated.log")


def engine(a: argparse.Namespace, modules: list[str]) -> int:
    from play import run_engine  # noqa: PLC0415

    out = Path(a.out)
    cfg = f"{COMMAND}\n{GREETING}\nvid_restart\nwait\nwait\ngame kpdm_other\nwait\nquit\n"
    defaults = out / DEFAULTS[0]  # no config.cfg: the defaults file's value holds
    defaults.write_text(DEFAULTS[1])
    code = run_engine(a, cfg, out, files=((defaults, f"main/{DEFAULTS[0]}"),), settings=("ip 127.0.0.1",))
    log = out / "console.log"
    lines = log.read_text(errors="replace").splitlines() if log.is_file() else []
    if code != 0:
        print(f"modules engine: FAIL: the engine ended with {code} (see {log})")
        return 1
    if not modules and not unknown(lines):
        print(f"modules engine: FAIL: a build without modules knows {COMMAND} (see {log})")
        return 1
    if modules and greeting(lines) != "7":
        print(f"modules engine: FAIL: {GREETING} is {greeting(lines)!r}, not the defaults file's 7 (see {log})")
        return 1
    hello = ["example hello"] if modules else []
    want = [
        *each(modules, "renderer"),
        *hello,
        *each(modules, "renderer"),
        *each(modules, "gamefolder"),
        *each(modules, "shutdown", reverse=True),
    ]
    return compare("engine", calls(lines), want, log)


def renderer(a: argparse.Namespace, modules: list[str]) -> int:
    from run import LLVMPIPE  # noqa: PLC0415  (the replay suite's runner, Windows only here)

    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    args = [
        a.kpreplay,
        "--out",
        str(out),
        "--renderer",
        a.renderer,
        "--recording",
        str(Path(a.scenes) / f"{RESTART_SCENE}.refrec"),
        "--game",
        a.game,
    ]
    env = {**LLVMPIPE, **os.environ}  # Mesa as the replay suite runs it: llvmpipe, never a hardware driver
    if a.gl_driver:
        args += ["--gl-driver", a.gl_driver]
        env["PATH"] = str(Path(a.gl_driver).resolve().parent) + os.pathsep + env.get("PATH", "")
    p = subprocess.run(args, capture_output=True, text=True, errors="replace", env=env, check=False)  # noqa: S603
    log = out / "replay.log"
    if p.returncode != 0:
        print(f"modules renderer: FAIL: kpreplay ended with {p.returncode}: {(p.stdout + p.stderr)[-400:]}")
        return 1
    lines = log.read_text(errors="replace").splitlines() if log.is_file() else []
    # the recording registers a map after each start
    starts = [*each(modules, "r_startup"), *each(modules, "r_mapregistering")]
    want = [*starts, *each(modules, "r_shutdown", reverse=True), *starts]
    return compare("renderer", calls(lines), want, log)


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("run", choices=("dedicated", "engine", "renderer"))
    p.add_argument("--kingpin")
    p.add_argument("--renderer")
    p.add_argument("--sdl")
    p.add_argument("--kpreplay")
    p.add_argument("--scenes")
    p.add_argument("--gl-driver")
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--modules", default="", help="the build's modules, in order, comma-separated")
    a = p.parse_args()
    Path(a.out).mkdir(parents=True, exist_ok=True)
    modules = [m for m in a.modules.split(",") if m]
    return {"dedicated": dedicated, "engine": engine, "renderer": renderer}[a.run](a, modules)


if __name__ == "__main__":
    sys.exit(main())
