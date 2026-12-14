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
"""test_svdiff.py: cldiff's server keys, verdicts and hashes on hand-written server logs."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))
import cldiff

BASE = r"""svrec 1
host os=linux arch=x86_64 cc=gcc protocol=32 game=stub wake=every
wake 500 msec=1
oob in 1 "getchallenge\x0a"
oob out 1 "challenge 541333562"
wake 601 msec=1
frame 6 time=600 realtime=500
sv state=2 spawncount=42 name="gen_rooms" serverinfo="\\maxclients\\4"
cs 33 "maps/gen_rooms.bsp"
base 5 modelindex=2 solid=31
e 0 | solid=3
e 5 modelindex=2 solid=31 | linkcount=2 areanum=2
e 12 origin=160,64,0 frame=1 | linkcount=1
cl 1 state=connected name="bot01" client=1 rate=15000 out=1
c 6
wake 602 msec=1
in 1 seq=5 rel=0 ack=4 relack=0 qport=1001 len=10 sha=5608f3dd29a7d709 hex=0500000004000000e903
wake 701 msec=1
con "bot01 entered the game\x0a"
out 1 seq=5 rel=0 ack=5 relack=0 len=12 sha=e695a9ed0a32268d hex=050000000500000016080000
frame 7 time=700 realtime=600
e 1 origin=128,128,32 | linkcount=1
ps 1 pm_type=6 origin=1024,1024,256 fov=90
cl 1 state=spawned in=4 out=5
c 7
"""


class Svdiff(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def log(self, name: str, text: str) -> cldiff.Log:
        path = self.dir / name
        path.write_text(text)
        return cldiff.read_log(path)

    def run_diff(self, b_text: str, rules: str = "") -> tuple[str, list[str]]:
        a, b = self.log("a.svrec", BASE), self.log("b.svrec", b_text)
        rule_list = []
        if rules:
            (self.dir / "rules").write_text(rules)
            rule_list = cldiff.read_rules(self.dir / "rules")
        out: list[str] = []
        return cldiff.report(a, b, rule_list, 20, out), out

    def test_read(self) -> None:
        log = self.log("a.svrec", BASE)
        assert log.kind == "svrec"
        assert log.frames == 2  # noqa: PLR2004
        assert [len(g.wire) for g in log.groups] == [2, 2, 0], [g.wire for g in log.groups]
        assert log.groups[1].events == ['con "bot01 entered the game\\x0a"']

    def test_wakes_left_out(self) -> None:
        """the wake lines say when the server woke, which the wake schedule decides"""
        verdict, out = self.run_diff(BASE.replace("wake 602 msec=1", "wake 650 msec=49"))
        assert verdict == "SAME", out

    def test_encoding(self) -> None:
        """datagrams differ while the state does not: the bytes' first difference is named, per client"""
        verdict, out = self.run_diff(BASE.replace("hex=050000000500000016080000", "hex=050000000500000016090000"))
        assert verdict == "ENCODING", out
        assert "DIFFERENT out 1.hex: byte 9: 08 in A, byte 9: 09 in B, frame 7" in out, out

    def test_oob_text(self) -> None:
        verdict, out = self.run_diff(BASE.replace("challenge 541333562", "challenge 7"))
        assert verdict == "ENCODING", out
        assert any(x.startswith('DIFFERENT oob out 1.text: oob out 1 "challenge 541333562" in A') for x in out), out

    def test_wire_rule(self) -> None:
        """a rule names a datagram field without the client"""
        b = BASE.replace("len=12 sha=e695a9ed0a32268d", "len=13 sha=e695a9ed0a32268d")
        verdict, out = self.run_diff(b, "changed out len # one byte more" + chr(10))
        assert verdict == "EXPECTED", out

    def test_entity_field(self) -> None:
        verdict, out = self.run_diff(BASE.replace("e 12 origin=160,64,0 frame=1", "e 12 origin=160,64,0 frame=2"))
        assert verdict == "DIFFERENT", out
        assert out[0] == "DIFFERENT e 12.frame: 1 in A, 2 in B, frames 6..end (3)", out

    def test_client_fields(self) -> None:
        b = BASE.replace("rate=15000", "rate=5000").replace("ps 1 pm_type=6", "ps 1 pm_type=4")
        verdict, out = self.run_diff(b)
        assert verdict == "DIFFERENT", out
        assert any(x.startswith("DIFFERENT cl 1.rate: 15000 in A, 5000 in B, frames 6..end") for x in out), out
        assert any(x.startswith("DIFFERENT ps 1.pm_type: 6 in A, 4 in B, frames 7..end") for x in out), out
        verdict, out = self.run_diff(b, "changed field cl.rate # x\nchanged field ps.pm_type # y\n")
        assert verdict == "EXPECTED", out

    def test_server_state(self) -> None:
        verdict, out = self.run_diff(BASE.replace("spawncount=42", "spawncount=43"))
        assert verdict == "DIFFERENT", out
        assert out[0].startswith("DIFFERENT sv.spawncount: 42 in A, 43 in B, frames 6..end"), out

    def test_console(self) -> None:
        verdict, out = self.run_diff(BASE.replace("entered the game", "joined"))
        assert verdict == "DIFFERENT", out
        assert out[0].startswith('DIFFERENT con: con "bot01 entered the game\\x0a" in A, con "bot01 joined'), out

    def test_hashes(self) -> None:
        a = cldiff.server_hashes(self.log("a.svrec", BASE))
        wire = cldiff.server_hashes(self.log("b.svrec", BASE.replace("len=12", "len=13")))
        console = cldiff.server_hashes(self.log("c.svrec", BASE.replace("entered", "left")))
        wakes = cldiff.server_hashes(self.log("d.svrec", BASE.replace("wake 701 msec=1", "wake 700 msec=99")))
        assert (a["ticks"], a["clients"]) == ("2", "1")
        assert a["per"] == f"1:{a['all']}"
        assert wire["all"] != a["all"]
        assert wire["wire_blocks"] != a["wire_blocks"]
        assert (wire["q"], wire["ev"], wire["state_blocks"]) == (a["q"], a["ev"], a["state_blocks"])
        assert (console["q"], console["all"]) == (a["q"], a["all"])
        assert console["ev"] != a["ev"]
        assert wakes == a

    def test_other_kind_refused(self) -> None:
        with self.assertRaises(SystemExit):
            self.log("x.svrec", "svrec 2\n")


if __name__ == "__main__":
    unittest.main(verbosity=2)
