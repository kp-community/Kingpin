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
"""gamewords.py: a game's stuffed text run by a real client over KPNP and over protocol 32.

  gamewords.py --generated --kingpin EXE --renderer LIB --game-library LIB --out DIR

Not written yet: it says so and is skipped (77).
"""

import sys

SKIP = 77


def main() -> int:
    """Say why the test does not run, and skip it."""
    print("gamewords: not written yet, skipped")
    return SKIP


if __name__ == "__main__":
    sys.exit(main())
