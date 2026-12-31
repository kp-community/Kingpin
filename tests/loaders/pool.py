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
"""pool.py: a process pool whose workers end with the program that started them, even when it is killed."""

import multiprocessing
import os
import threading
from concurrent.futures import ProcessPoolExecutor
from multiprocessing.process import BaseProcess
from types import TracebackType


def _exit_after(parent: BaseProcess) -> None:
    """waits for the program that started this worker to end, then ends the worker"""
    parent.join()
    os._exit(1)


def _exit_with_parent() -> None:
    """each worker's initializer: starts a thread that ends the worker once the program that started it has ended. A
    killed program cannot stop its workers itself, and nothing else stops them"""
    parent = multiprocessing.parent_process()
    if parent is not None:
        threading.Thread(target=_exit_after, args=(parent,), daemon=True).start()


class WorkerPool(ProcessPoolExecutor):
    """a ProcessPoolExecutor of `workers` processes that end with the program that started them"""

    def __init__(self, workers: int) -> None:
        super().__init__(workers, initializer=_exit_with_parent)

    def __exit__(
        self, exc_type: type[BaseException] | None, exc: BaseException | None, tb: TracebackType | None
    ) -> None:
        """waits for the work as ProcessPoolExecutor does; an exception in the with block drops the work not yet
        started, so the failure shows at once"""
        self.shutdown(cancel_futures=exc_type is not None)
