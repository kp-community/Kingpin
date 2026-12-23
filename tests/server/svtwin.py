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
"""svtwin.py: the twin runs of the server scenario host: the same scripted play over protocol 32 and over KPNP. Not
written yet: it says so and passes."""

import argparse
import sys


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--kphost", required=True, help="the test host")
    p.add_argument("--game", required=True, help="the game folder")
    p.add_argument("--out", required=True, help="the folder for the runs and their figures")
    p.parse_args()
    print("svtwin: not yet")
    return 0


if __name__ == "__main__":
    sys.exit(main())
