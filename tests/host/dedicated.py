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
"""dedicated.py: the dedicated server's console, as an operator uses it: the engine's own program (kingpin_kpc64), a
dedicated server on the generated content with the stub game as its game library, its commands piped to its standard
input, one line at a time (tests/README.md, "The headless test host"). Linux only: the Windows console is a window's.

  dedicated.py --kingpin EXE --game-library SO --game DIR --out DIR

Each step sends a line and waits for the text it must show: `status` with no server, `map`, then `status` (asked again
until the server answers it: lines read with `map` wait for a client) and `serverinfo` with one, `quit` (the program
ends with status 0); in a program of its own the `error` command (a fatal error: the message on standard error, its
crash report, exit status 1); in a third a SIGSEGV sent to the program (the crash report with its call stack and log
ring, the program ending by the signal; a sanitizer build keeps the crash signals, so only the ending is checked there);
and in a fourth the `crash` command of a program started with sys_testcrash 1 (the same, from inside; without the cvar
on the command line the command is not there: the game folder's default.cfg sets it and is refused).
The program starts with noudp 1, ip 127.0.0.1 and public 0 (no GameSpy socket, no master server looked
up), from a copy of the game folder in the system's temporary folder (the engine cuts its paths at 128 characters), with
a home folder of its own.
Each program's output goes to out/<run>.log."""

import argparse
import os
import queue
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import IO

from play import GENERATED_MAP

WAIT = 20.0  # seconds a step may take
STARTED = "Kingpin release"
STATUS_HEADER = "num score ping name"
ASK_EVERY = 0.5  # seconds between two of the same question
SETTINGS = ("dedicated 1", "noudp 1", "ip 127.0.0.1", "public 0")


class Console:
    """a running dedicated server: its output as lines, its input a pipe"""

    def __init__(self, kingpin: str, game: Path, home: Path, extra: tuple[str, ...] = ()) -> None:
        self.home = home
        args = [kingpin]
        for setting in (*SETTINGS, *extra):
            args += ["+set", *setting.split()]
        # KP_EXTPROBE none: the stub game expects no test extension, since the engine's own program registers none
        env = dict(os.environ, HOME=str(home), LD_LIBRARY_PATH=str(Path(kingpin).parent), KP_EXTPROBE="none")
        self.proc = subprocess.Popen(  # noqa: S603
            args,
            cwd=game,
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            errors="replace",
        )
        self.lines: queue.Queue[str] = queue.Queue()
        self.output: list[str] = []
        self.errors: list[str] = []
        self.readers = [
            threading.Thread(target=self.read, args=(pipe, sink), daemon=True)
            for pipe, sink in ((self.proc.stdout, self.output), (self.proc.stderr, self.errors))
        ]
        for reader in self.readers:
            reader.start()

    def read(self, pipe: IO[str], sink: list[str]) -> None:
        for raw in pipe:
            line = raw.rstrip("\n")
            sink.append(line)
            if sink is self.output:
                self.lines.put(line)

    def send(self, line: str) -> None:
        if self.proc.stdin:
            self.proc.stdin.write(line + "\n")
            self.proc.stdin.flush()

    def wait_for(self, text: str, seconds: float = WAIT) -> bool:
        """true when a line holding text comes (lines before it are skipped)"""
        end = time.monotonic() + seconds
        try:
            while (left := end - time.monotonic()) > 0:
                if text in self.lines.get(timeout=left):
                    return True
        except queue.Empty:
            pass
        return False

    def ask_until(self, command: str, text: str) -> bool:
        """sends command every ASK_EVERY seconds until a line holding text comes"""
        end = time.monotonic() + WAIT
        while time.monotonic() < end:
            self.send(command)
            if self.wait_for(text, ASK_EVERY):
                return True
        return False

    def finish(self, seconds: float = WAIT) -> int | None:
        """the program's exit status once it ends, None when it has not within seconds (it is killed then); its
        output is all read when this returns"""
        try:
            code: int | None = self.proc.wait(seconds)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            code = None
        for reader in self.readers:
            reader.join()
        return code

    def save(self, log: Path) -> None:
        log.write_text("\n".join([*self.output, "-- standard error --", *self.errors, ""]))


def fail(c: Console, message: str) -> int:
    c.finish(0)
    print(f"dedicated: FAIL: {message}")
    print("  output: " + " | ".join(c.output[-12:]))
    print("  errors: " + " | ".join(c.errors[-6:]))
    return 1


def operator(c: Console, _: argparse.Namespace) -> int:
    c.send("status")
    if not c.wait_for("No server running."):
        return fail(c, "status did not show 'No server running.'")
    # lines read in the same frame as map wait for a client to enter the game (Cbuf_CopyToDefer): ask until one is read
    c.send(f"map {GENERATED_MAP}")
    if not c.ask_until("status", STATUS_HEADER):
        return fail(c, "no server after map")
    c.send("serverinfo")
    if not c.wait_for(GENERATED_MAP):
        return fail(c, f"serverinfo did not show {GENERATED_MAP!r}")
    c.send("crash")  # the command of the crash test: not there without sys_testcrash 1 on the command line
    if not c.wait_for('Unknown command "crash"') or "sys_testcrash is write protected." not in c.output:
        return fail(c, "crash is a command, or default.cfg set sys_testcrash, without it on the command line")
    c.send("quit")
    code = c.finish()
    if code != 0:
        return fail(c, f"quit: the program ended with status {code}")
    print("dedicated: operator console ok (status, map, status, serverinfo, quit)")
    return 0


def fatal(c: Console, _: argparse.Namespace) -> int:
    c.send('error "forced test error"')
    code = c.finish()
    if code != 1:
        return fail(c, f"error: the program ended with status {code}, not 1")
    if not any("Error: forced test error" in line for line in c.errors):
        return fail(c, "error: its message is not on standard error")
    reports = crash_reports(c.home)
    if len(reports) != 1 or 'fatal msg="forced test error"' not in reports[0].read_text(errors="replace"):
        return fail(c, "error: no crash report holds the fatal message")
    print("dedicated: error command ok (message on standard error, status 1, the report names it)")
    return 0


def crash_reports(home: Path) -> list[Path]:
    """the crash reports of a run: crash/kingpin-<date>-<time>.log of its home folder"""
    return sorted((home / ".kingpin" / "crash").glob("kingpin-*.log"))


def report_problem(c: Console, program: str) -> str:
    """what is wrong with the crash report of a run of program (its path) ended by SIGSEGV, "" when nothing"""
    reports = crash_reports(c.home)
    if len(reports) != 1:
        return f"{len(reports)} crash reports, not 1"
    text = reports[0].read_text(errors="replace")
    first = text.splitlines()[0] if text else ""
    stack = text.partition("--- call stack, newest first ---")[2].partition("--- log ring")[0]
    if "crash signal=11 kind=SIGSEGV" not in first:
        return f"the report's first line is {first!r}"
    if f"{Path(program).name}(+0x" not in stack:
        return "the call stack has no line of the program (module and offset)"
    if "--- log ring, oldest first ---" not in text or "ev=crash signal=11" not in text:
        return "the log ring or its crash record is missing"
    if not any("crash signal=11" in line for line in c.errors):
        return "the crash line is not on standard error"
    return ""


def segv(c: Console, a: argparse.Namespace) -> int:
    """a crash: the program is sent SIGSEGV. Its handler (unix/sys_signal.c) writes the report and raises the signal
    again with the system's own action, so the program ends by the signal. A sanitizer reports the fault itself and ends
    the program with its own status: no report is looked for there."""
    c.send("status")
    if not c.wait_for("No server running."):
        return fail(c, "the console did not answer before the signal")
    c.proc.send_signal(signal.SIGSEGV)
    code = c.finish()
    ended = code not in (None, 0) if a.sanitizer else code == -signal.SIGSEGV
    problem = "" if ended else f"the program ended with status {code}, not by the signal"
    if not problem and not a.sanitizer:
        problem = report_problem(c, a.kingpin)
    if problem:
        return fail(c, f"SIGSEGV: {problem}")
    print(f"dedicated: crash signal ok (the program ends by it{'' if a.sanitizer else ', the report is whole'})")
    return 0


def testcrash(c: Console, a: argparse.Namespace) -> int:
    """a crash on purpose: the program started with sys_testcrash 1 has the `crash` command, which writes through a null
    pointer: the fault the SIGSEGV test sends from outside, but from inside the program (target 0x0)."""
    c.send("status")
    if not c.wait_for("No server running."):
        return fail(c, "the console did not answer before the crash")
    c.send("crash")
    code = c.finish()
    ended = code not in (None, 0) if a.sanitizer else code == -signal.SIGSEGV
    problem = "" if ended else f"the program ended with status {code}, not by the signal"
    if not problem and not a.sanitizer:
        problem = report_problem(c, a.kingpin)
        if (
            not problem
            and "target=0x0 " not in (crash_reports(c.home)[0].read_text(errors="replace").splitlines() or [""])[0]
        ):
            problem = "the report's fault is not at address 0"
    if problem:
        return fail(c, f"crash command: {problem}")
    named = "" if a.sanitizer else ", the report names address 0"
    print(f"dedicated: crash command ok (the program ends by the signal{named})")
    return 0


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--kingpin", required=True)
    p.add_argument("--game-library", required=True)
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--sanitizer", action="store_true", help="a sanitizer build: it keeps the crash signals")
    a = p.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kpded-") as t:
        game = Path(t) / "game"
        shutil.copytree(a.game, game)
        shutil.copyfile(a.game_library, game / "main" / "gamex86_64.so")
        (game / "main" / "default.cfg").write_text("set sys_testcrash 1\n")  # a config file cannot turn the crash on
        for run, check, extra in (
            ("operator", operator, ()),
            ("error", fatal, ()),
            ("segv", segv, ()),
            ("crash", testcrash, ("sys_testcrash 1",)),
        ):
            home = Path(t) / run
            home.mkdir()
            c = Console(a.kingpin, game, home, extra)
            try:
                result = check(c, a) if c.wait_for(STARTED) else fail(c, "the server did not start")
            finally:
                c.finish(0)  # killed if it still runs
                c.save(out / f"{run}.log")
            if result:
                return result
    return 0


if __name__ == "__main__":
    sys.exit(main())
