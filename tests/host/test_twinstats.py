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
"""test_twinstats.py: twinstats' rows from hand-written structured logs of a KPNP play and its protocol 32 twin."""

import tempfile
import unittest
from pathlib import Path

import twinstats

TWIN = """t=0.5 f=50 lvl=info area=perf ev=perf.window seconds=0.1 frames=10 send_p32_ms=0.20 send_kpnp_ms=0.01 map=a
t=0.6 f=60 lvl=info area=perf ev=perf.window seconds=0.1 frames=10 send_p32_ms=0.30 send_kpnp_ms=0.01 map=a
t=1.0 f=99 lvl=info area=client ev=client.disconnect reason=user server=loopback map="maps/a.bsp" seconds=0.9 demo=0 \
via=quit protocol=32 bytes_sent=4000 bytes_received=20000 datagrams_sent=90 datagrams_received=80 frames_received=79 \
drops=0
t=1.0 f=99 lvl=info area=server ev=client.closed protocol=32 slot=0 client="a b" address=loopback map=a seconds=0.9 \
bytes_sent=20000 ping_ms=12 send_ms=0.55
"""
KPNP = """t=0.5 f=50 lvl=info area=perf ev=perf.window seconds=0.1 frames=10 send_p32_ms=0.00 send_kpnp_ms=0.40 map=a
t=1.0 f=99 lvl=info area=client ev=client.disconnect reason=user server=loopback seconds=0.9 via=quit \
protocol=kpnp conn=0000abcd
t=1.0 f=99 lvl=info area=net ev=kpnp.closed server=loopback reason=finished snaps_received=80 datagrams_sent=95 \
datagrams_received=81 rtt_smoothed_us=2500 conn=0000abcd seconds=0.9 bytes_sent=3000 bytes_received=10000
"""


def write_play(folder: Path, text: str) -> Path:
    log = folder / "home" / ".kingpin" / twinstats.LOG
    log.parent.mkdir(parents=True)
    log.write_text(text)
    return folder


class TwinStatsTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.twin = write_play(self.root / "twin", TWIN)
        self.kpnp = write_play(self.root / "play1", KPNP)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def test_twin_rows(self) -> None:
        rows = dict(twinstats.numbers(twinstats.read_events(self.twin), kpnp=False))
        assert rows["bytes from the server"] == 20000  # noqa: PLR2004
        assert rows["frames received"] == 79  # noqa: PLR2004
        assert rows["server send ms (close line)"] == 0.55  # noqa: PLR2004
        assert abs((rows["server send ms (windows)"] or 0) - 0.5) < 1e-9  # noqa: PLR2004
        assert rows["round trip ms"] == 12  # noqa: PLR2004

    def test_kpnp_rows(self) -> None:
        rows = dict(twinstats.numbers(twinstats.read_events(self.kpnp), kpnp=True))
        assert rows["bytes to the server"] == 3000  # noqa: PLR2004
        assert rows["frames received"] == 80  # noqa: PLR2004
        assert rows["server send ms (close line)"] is None  # the server's kpnp.closed is not in this log
        assert rows["server send ms (windows)"] == 0.4  # noqa: PLR2004
        assert rows["round trip ms"] == 2.5  # noqa: PLR2004

    def test_report(self) -> None:
        lines = twinstats.report("kpnp_x", self.root, self.kpnp, self.twin)
        assert (self.root / twinstats.TABLE).read_text().splitlines() == lines
        row = next(x for x in lines if "bytes from the server" in x).split()
        assert row[-3:] == ["20000", "10000", "0.50"]
        row = next(x for x in lines if "close line" in x).split()
        assert row[-3:] == ["0.55", "-", "-"]

    def test_no_log(self) -> None:
        rows = twinstats.numbers(twinstats.read_events(self.root / "none"), kpnp=True)
        assert all(value is None for _, value in rows)


if __name__ == "__main__":
    unittest.main()
