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
"""test_pool.py: a WorkerPool's worker stops soon after its program is killed in the middle of a job."""

import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(TESTS))  # loaders.*

from loaders.pool import WorkerPool  # noqa: E402

BEAT = 0.05  # seconds between a worker's writes
JOB_SECONDS = 30.0  # a worker's job lasts this long unless the worker is stopped
WAIT_SECONDS = 10.0  # the longest wait for the worker to start, and for it to stop once its program is killed


def beat(path: str) -> None:
    """the worker's job: a byte appended to the file every BEAT seconds for JOB_SECONDS seconds, then the worker ends
    (so a failed run leaves nothing behind)"""
    end = time.monotonic() + JOB_SECONDS
    while time.monotonic() < end:
        with Path(path).open("ab") as f:
            f.write(b".")
        time.sleep(BEAT)
    os._exit(0)


def size(path: Path) -> int:
    """the file's size, 0 while it does not exist"""
    return path.stat().st_size if path.exists() else 0


class Pool(unittest.TestCase):
    def test_worker_ends_with_its_program(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp, "beats")
            program = subprocess.Popen([sys.executable, "-B", __file__, "--program", str(path)])  # noqa: S603
            try:
                deadline = time.monotonic() + WAIT_SECONDS
                while size(path) == 0 and time.monotonic() < deadline:
                    time.sleep(BEAT)
                assert size(path) > 0, "the worker did not start"
            finally:
                program.kill()
                program.wait()
            deadline = time.monotonic() + WAIT_SECONDS
            last = -1
            while size(path) != last and time.monotonic() < deadline:
                last = size(path)
                time.sleep(BEAT * 10)
            time.sleep(WAIT_SECONDS / 5)  # a worker only held up for a moment would write again by now
            assert size(path) == last, f"the worker still runs {WAIT_SECONDS:g} s after its program was killed"


if __name__ == "__main__":
    if sys.argv[1:2] == ["--program"]:  # the program the test kills: a pool whose one worker is busy
        with WorkerPool(1) as pool:
            pool.submit(beat, sys.argv[2]).result()
    else:
        unittest.main()
