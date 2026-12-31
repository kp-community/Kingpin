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
"""test_cldiff.py: cldiff's verdicts, keys, rules and hashes on hand-written client-state logs."""

import tempfile
import unittest
from pathlib import Path

import cldiff

BASE = """clrec 1
host os=linux arch=x86_64 cc=gcc protocol=32
pkt 1 rel=0 ack=1 relack=1 len=100 dropped=0
cs 33 "maps/a.bsp"
base 12 modelindex=3 origin=128,64,24
frame 10 delta=-1 time=1000 valid=1 nents=2 suppress=0 areabits=01
ps origin=8,16,24 fov=90
e 1 origin=1,2,3 frame=4
e 12 origin=128,64,24
c 10
tick 1 state=8 time=1000 lerp=0.5 view_org=1,2,3
pkt 2 rel=0 ack=2 relack=1 len=40 dropped=0
print "hello\\x0a"
frame 11 delta=10 time=1100 valid=1 nents=1 suppress=0 areabits=01
e 1 frame=5
x 12
c 11
tick 2 state=8 time=1100 lerp=0.25 view_org=1,2,4
"""


class LogTest(unittest.TestCase):
    """hand-written logs in a temporary folder, and the diff of a log against base"""

    base = BASE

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
        a, b = self.log("a.log", self.base), self.log("b.log", b_text)
        rule_list = []
        if rules:
            (self.dir / "rules").write_text(rules)
            rule_list = cldiff.read_rules(self.dir / "rules")
        out: list[str] = []
        return cldiff.report(a, b, rule_list, 20, out), out


class Cldiff(LogTest):
    def test_same(self) -> None:
        verdict, _ = self.run_diff(BASE.replace("cc=gcc", "cc=clang"))
        assert verdict == "SAME"

    def test_tick_is_tiny(self) -> None:
        verdict, out = self.run_diff(BASE.replace("lerp=0.25", "lerp=0.250000001"))
        assert verdict == "TINY"
        assert any(line.startswith("TINY tick lerp: 0.25 in A, 0.250000001 in B, frame end") for line in out), out

    def test_field_named(self) -> None:
        verdict, out = self.run_diff(BASE.replace("e 1 frame=5", "e 1 frame=6"))
        assert verdict == "DIFFERENT"
        assert out[0] == "DIFFERENT e 1.frame: 5 in A, 6 in B, frames 11..end (2)", out

    def test_entity_kept_across_frames(self) -> None:
        """a field written once stays the entity's until it is written again"""
        verdict, out = self.run_diff(BASE.replace("e 1 origin=1,2,3 frame=4", "e 1 origin=1,2,9 frame=4"))
        assert verdict == "DIFFERENT"
        assert out[0].startswith("DIFFERENT e 1.origin: 1,2,3 in A, 1,2,9 in B, frames 10..end"), out

    def test_unwritten_field_is_zero(self) -> None:
        """a field an entity's lines never wrote is 0: a change from it is a change, not a field only B has"""
        rules = "changed field e.renderfx2 # x" + chr(10)
        verdict, out = self.run_diff(BASE.replace("e 1 frame=5", "e 1 frame=5 renderfx2=4"), rules)
        assert verdict == "EXPECTED", out
        assert out[0].startswith("EXPECTED e 1.renderfx2: 0 in A, 4 in B, frames 11..end"), out

    def test_frame_only_in_b(self) -> None:
        """a frame only one log has is applied where that log has it"""
        extra = chr(10).join(["frame 105 delta=10 time=1050 valid=1 nents=2 suppress=0 areabits=01", "c 105", ""])
        rules = "only-b frame # an extra frame" + chr(10)
        verdict, out = self.run_diff(BASE.replace("tick 1 ", extra + "tick 1 "), rules)
        assert verdict == "EXPECTED", out

    def test_hud_lines(self) -> None:
        """a HUD element's and a slot's fields are compared; hudgone forgets the element and its slots"""
        hud = chr(10).join(["hud 7 kind=1 x=4", "hudslot 7 0 source=0 number=0 text=abc", "ps origin=8,16,24"])
        self.base = BASE.replace("ps origin=8,16,24", hud)
        verdict, out = self.run_diff(self.base.replace("text=abc", "text=abd"))
        assert verdict == "DIFFERENT"
        assert any(line.startswith("DIFFERENT hudslot 7 0.text: abc in A, abd in B") for line in out), out
        verdict, out = self.run_diff(self.base.replace("x 12" + chr(10), "x 12" + chr(10) + "hudgone 7" + chr(10)))
        assert verdict == "DIFFERENT"
        assert any(line.startswith("DIFFERENT hud 7.kind: 1 in A, - in B") for line in out), out
        assert any(line.startswith("DIFFERENT hudslot 7 0.text: abc in A, - in B") for line in out), out

    def test_entity_missing(self) -> None:
        verdict, out = self.run_diff(BASE.replace("x 12\n", ""))
        assert verdict == "DIFFERENT"
        assert any(line.startswith("DIFFERENT e 12: - in A, in frame in B, frames 11..end") for line in out), out

    def test_rules(self) -> None:
        b = BASE.replace("e 1 frame=5", "e 1 frame=6").replace("fov=90", "fov=100")
        verdict, out = self.run_diff(b, "changed field e.frame  # the new animation\nany field ps.fov # wider\n")
        assert verdict == "EXPECTED", out
        verdict, out = self.run_diff(b, "changed field e.frame # the new animation\nonly-a cs 99 # gone\n")
        assert verdict == "DIFFERENT", out
        assert any(line.startswith("stale rule (line 2): only-a cs 99") for line in out), out

    def test_within(self) -> None:
        """a "within" rule allows values no further apart than its N, a vector's number by number; else it is stale"""
        rules = "within 0.5 field e.origin # rounded" + chr(10)
        verdict, out = self.run_diff(BASE.replace("e 1 origin=1,2,3", "e 1 origin=1.25,2,2.5"), rules)
        assert verdict == "EXPECTED", out
        assert not any(line.startswith("stale rule") for line in out), out
        verdict, out = self.run_diff(BASE.replace("e 1 origin=1,2,3", "e 1 origin=1,2,4"), rules)
        assert verdict == "DIFFERENT", out
        assert any(line.startswith("DIFFERENT e 1.origin: 1,2,3 in A, 1,2,4 in B") for line in out), out
        verdict, out = self.run_diff(BASE.replace("e 1 origin=1,2,3", "e 1 origin=1,2"), rules)
        assert verdict == "DIFFERENT", out
        verdict, out = self.run_diff(BASE, rules)
        assert verdict == "SAME", out
        assert any(line.startswith("stale rule (line 1): within field e.origin") for line in out), out
        (self.dir / "rules").write_text("within x field e.origin # no number" + chr(10))
        with self.assertRaises(SystemExit):
            cldiff.read_rules(self.dir / "rules")

    def test_within_mod(self) -> None:
        """a "within N mod M" rule takes numbers M apart as the same, including across the -180/180 seam"""
        b = BASE.replace("e 1 origin=1,2,3", "e 1 origin=1,2,362.75")
        verdict, out = self.run_diff(b, "within 0.5 mod 360 field e.origin # angles\n")
        assert verdict == "EXPECTED", out
        verdict, out = self.run_diff(b, "within 0.5 field e.origin # no modulus\n")
        assert verdict == "DIFFERENT", out
        (self.dir / "rules").write_text("within 1.40625 mod 360 field e.origin # seam\n")
        seam_a = self.log("sa.log", BASE.replace("e 1 origin=1,2,3", "e 1 origin=1,2,-180"))
        seam_b = self.log("sb.log", BASE.replace("e 1 origin=1,2,3", "e 1 origin=1,2,179.5"))
        out = []
        verdict = cldiff.report(seam_a, seam_b, cldiff.read_rules(self.dir / "rules"), 20, out)
        assert verdict == "EXPECTED", out
        for bad in (
            "within 0.5 mod 0 field e.origin # none",
            "within 0.5 mod -360 field e.origin # negative",
            "within 0.5 mod inf field e.origin # infinite modulus",
            "within inf field e.origin # infinite tolerance",
            "within 0.5 mod field e.origin # no number",
        ):
            (self.dir / "rules").write_text(bad + "\n")
            with self.assertRaises(SystemExit):
                cldiff.read_rules(self.dir / "rules")

    def test_kpkt_in_no_hash(self) -> None:
        """a KPNP datagram's line is a datagram: in no state hash"""
        a = cldiff.state_hashes(self.log("a.clrec", BASE))
        kpkt = "c 10" + chr(10) + "kpkt in len=60 head=1a2b" + chr(10)
        b = cldiff.state_hashes(self.log("b.clrec", BASE.replace("c 10" + chr(10), kpkt)))
        assert a == b

    def test_rule_needs_reason(self) -> None:
        (self.dir / "rules").write_text("changed field e.frame\n")
        with self.assertRaises(SystemExit):
            cldiff.read_rules(self.dir / "rules")

    def test_events_and_datagrams(self) -> None:
        verdict, out = self.run_diff(BASE.replace("hello", "hullo").replace("len=40", "len=41"))
        assert verdict == "DIFFERENT"
        assert any(line.startswith("DIFFERENT print:") for line in out), out
        assert any(line.startswith("DIFFERENT pkt len: 40 in A, 41 in B, frame 11") for line in out), out

    def test_missing(self) -> None:
        verdict, _ = self.run_diff("clrec 1\nhost os=linux\n")
        assert verdict == "MISSING"

    def test_other_kind_refused(self) -> None:
        with self.assertRaises(SystemExit):
            self.log("x.clrec", "refrec 1\n")

    def test_hashes(self) -> None:
        a = cldiff.state_hashes(self.log("a.clrec", BASE))
        b = cldiff.state_hashes(self.log("b.clrec", BASE.replace("lerp=0.25", "lerp=0.3")))
        c = cldiff.state_hashes(self.log("c.clrec", BASE.replace("hello", "hullo")))
        assert a["frames"] == "2"
        assert (a["q"], a["ev"], a["blocks"]) == (b["q"], b["ev"], b["blocks"])
        assert a["ticks"] != b["ticks"]
        assert a["q"] == c["q"]
        assert a["ev"] != c["ev"]
        assert a["blocks"] != c["blocks"]


if __name__ == "__main__":
    unittest.main(verbosity=2)
