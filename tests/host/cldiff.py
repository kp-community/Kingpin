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
"""cldiff.py: compares two client-state logs (clrec 1, written by kphost --clrec) or two server logs (svrec 1,
written by kphost --svrec) field by field.

    cldiff.py A B [--rules FILE] [--limit N]

The logs are lined up by server frame (the frames between two `c` lines, by server frame number and, after a map
change, by how often the number came before), entities by number. Each difference has a key: `field e.renderfx2`,
`field ps.fov`, `field base.modelindex`, `field frame.delta`, `cs 33`, `pkt len`, `out angles`, `event print`,
`tick view_org`, ...; in a server log also `field cl.rate`, `field sv.spawncount`, and for the datagrams of each
scripted client `out len`, `in hex`, `oob out text` (the report names the client: `out 2.len`; for the bytes, the
first that differs), and for the game-interface trace `gi trace.frac`, `ge ClientThink.forwardmove` (the call, then
the field) and `game order` (the calls came in another order: the first that differs). Verdicts, as for the
game-state logs:

  SAME       the same lines in every frame
  TINY       the state and the events are the same; only tick lines differ (what the client computes in floating
             point from the state, and the renderer calls it makes)
  EXPECTED   every difference of the state or the events matches a rule
  ENCODING   a server log: datagrams differ while the state and the events do not (the server said the same thing
             another way)
  DIFFERENT  the state or the events differ: the first frame, entity and field are reported
  MISSING    a log is missing or holds no frames

Rules file: one rule per line, "KIND KEY # reason"; KIND is only-a, only-b, changed or any; KEY is a difference's key,
with * and ? as wildcards. "within N KEY # reason" lets two values of a field differ by up to N (each number of a
vector), and the verdict is then EXPECTED; "within N mod M KEY # reason" takes numbers M apart as the same (angles:
mod 360). A rule without a reason is refused; a rule that matches nothing is reported as stale.

Also the hashes of a log, which the hash files hold: for a client-state log (`state_hashes`, clhash) q (every state
line), ev (the events), ticks (the tick lines) and 16 bits per ten frames of state and events; for a server log
(`server_hashes`, svhash) the same of its state and events, and of its datagrams, all of them and each client's, and
of its trace (the game-interface calls of its ge and gi lines: how many, each kind's hash, blocks of ten frames). A
client-state log's kpkt lines (a KPNP connection's datagrams) are in no hash: their lengths follow the release text the
connection's first datagram carries. A server log's version line, like its host line, is in no hash: a release does
not move them. A datagram or a console line that holds the version text (a status reply, serverinfo's output) is
hashed with the symbol <version> in its place.

With --normalise two server logs are compared with their challenges and spawn counts as symbols (`normalised`), so
what is left differs only where the server did something else.
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import math
import re
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from collections.abc import Callable, Sequence

HEADERS = ("clrec 1", "svrec 1")
EVENTS = ("print", "layout", "inv", "con", "kpnp")  # kpnp: what a scripted KPNP client's library told it
DATAGRAMS = ("pkt", "out")
WIRE = ("in", "out", "oob", "kin", "kout")  # a server log's datagrams (kin, kout: a KPNP client's)
TRACE = ("ge", "gi")  # a server log's game-interface trace: a call into the game, a call the game made
BLOCK = 10  # frames per block hash


@dataclass
class Group:
    """the lines from the end of one server frame to the end of the next (or to the end of the log)"""

    frame: int | None  # its server frame number, None for the lines after the last frame
    state: list[str] = field(default_factory=list)
    events: list[str] = field(default_factory=list)
    ticks: list[str] = field(default_factory=list)
    wire: list[str] = field(default_factory=list)  # a server log's datagrams
    game: list[str] = field(default_factory=list)  # a server log's trace lines


@dataclass
class Log:
    kind: str = "clrec"
    host: str = ""
    version: str = ""  # a server log's version line
    groups: list[Group] = field(default_factory=list)

    @property
    def frames(self) -> int:
        return sum(1 for g in self.groups if g.frame is not None)


def read_log(path: Path) -> Log:
    """reads a log; refuses one of another kind or version. A server log's wake lines are left out: they say when the
    server woke, which the wake schedule decides; its version line is kept apart, as the host line is; its ge and gi
    lines (the trace of the game interface) are kept apart from its datagrams and its state. A client-state log's kpkt
    lines (a KPNP connection's datagrams) are kept with the datagrams, out of the state."""
    group = Group(None)
    with path.open(encoding="latin-1") as f:
        first = f.readline().rstrip("\n")
        if first not in HEADERS:
            msg = f"{path}: not a client-state or server log ({' or '.join(HEADERS)} expected, {first!r} found)"
            raise SystemExit(msg)
        log = Log(first.split()[0])
        server = log.kind == "svrec"
        apart = WIRE + TRACE if server else ("kpkt",)  # the lines kept out of the state
        for raw in f:
            line = raw.rstrip("\n")
            tag = line.split(" ", 1)[0]
            if tag == "host":
                log.host = line
            elif server and tag == "version":
                log.version = line
            elif server and tag == "wake":
                continue
            elif tag in apart:
                (group.game if tag in TRACE else group.wire).append(line)
            elif tag == "tick":
                group.ticks.append(line)
            elif tag in EVENTS:
                group.events.append(line)
            else:
                group.state.append(line)
                if tag == "c":
                    group.frame = int(line.split()[1])
                    log.groups.append(group)
                    group = Group(None)
    log.groups.append(group)
    return log


def sha_lines(lines: list[str], digits: int) -> str:
    """the first digits hex digits of the SHA-256 of the lines"""
    h = hashlib.sha256()
    for line in lines:
        h.update(line.encode("latin-1") + b"\n")
    return h.hexdigest()[:digits]


def blocks_of(log: Log, part: Callable[[Group], list[str]]) -> str:
    """the first 4 hex digits of the SHA-256 of a part of each ten frames' lines"""
    return "".join(
        sha_lines([x for g in log.groups[i : i + BLOCK] for x in part(g)], 4) for i in range(0, len(log.groups), BLOCK)
    )


def wire_client(line: str) -> str:
    """the scripted client of a server log's datagram line ("in 2 ...", "oob out 2 ...")"""
    words = line.split(" ", 3)
    return words[2] if words[0] == "oob" else words[1]


def version_text(log: Log) -> str:
    """the text of a server log's version line ("" when it has none)"""
    words = split_quoted(log.version)
    return words[1].strip('"') if len(words) > 1 else ""


def server_hashes(log: Log) -> dict[str, str]:
    """a server log's hashes: of its datagrams (all, each client's as "<client>:<hash>", blocks) and of its state (q:
    the state lines, ev: the console lines, blocks of both) and of its trace (calls: how many lines, ge and gi: each
    kind's lines, game_blocks)"""
    version = version_text(log)

    def symbolic(lines: list[str]) -> list[str]:
        return [x.replace(version, "<version>") for x in lines] if version else lines

    wire = symbolic([x for g in log.groups for x in g.wire])
    events = symbolic([x for g in log.groups for x in g.events])
    trace = [x for g in log.groups for x in g.game]
    clients = sorted({wire_client(x) for x in wire}, key=int)
    return {
        "ticks": str(log.frames),
        "clients": str(len(clients)),
        "all": sha_lines(wire, 16),
        "per": ",".join(f"{n}:{sha_lines([x for x in wire if wire_client(x) == n], 16)}" for n in clients),
        "wire_blocks": blocks_of(log, lambda g: symbolic(g.wire)),
        "q": sha_lines([x for g in log.groups for x in g.state], 16),
        "ev": sha_lines(events, 16),
        "state_blocks": blocks_of(log, lambda g: g.state + symbolic(g.events)),
        "calls": str(len(trace)),
        "ge": sha_lines([x for x in trace if x.startswith("ge ")], 16),
        "gi": sha_lines([x for x in trace if x.startswith("gi ")], 16),
        "game_blocks": blocks_of(log, lambda g: g.game),
    }


# ---- a server log with its challenges and spawn counts as symbols ----

CLC_MOVE, SVC_SERVERDATA, PROTOCOL = 2, 14, 32  # qcommon/qcommon.h
# the commands the server stuffs and the client sends back with the spawn count (server/sv_user.c)
SPAWNCOUNT_TEXT = re.compile(rb"\b(configstrings|baselines|precache|begin|nextserver) (\d+)")
CONNECT = re.compile(r'^(oob in \d+ "connect \d+ \d+ )(\d+)')
CHALLENGE = re.compile(r'^oob out (\d+) "challenge (\d+)"$')
ANORMS = Path(__file__).resolve().parents[2] / "client" / "anorms.h"
MD4_SHIFTS = ((3, 7, 11, 19), (3, 5, 9, 13), (3, 9, 11, 15))
MD4_ORDER = (
    tuple(range(16)),
    tuple((i % 4) * 4 + i // 4 for i in range(16)),
    (0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15),
)
MD4_ADD = (0, 0x5A827999, 0x6ED9EBA1)


def md4(data: bytes) -> bytes:
    """MD4 (RFC 1320), as qcommon/md4.c computes it (Python's hashlib may not have it)"""

    def mix(r: int, x: int, y: int, z: int) -> int:
        if r == 0:
            return (x & y) | (~x & z)
        if r == 1:
            return (x & y) | (x & z) | (y & z)
        return x ^ y ^ z

    msg = data + b"\x80" + b"\0" * ((55 - len(data)) % 64) + struct.pack("<Q", len(data) * 8)
    state = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476]
    for off in range(0, len(msg), 64):
        words = struct.unpack("<16I", msg[off : off + 64])
        a, b, c, d = state
        for r in range(3):
            for i in range(16):
                t = (a + mix(r, b, c, d) + words[MD4_ORDER[r][i]] + MD4_ADD[r]) & 0xFFFFFFFF
                s = MD4_SHIFTS[r][i % 4]
                a, b, c, d = d, ((t << s) | (t >> (32 - s))) & 0xFFFFFFFF, b, c
        state = [(v + w) & 0xFFFFFFFF for v, w in zip(state, (a, b, c, d), strict=True)]
    return struct.pack("<4I", *state)


def _bytedirs() -> list[bytes]:
    """the engine's directions (bytedirs, from client/anorms.h): each component as a float's bytes"""
    rows = [x for x in ANORMS.read_text().splitlines() if x.startswith("{")]
    return [struct.pack("<f", float(v)) for row in rows for v in re.findall(r"-?\d+\.\d+", row)]


BYTEDIRS = _bytedirs()


def move_checksum(data: bytes, sequence: int, challenge: int) -> int:
    """a move's checksum byte over the bytes after it, from the datagram's sequence number and the client's challenge
    (COM_BlockSequenceCRCByte in qcommon/common.c)"""

    def direction(n: int) -> bytes:
        return BYTEDIRS[(n // 3) % (len(BYTEDIRS) // 3) * 3 + n % 3]

    seq0, seq1 = sequence & 0xFF, (sequence >> 8) & 0xFF
    p = direction(sequence & 0xFFFFFFFF)
    q = direction((sequence + challenge) & 0xFFFFFFFF)
    block = data[:60] + bytes((seq0 ^ p[0], p[1], seq1 ^ p[2], p[3]))
    block += bytes((seq0 ^ q[3], (challenge & 0xFF) ^ q[2], seq1 ^ q[1], ((challenge >> 7) & 0xFF) ^ q[0]))
    digest = md4(block)
    return digest[0] ^ digest[4] ^ digest[8] ^ digest[12]


def _symbols(values: list[int], letter: str) -> dict[int, str]:
    """each value's symbol (<c1>, <c2>... or <s1>...), numbered in the order the values first appear"""
    out: dict[int, str] = {}
    for v in values:
        out.setdefault(v, f"<{letter}{len(out) + 1}>")
    return out


def _move_symbol(data: bytes, words: dict[str, str], challenge: int) -> bytes:
    """the datagram's bytes with its move's checksum byte as the symbol <sum> when the byte is the one the datagram's
    sequence number and the client's challenge give; else its bytes as they are"""
    pattern = bytes((CLC_MOVE, int(words["sum"]))) + struct.pack("<i", int(words["last"]))
    at = data.rfind(pattern, 10)
    if at < 0 or move_checksum(data[at + 2 :], int(words["seq"]), challenge) != int(words["sum"]):
        return data
    return data[: at + 1] + b"<sum>" + data[at + 2 :]


def _datagram(line: str, spawncounts: dict[int, str], challenge: int | None) -> str:
    """a datagram line of a server log with the spawn counts it carries and its move's checksum byte as symbols: in
    its bytes, their length and hash, and the string commands it carries"""

    def spawncount(m: re.Match[bytes]) -> bytes:
        return m[1] + b" " + spawncounts.get(int(m[2]), m[2].decode()).encode()

    tokens = split_quoted(line)
    words = fields(tokens)
    data = bytes.fromhex(words["hex"])
    if "sum" in words and challenge is not None:
        data = _move_symbol(data, words, challenge)
        if b"<sum>" in data:
            words["sum"] = "<sum>"
    serverdata = struct.pack("<Bi", SVC_SERVERDATA, PROTOCOL)
    for value, symbol in spawncounts.items():
        data = data.replace(serverdata + struct.pack("<i", value), serverdata + symbol.encode())
    data = SPAWNCOUNT_TEXT.sub(spawncount, data)
    if "str" in words:
        words["str"] = SPAWNCOUNT_TEXT.sub(spawncount, words["str"].encode("latin-1")).decode("latin-1")
    words.update(len=str(len(data)), sha=hashlib.sha256(data).hexdigest()[:16], hex=data.hex())
    return " ".join(f"{t.split('=', 1)[0]}={words[t.split('=', 1)[0]]}" if "=" in t else t for t in tokens)


def normalised(log: Log) -> Log:
    """the server log with the challenges and the spawn counts as symbols, numbered in the order they appear: in the
    challenge replies and the connect lines, in the server's state (sv lines), and in the serverdata and the commands
    with a spawn count that the server stuffs and the clients send back. Each move's checksum byte, which depends on
    the challenge, is the symbol <sum> where it is the one the challenge gives. A datagram's length and hash are those
    of its bytes with the symbols."""
    wire = [x for g in log.groups for x in g.wire]
    state = [x for g in log.groups for x in g.state]
    challenges = _symbols([int(m[2]) for m in map(CHALLENGE.match, wire) if m], "c")
    spawncounts = _symbols([int(fields(x.split())["spawncount"]) for x in state if x.startswith("sv ")], "s")
    current: dict[str, int] = {}  # each client's challenge, from its connect line

    def wire_line(line: str) -> str:
        m = CHALLENGE.match(line)
        if m:
            return f'oob out {m[1]} "challenge {challenges[int(m[2])]}"'
        m = CONNECT.match(line)
        if m:
            current[wire_client(line)] = int(m[2])
            return m[1] + challenges.get(int(m[2]), m[2]) + line[m.end() :]
        if line.startswith(("in ", "out ")):
            return _datagram(line, spawncounts, current.get(wire_client(line)))
        return line

    def state_line(line: str) -> str:
        return re.sub(r"\bspawncount=(\d+)", lambda m: f"spawncount={spawncounts[int(m[1])]}", line)

    groups = [
        Group(
            g.frame,
            [state_line(x) for x in g.state],
            list(g.events),
            list(g.ticks),
            [wire_line(x) for x in g.wire],
            list(g.game),
        )
        for g in log.groups
    ]
    return Log(log.kind, log.host, log.version, groups)


def state_hashes(log: Log) -> dict[str, str]:
    """q, ev and ticks: the first 16 hex digits of the SHA-256 of the state, event and tick lines; blocks: the first
    4 hex digits of the SHA-256 of the state and event lines of each ten frames"""
    return {
        "frames": str(log.frames),
        "q": sha_lines([x for g in log.groups for x in g.state], 16),
        "ev": sha_lines([x for g in log.groups for x in g.events], 16),
        "ticks": sha_lines([x for g in log.groups for x in g.ticks], 16),
        "blocks": blocks_of(log, lambda g: g.state + g.events),
    }


# ---- the state a log rebuilds ----


def split_quoted(line: str) -> list[str]:
    """a line's tokens; a quoted string (with its escapes) is one token"""
    out, cur, quoted, i = [], "", False, 0
    while i < len(line):
        ch = line[i]
        if quoted and ch == "\\" and i + 1 < len(line):
            cur += line[i : i + 2]
            i += 2
            continue
        if ch == '"':
            quoted = not quoted
        if ch == " " and not quoted:
            out.append(cur)
            cur = ""
        else:
            cur += ch
        i += 1
    out.append(cur)
    return out


def fields(tokens: list[str]) -> dict[str, str]:
    return dict(t.split("=", 1) for t in tokens if "=" in t)


def _prefix(tag: str, args: list[str]) -> str:
    """the start of the keys of a line's fields: "base 12.", "frame.", "ps.", "inv "; in a server log "ps 2.", "cl 2.",
    "sv." """
    if tag == "base" or (tag in ("ps", "cl") and args and "=" not in args[0]):
        return f"{tag} {args[0]}."
    return {"frame": "frame.", "ps": "ps.", "inv": "inv ", "sv": "sv."}[tag]


class State:
    """the state as the log rebuilds it: configstrings, baselines, layout and inventory, the HUD elements and their
    slots, the frame, the player state, the entities of the frame (each with the fields it was last written with); in
    a server log also the server's own state and each client's player state and record"""

    def __init__(self) -> None:
        self.values: dict[str, str] = {}  # "cs 33", "base 12.origin", "ps.fov", "frame.delta", "cl 2.rate"...
        self.ents: dict[int, dict[str, str]] = {}  # every entity number ever written, with its fields
        self.in_frame: set[int] = set()

    def apply(self, line: str) -> None:
        t = split_quoted(line)
        tag, args = t[0], t[1:]
        if tag == "e":
            n = int(args[0])
            self.ents.setdefault(n, {}).update(fields(args[1:]))
            self.in_frame.add(n)
        elif tag == "x":
            self.in_frame.discard(int(args[0]))
        elif tag in ("cs", "layout"):
            self.values[" ".join([tag, *args[:-1]])] = args[-1]
        elif tag in ("hud", "hudslot", "hudgone"):
            self.apply_hud(tag, args)
        elif tag in ("base", "frame", "ps", "inv", "cl", "sv"):
            if tag == "frame":
                self.values["frame.number"] = args[0]
            for k, v in fields(args).items():
                self.values[_prefix(tag, args) + k] = v

    def apply_hud(self, tag: str, args: list[str]) -> None:
        """a HUD element's or a slot's fields, or an element gone with its slots"""
        if tag == "hudgone":
            for k in [k for k in self.values if k.startswith((f"hud {args[0]}.", f"hudslot {args[0]} "))]:
                del self.values[k]
            return
        head = " ".join([tag, *(a for a in args if "=" not in a)])  # "hud 7", "hudslot 7 2"
        for k, v in fields(args).items():
            self.values[f"{head}.{k}"] = v

    def snapshot(self) -> dict[str, str]:
        """every value, with the entities of the frame"""
        out = dict(self.values)
        for n in self.in_frame:
            out[f"e {n}"] = "in frame"
            for k, v in self.ents[n].items():
                out[f"e {n}.{k}"] = v
        return out


# ---- comparing ----


@dataclass
class Diff:
    key: str  # what the rules match: "field e.origin", "cs 33", "pkt len", "tick view_org"
    where: str  # the instance: "e 12.origin"
    kind: str  # only-a, only-b, changed
    a: str
    b: str
    first: int | None = None
    last: int | None = None
    frames: int = 0
    rule: Rule | None = None
    wire: bool = False  # a server log's datagram

    @property
    def serious(self) -> bool:
        return not self.key.startswith("tick ")


@dataclass
class Rule:
    line: int
    kind: str
    key: str
    reason: str
    used: int = 0
    within: float = 0.0  # a "within" rule's tolerance
    modulus: float = 0.0  # a "within N mod M" rule's M (0: no modulus)

    def matches(self, d: Diff) -> bool:
        return self.kind != "within" and self.kind in ("any", d.kind) and fnmatch.fnmatchcase(d.key, self.key)

    def holds(self, key: str, a: str | None, b: str | None) -> bool:
        """a "within" rule: two values of its key with the same count of numbers, each pair no further apart than N"""
        if self.kind != "within" or a is None or b is None or not fnmatch.fnmatchcase(key, self.key):
            return False
        va, vb = a.split(","), b.split(",")
        try:
            return len(va) == len(vb) and all(
                self.apart(float(x), float(y)) <= self.within for x, y in zip(va, vb, strict=True)
            )
        except ValueError:
            return False

    def apart(self, x: float, y: float) -> float:
        """how far apart two numbers are, the shorter way round modulo M with a "mod M" rule"""
        d = abs(x - y)
        if self.modulus:
            d %= self.modulus
            d = min(d, self.modulus - d)
        return d


def rule_key(where: str) -> str:
    """the key a rule names: entity and baseline numbers left out ("e 12.origin" is "field e.origin")"""
    head, _, name = where.partition(".")
    tag = head.split(" ")[0]
    if tag in ("e", "base"):
        return f"field {tag}.{name}" if name else f"entity {tag}"
    if tag in ("ps", "frame", "cl", "sv"):
        return f"field {tag}.{name}"
    return where


def _field(snapshot: dict[str, str], where: str) -> str | None:
    """a value of the snapshot; "0" for a field of something the snapshot holds (only changes are written, from 0)"""
    if where in snapshot:
        return snapshot[where]
    head, dot, _ = where.partition(".")
    if dot and (head in ("ps", "frame") or head in snapshot or any(k.startswith(head + ".") for k in snapshot)):
        return "0"
    return None


def _value_kind(a: str | None, b: str | None) -> str:
    if a is None:
        return "only-b"
    if b is None:
        return "only-a"
    return "changed"


class Comparison:
    def __init__(self, within: Sequence[Rule] = ()) -> None:
        self.within = [r for r in within if r.kind == "within"]  # the tolerances values() allows
        self.diffs: dict[str, Diff] = {}
        self.frames = 0
        self.a, self.b = State(), State()  # the states the two logs rebuild
        self.equal = True  # they were equal after the last frame both logs have

    def note(
        self, frame: int | None, where: str, key: str, a: str | None, b: str | None, *, wire: bool = False
    ) -> None:
        d = self.diffs.get(where)
        if d is None:
            va, vb = "-" if a is None else a, "-" if b is None else b
            d = self.diffs[where] = Diff(key, where, _value_kind(a, b), va, vb, wire=wire)
            d.first = frame
        elif d.kind != _value_kind(a, b):
            d.kind = "mixed"  # only an "any" rule covers it
        d.last = frame
        d.frames += 1

    def values(self, frame: int | None, a: dict[str, str], b: dict[str, str]) -> None:
        """a field the log never wrote for an entity, a baseline or the player state it has is 0; a pair a "within"
        rule allows is not a difference"""
        for where in sorted(a.keys() | b.keys()):
            va, vb = _field(a, where), _field(b, where)
            if va == vb:
                continue
            key = rule_key(where)
            rule = next((r for r in self.within if r.holds(key, va, vb)), None)
            if rule:
                rule.used += 1
            else:
                self.note(frame, where, key, va, vb)

    def lines(self, frame: int | None, tag: str, a: list[str], b: list[str], key: str = "") -> None:
        """lists of lines of one kind, compared in order: the differing fields of each differing line. With a key (a
        server log's datagrams of one client: tag "out 2", key "out"), the rules see the key and the report the tag."""
        where = f"{tag}." if key else f"{tag} "
        key = key or tag
        for i in range(max(len(a), len(b))):
            la = a[i] if i < len(a) else None
            lb = b[i] if i < len(b) else None
            if la == lb:
                continue
            if la is None or lb is None:
                self.note(frame, f"{where}lines", f"{key} lines", la, lb, wire=key != tag)
                continue
            fa, fb = fields(split_quoted(la)), fields(split_quoted(lb))
            names = [k for k in sorted(fa.keys() | fb.keys()) if fa.get(k) != fb.get(k)]
            for k in names:
                va, vb = fa.get(k), fb.get(k)
                if k == "hex" and va and vb:
                    va, vb = _first_byte(va, vb)
                self.note(frame, f"{where}{k}", f"{key} {k}", va, vb, wire=key != tag)
            if not names:
                self.note(frame, f"{where}text", f"{key} text", la, lb, wire=key != tag)


def _first_byte(a: str, b: str) -> tuple[str, str]:
    """two datagrams' bytes in hex, as the first byte in which they differ"""
    i = next((i for i in range(0, min(len(a), len(b)), 2) if a[i : i + 2] != b[i : i + 2]), min(len(a), len(b)))
    return f"byte {i // 2}: {a[i : i + 2] or 'end'}", f"byte {i // 2}: {b[i : i + 2] or 'end'}"


def _wire_parts(lines: list[str]) -> dict[tuple[str, str], list[str]]:
    """a server log's datagram lines by kind ("in", "out", "oob in", "oob out") and client"""
    out: dict[tuple[str, str], list[str]] = {}
    for line in lines:
        words = line.split(" ", 3)
        kind = " ".join(words[:2]) if words[0] == "oob" else words[0]
        out.setdefault((kind, wire_client(line)), []).append(line)
    return out


_Key = tuple[int | None, int]  # a frame's server frame number, and how often the number came before


def _aligned(log: Log) -> dict[_Key, Group]:
    seen: dict[int | None, int] = {}
    out = {}
    for g in log.groups:
        n = seen.get(g.frame, 0)
        seen[g.frame] = n + 1
        out[(g.frame, n)] = g
    return out


def _of(lines: list[str], tag: str) -> list[str]:
    return [s for s in lines if s.startswith(tag + " ")]


def _call(line: str) -> str:
    """a trace line's call: "gi trace", "ge ClientThink" """
    return " ".join(line.split(" ", 2)[:2])


def compare_game(c: Comparison, frame: int | None, a: list[str], b: list[str]) -> None:
    """compares one frame's trace lines: the order of the calls (the first that differs, as "ge ClientBegin #3"), then
    each call's lines in order, field by field"""
    na, nb = [_call(s) for s in a], [_call(s) for s in b]
    if na != nb:
        i = next((i for i in range(min(len(na), len(nb))) if na[i] != nb[i]), min(len(na), len(nb)))
        c.note(
            frame,
            "game order",
            "game order",
            f"{na[i]} #{i + 1}" if i < len(na) else None,
            f"{nb[i]} #{i + 1}" if i < len(nb) else None,
        )
    for name in sorted(set(na) | set(nb)):
        c.lines(frame, name, [s for s in a if _call(s) == name], [s for s in b if _call(s) == name], name)


def compare_server(c: Comparison, frame: int | None, x: Group, y: Group) -> None:
    """compares one frame's datagrams, client by client, and its trace lines"""
    if x.wire != y.wire:
        pa, pb = _wire_parts(x.wire), _wire_parts(y.wire)
        for kind, client in sorted(pa.keys() | pb.keys()):
            c.lines(frame, f"{kind} {client}", pa.get((kind, client), []), pb.get((kind, client), []), kind)
    if x.game != y.game:
        compare_game(c, frame, x.game, y.game)


def compare_frame(c: Comparison, frame: int | None, x: Group, y: Group) -> None:
    """compares one frame both logs have, after the frames before it"""
    for line in x.state + x.events:
        c.a.apply(line)
    for line in y.state + y.events:
        c.b.apply(line)
    if x.ticks != y.ticks:
        c.lines(frame, "tick", x.ticks, y.ticks)
    compare_server(c, frame, x, y)
    if x.state + x.events == y.state + y.events and c.equal:
        return
    snap_a, snap_b = c.a.snapshot(), c.b.snapshot()
    c.values(frame, snap_a, snap_b)
    for tag in DATAGRAMS:
        c.lines(frame, tag, _of(x.state, tag), _of(y.state, tag))
    for tag in ("print", "con"):
        prints = _of(x.events, tag), _of(y.events, tag)
        if prints[0] != prints[1]:
            c.note(frame, tag, f"event {tag}", "\n".join(prints[0]), "\n".join(prints[1]))
    c.equal = snap_a == snap_b


def _in_log_order(ka: list[_Key], kb: list[_Key]) -> list[_Key]:
    """the frame keys of both logs, each log's in its own order, a frame only one log has where that log has it"""
    out: list[_Key] = []
    in_b = set(kb)
    j = 0
    for key in ka:
        if key in in_b:
            while kb[j] != key:
                out.append(kb[j])
                j += 1
            j += 1
        out.append(key)
    in_a = set(ka)
    out.extend(k for k in kb[j:] if k not in in_a)
    return out


def compare(a: Log, b: Log, rules: Sequence[Rule] = ()) -> Comparison:
    """compares two logs frame by frame; the state is compared in full only where the lines differ"""
    c = Comparison(rules)
    ga, gb = _aligned(a), _aligned(b)
    for key in _in_log_order(list(ga), list(gb)):
        x, y = ga.get(key), gb.get(key)
        if x and y:
            c.frames += 1
            compare_frame(c, key[0], x, y)
            continue
        c.note(key[0], "frame", "frame", "present" if x else None, "present" if y else None)
        for g, s in ((x, c.a), (y, c.b)):
            for line in g.state + g.events if g else []:
                s.apply(line)
        c.equal = False
    return c


# ---- rules and the report ----


RULE_KINDS = ("only-a", "only-b", "changed", "any", "within")


def _tolerance(text: str) -> float | None:
    """a "within" rule's N or M: a finite number, 0 or more"""
    try:
        n = float(text)
    except ValueError:
        return None
    return n if math.isfinite(n) and n >= 0 else None


def read_rules(path: Path) -> list[Rule]:
    rules = []
    for n, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        body, _, reason = line.partition("#")
        parts = body.split(None, 1)
        within: float | None = 0.0
        modulus: float | None = 0.0
        if parts and parts[0] == "within":
            words = body.split(None, 2)
            within = _tolerance(words[1]) if len(words) == 3 else None  # noqa: PLR2004
            parts = [words[0], words[2]] if len(words) == 3 else []  # noqa: PLR2004
            if parts and parts[1].split(None, 1)[0] == "mod":
                words = parts[1].split(None, 2)
                modulus = _tolerance(words[1]) if len(words) == 3 else None  # noqa: PLR2004
                modulus = modulus or None  # mod 0 is refused
                parts = [parts[0], words[2]] if len(words) == 3 else []  # noqa: PLR2004
        if (
            len(parts) != 2  # noqa: PLR2004
            or parts[0] not in RULE_KINDS
            or within is None
            or modulus is None
            or not reason.strip()
        ):
            msg = (
                f"{path}:{n}: a rule is 'KIND KEY # reason' (KIND: only-a, only-b, changed, any) or "
                "'within N [mod M] KEY # reason'"
            )
            raise SystemExit(msg)
        rules.append(Rule(n, parts[0], parts[1].strip(), reason.strip(), within=within, modulus=modulus))
    return rules


def verdict(c: Comparison, rules: list[Rule]) -> str:
    for d in c.diffs.values():
        d.rule = next((r for r in rules if r.matches(d)), None)
        if d.rule:
            d.rule.used += 1
    open_diffs = [d for d in c.diffs.values() if not d.rule]
    serious = [d for d in open_diffs if d.serious]
    if serious and all(d.wire for d in serious):
        return "ENCODING"
    if serious:
        return "DIFFERENT"
    if any(d.rule for d in c.diffs.values()) or any(r.used for r in c.within):
        return "EXPECTED"
    if open_diffs:
        return "TINY"
    return "SAME"


def _frame_name(frame: int | None) -> str:
    """a server frame number; "end" for the lines after the last frame"""
    return "end" if frame is None else str(frame)


def _short(v: str, n: int = 60) -> str:
    return v if len(v) <= n else v[: n - 3] + "..."


def report(a: Log, b: Log, rules: list[Rule], limit: int, out: list[str]) -> str:
    """the verdict, and the differences in the order they start (at most limit of each kind)"""
    if not a.frames or not b.frames:
        out.append(f"a log holds no frames (A {a.frames}, B {b.frames})")
        return "MISSING"
    if a.version != b.version:
        out.append(f"version: {a.version} in A, {b.version} in B")
    c = compare(a, b, rules)
    v = verdict(c, rules)
    shown = {"DIFFERENT": 0, "EXPECTED": 0, "TINY": 0}  # an ENCODING verdict's differences are shown as DIFFERENT
    for d in sorted(c.diffs.values(), key=lambda d: (d.first is None, d.first or 0, d.where)):
        cls = "EXPECTED" if d.rule else ("DIFFERENT" if d.serious else "TINY")
        shown[cls] += 1
        if shown[cls] > limit:
            continue
        first, last = _frame_name(d.first), _frame_name(d.last)
        span = f"frame {first}" if first == last else f"frames {first}..{last} ({d.frames})"
        text = f"{cls} {d.where}: {_short(d.a)} in A, {_short(d.b)} in B, {span}"
        if d.rule:
            text += f" (rule line {d.rule.line}: {d.rule.reason})"
        out.append(text)
    for cls, n in shown.items():
        if n > limit:
            out.append(f"... {n - limit} more {cls}")
    out.extend(f"stale rule (line {r.line}): {r.kind} {r.key}  # {r.reason}" for r in rules if not r.used)
    out.append(f"verdict: {v} ({c.frames} frames compared)")
    return v


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("a")
    p.add_argument("b")
    p.add_argument("--rules", help="the intended differences")
    p.add_argument("--limit", type=int, default=20, help="differences shown of each kind")
    p.add_argument("--normalise", action="store_true", help="compare two server logs normalised (see above)")
    args = p.parse_args()
    rules = read_rules(Path(args.rules)) if args.rules else []
    out: list[str] = []
    logs = [read_log(Path(x)) for x in (args.a, args.b)]
    if args.normalise:
        logs = [normalised(x) for x in logs]
    v = report(logs[0], logs[1], rules, args.limit, out)
    print("\n".join(out))
    return 0 if v in ("SAME", "TINY", "EXPECTED") else 1


if __name__ == "__main__":
    sys.exit(main())
