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
"""test_svdiff.py: cldiff's server keys, verdicts, hashes and normalised logs on hand-written server logs."""

import hashlib
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))
import cldiff
from test_cldiff import LogTest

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


TRACE = [
    "ge ClientThink ent=1 msec=20 buttons=0 forwardmove=40",
    "gi trace start=128,128,32 end=128,128,31.75 pass=1 -> frac=1 endpos=128,128,31.75 allsolid=0",
    "gi pointcontents point=128,128,8 -> contents=0",
    "ge RunFrame",
]


def with_trace(text: str) -> str:
    """a server log with the trace lines in the frame that ends at server frame 7"""
    wake = "wake 602 msec=1\n"
    return text.replace(wake, wake + "\n".join(TRACE) + "\n")


def datagram(head: str, data: bytes, commands: str = "") -> str:
    """a datagram line of a server log"""
    sha = hashlib.sha256(data).hexdigest()[:16]
    return f"{head} len={len(data)} sha={sha}{commands} hex={data.hex()}"


def handshake(challenge: int, spawncount: int, *, wrong_sum: bool = False) -> str:
    """a server log of one client's challenge and connect, the serverdata and a stuffed command with the spawn count,
    the client's answer with it, and a move checksummed with the challenge"""
    stuffed = struct.pack("<Bii", 14, 32, spawncount) + b"gen_rooms\0\x0dcmd configstrings %d 0\x0a\0" % spawncount
    move = struct.pack("<i", 8) + bytes.fromhex("0000000000000a00401e001400")
    total = cldiff.move_checksum(move, 6, challenge) ^ wrong_sum
    lines = [
        "svrec 1",
        "host os=linux arch=x86_64 cc=gcc protocol=32 game=stub wake=every",
        r'oob in 1 "getchallenge\x0a"',
        f'oob out 1 "challenge {challenge}"',
        f'oob in 1 "connect 32 1001 {challenge} \\"\\\\name\\\\bot01\\"\\x0a"',
        datagram("out 1 seq=1 rel=1 ack=1 relack=1", struct.pack("<II", 1 | 1 << 31, 1 | 1 << 31) + stuffed),
        datagram(
            "in 1 seq=2 rel=1 ack=1 relack=1 qport=1001",
            struct.pack("<IIH", 2 | 1 << 31, 1 | 1 << 31, 1001) + b"\x04configstrings %d 0\0" % spawncount,
            f' str="configstrings {spawncount} 0"',
        ),
        "frame 1 time=100 realtime=100",
        f'sv state=2 spawncount={spawncount} name="gen_rooms"',
        "c 1",
        datagram(
            "in 1 seq=6 rel=0 ack=5 relack=0 qport=1001",
            struct.pack("<IIHBB", 6, 5, 1001, 2, total) + move,
            f" move sum={total} last=8 msec=20",
        ),
        "frame 2 time=200 realtime=200",
        "c 2",
    ]
    return "\n".join(lines) + "\n"


class Svdiff(LogTest):
    base = BASE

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

    def test_version_apart(self) -> None:
        """the version line is in no hash, and the report names a changed one"""
        a = BASE.replace("sv state=2", 'version "1.22 x86-64"' + chr(10) + "sv state=2")
        b = BASE.replace("sv state=2", 'version "1.23 x86-64"' + chr(10) + "sv state=2")
        assert cldiff.server_hashes(self.log("a.svrec", a)) == cldiff.server_hashes(self.log("b.svrec", b))
        self.base = a
        verdict, out = self.run_diff(b)
        assert verdict == "SAME", out
        assert out[0] == 'version: version "1.22 x86-64" in A, version "1.23 x86-64" in B', out

    def test_version_in_wire(self) -> None:
        """a datagram or a console line that holds the version text is hashed with a symbol for it; other text still
        moves the hash"""
        reply = r'oob out 1 "print\x0a\\version\\{0}\x0a0 1 \"bot01\"\x0a"' + "\n" + r'con "version {0}\x0a"'

        def hashes(version: str, text: str = "") -> dict[str, str]:
            line = f'version "{version}"\n' + reply.format(version + text) + "\n"
            return cldiff.server_hashes(self.log("v.svrec", BASE.replace("sv state=2", line + "sv state=2")))

        a = hashes("1.22 x86-64 Sep  5 1999 Linux")
        assert hashes("1.23 x86-64 Sep  5 1999 Windows") == a
        more = hashes("1.22 x86-64 Sep  5 1999 Linux", " more")
        assert more["all"] != a["all"]
        assert more["ev"] != a["ev"]
        assert more["state_blocks"] != a["state_blocks"]

    def test_md4(self) -> None:
        """RFC 1320's test values"""
        assert cldiff.md4(b"").hex() == "31d6cfe0d16ae931b73c59d7e0c089c0"
        assert cldiff.md4(b"abc").hex() == "a448017aaf21d8525fc10ae87aa6729d"
        assert cldiff.md4(b"1234567890" * 8).hex() == "e33b4ddc9c38f2199c3e7b164fcc0536"

    def test_normalised(self) -> None:
        """two logs that differ only in the challenge and the spawn count are the same normalised"""
        a = self.log("a.svrec", handshake(541333562, 42))
        b = self.log("b.svrec", handshake(79569705, 18468))
        out: list[str] = []
        assert cldiff.report(a, b, [], 20, out) == "DIFFERENT", out
        out = []
        assert cldiff.report(cldiff.normalised(a), cldiff.normalised(b), [], 20, out) == "SAME", out
        wire = [x for g in cldiff.normalised(b).groups for x in g.wire]
        assert wire[1] == 'oob out 1 "challenge <c1>"', wire
        assert ' str="configstrings <s1> 0" ' in wire[4], wire
        assert " move sum=<sum> last=8 " in wire[5], wire

    def test_normalised_wrong_sum(self) -> None:
        """a move's checksum byte that the challenge does not give stays as it is"""
        a = self.log("a.svrec", handshake(541333562, 42))
        b = self.log("b.svrec", handshake(79569705, 18468, wrong_sum=True))
        out: list[str] = []
        assert cldiff.report(cldiff.normalised(a), cldiff.normalised(b), [], 20, out) == "ENCODING", out
        assert any(x.startswith("DIFFERENT in 1.sum: <sum> in A") for x in out), out

    def test_trace_apart(self) -> None:
        """a log's ge and gi lines move neither its datagram hashes nor its state hashes, and are counted"""
        a = cldiff.server_hashes(self.log("a.svrec", BASE))
        t = cldiff.server_hashes(self.log("b.svrec", with_trace(BASE)))
        assert (a["calls"], t["calls"]) == ("0", "4")
        assert (t["all"], t["per"], t["wire_blocks"]) == (a["all"], a["per"], a["wire_blocks"])
        assert (t["q"], t["ev"], t["state_blocks"]) == (a["q"], a["ev"], a["state_blocks"])
        assert (t["ge"], t["gi"]) != (a["ge"], a["gi"])
        assert t["ge"] != t["gi"]
        assert t["game_blocks"] != a["game_blocks"]
        log = self.log("c.svrec", with_trace(BASE))
        assert [len(g.game) for g in log.groups] == [0, 4, 0], [g.game for g in log.groups]

    def test_trace_result(self) -> None:
        """a call whose result differs is named with its field"""
        self.base = with_trace(BASE)
        b = self.base.replace("frac=1 ", "frac=0.5 ")
        verdict, out = self.run_diff(b)
        assert verdict == "DIFFERENT", out
        assert out[0] == "DIFFERENT gi trace.frac: 1 in A, 0.5 in B, frame 7", out
        verdict, out = self.run_diff(b, "changed gi?trace?frac # x" + chr(10))
        assert verdict == "EXPECTED", out

    def test_trace_order(self) -> None:
        """calls in another order are one difference, the first call that differs"""
        self.base = with_trace(BASE)
        swapped = self.base.replace(TRACE[1] + chr(10) + TRACE[2], TRACE[2] + chr(10) + TRACE[1])
        assert swapped != self.base
        verdict, out = self.run_diff(swapped)
        assert verdict == "DIFFERENT", out
        assert out[0] == "DIFFERENT game order: gi trace #2 in A, gi pointcontents #2 in B, frame 7", out
        assert out[1].startswith("verdict:"), out  # no field differs, only the order

    def test_trace_normalised(self) -> None:
        """the normalised log keeps the trace lines"""
        log = self.log("a.svrec", with_trace(BASE))
        assert [g.game for g in cldiff.normalised(log).groups] == [g.game for g in log.groups]
        assert cldiff.normalised(log).groups[1].game == TRACE

    def test_other_kind_refused(self) -> None:
        with self.assertRaises(SystemExit):
            self.log("x.svrec", "svrec 2\n")


if __name__ == "__main__":
    unittest.main(verbosity=2)
