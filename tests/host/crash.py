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
"""crash.py: the Windows crash report. The engine (kingpin.exe, with the null renderer as its ref_gl.dll and the
generated content as its cddir, as play.py's engine runs are) is started with `+set sys_testcrash 1 +crash`: the crash
command writes through a null pointer. The program ends with the access violation's exit code, and win32/sys_crash.c has
written crash/kingpin-<date>-<time>.log beside it: the exception, the call stack (module and offset) and the log ring.

  crash.py --kingpin EXE --renderer DLL --game DIR --out DIR

The report goes to out/."""

import argparse
import ctypes
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ACCESS_VIOLATION = 0xC0000005
SEM_FAILCRITICALERRORS, SEM_NOGPFAULTERRORBOX = 0x0001, 0x0002
TIMEOUT = 120  # seconds (an error box that waits for an answer is ended)
SETTINGS = ("sys_testcrash 1", "s_initsound 0", "cd_nocd 1", "noudp 1", "ip 127.0.0.1", "r_maxfps 0")


def problem_with(text: str) -> str:
    """what is wrong with a crash report, "" when nothing"""
    lines = text.splitlines()
    first = lines[0] if lines else ""
    stack = [line for line in lines if line.startswith("stack ")]
    if "crash code=0xc0000005 kind=access_violation" not in first or "access=write" not in first:
        return f"the first line is {first!r}"
    if "target=0x0000000000000000" not in first and "target=0x00000000" not in first:
        return f"the fault is not at address 0: {first!r}"
    if not any("kingpin.exe+0x" in line for line in stack):
        return "the call stack has no line of kingpin.exe (module and offset)"
    if "--- log ring, oldest first ---" not in text or "ev=crash code=0xc0000005" not in text:
        return "the log ring or its crash record is missing"
    return ""


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--kingpin", required=True)
    p.add_argument("--renderer", required=True)
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    a = p.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    # a crash must not wait for the error dialog: the mode is inherited by the engine
    if sys.platform == "win32":  # always, as the test runs on Windows only: the type checker skips it elsewhere
        ctypes.windll.kernel32.SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX)
    with tempfile.TemporaryDirectory(prefix="kpcrash-", ignore_cleanup_errors=True) as t:
        root = Path(t)
        (root / "main").mkdir()
        shutil.copyfile(a.kingpin, root / "kingpin.exe")
        shutil.copyfile(a.renderer, root / "ref_gl.dll")
        shutil.copyfile(Path(a.kingpin).with_name("SDL3.dll"), root / "SDL3.dll")
        args = [str(root / "kingpin.exe"), "+set", "cddir", str(Path(a.game).resolve())]
        for setting in SETTINGS:
            args += ["+set", *setting.split()]
        try:
            code = subprocess.run([*args, "+crash"], cwd=root, timeout=TIMEOUT, check=False).returncode  # noqa: S603
        except subprocess.TimeoutExpired:
            code = None
        reports = sorted((root / "crash").glob("kingpin-*.log"))
        for report in reports:
            shutil.copyfile(report, out / report.name)
        if code != ACCESS_VIOLATION:
            print(f"crash: FAIL: the program ended with {code!r}, not the access violation {ACCESS_VIOLATION:#x}")
            return 1
        if len(reports) != 1:
            print(f"crash: FAIL: {len(reports)} crash reports, not 1")
            return 1
        problem = problem_with(reports[0].read_text(errors="replace"))
        if problem:
            print(f"crash: FAIL: {problem}")
            return 1
    print("crash: crash report ok (exit code 0xc0000005, the report has the exception, the stack and the log ring)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
