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
"""svlocaltwin.py: the local twin of the server scenario host: the same scripted KPNP play on a server with sv_kpnp 1,
its client once local and once remote.

The play is a walk, a fight with shots, sounds and a projectile, and a level change (and a ride on a movement module if
the scripted client can take one). The two server logs must be equal but for the rules of localtwin.rules: the
challenge, the address and the door's local exceptions. Not written yet: until it is, the test is skipped (exit 77)."""

import argparse
import sys

SKIPPED = 77  # CTest's SKIP_RETURN_CODE


def main() -> int:
    """reads the arguments the test gives and skips"""
    p = argparse.ArgumentParser(description=(__doc__ or "").split("\n\n")[0])
    p.add_argument("--kphost", required=True, help="the test host")
    p.add_argument("--game", required=True, help="the generated game folder (with main/)")
    p.add_argument("--out", required=True, help="the folder for the plays")
    p.parse_args()
    print("svlocaltwin: not written yet")
    return SKIPPED


if __name__ == "__main__":
    sys.exit(main())
