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
"""cldiff.py: compares two client-state logs (clrec 1, written by kphost --clrec) field by field.

    cldiff.py A.clrec B.clrec [--rules FILE] [--limit N]

The logs are lined up by server frame (the frames between two `c` lines, by server frame number and, after a map
change, by how often the number came before), entities by number. Each difference has a key: `field e.renderfx2`,
`field ps.fov`, `field base.modelindex`, `field frame.delta`, `cs 33`, `pkt len`, `out angles`, `event print`,
`tick view_org`, ... Verdicts, as for the game-state logs:

  SAME       the same lines in every frame
  TINY       the state and the events are the same; only tick lines differ (what the client computes in floating
             point from the state, and the renderer calls it makes)
  EXPECTED   every difference of the state or the events matches a rule
  DIFFERENT  the state or the events differ: the first frame, entity and field are reported
  MISSING    a log is missing or holds no frames

Rules file: one rule per line, "KIND KEY # reason"; KIND is only-a, only-b, changed or any; KEY is a difference's key,
with * and ? as wildcards. A rule without a reason is refused; a rule that matches nothing is reported as stale.

Also the hashes of a log (`state_hashes`), which the clhash files hold: q (every state line), ev (the events), ticks
(the tick lines) and 16 bits per ten frames of state and events.
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import sys
from dataclasses import dataclass, field
from pathlib import Path

HEADER = "clrec 1"
EVENTS = ("print", "layout", "inv")
DATAGRAMS = ("pkt", "out")
BLOCK = 10  # frames per block hash


@dataclass
class Group:
    """the lines from the end of one server frame to the end of the next (or to the end of the log)"""

    frame: int | None  # its server frame number, None for the lines after the last frame
    state: list[str] = field(default_factory=list)
    events: list[str] = field(default_factory=list)
    ticks: list[str] = field(default_factory=list)


@dataclass
class Log:
    host: str = ""
    groups: list[Group] = field(default_factory=list)

    @property
    def frames(self) -> int:
        return sum(1 for g in self.groups if g.frame is not None)


def read_log(path: Path) -> Log:
    """reads a log; refuses one of another kind or version"""
    log = Log()
    group = Group(None)
    with path.open(encoding="latin-1") as f:
        first = f.readline().rstrip("\n")
        if first != HEADER:
            msg = f"{path}: not a client-state log ({HEADER!r} expected, {first!r} found)"
            raise SystemExit(msg)
        for raw in f:
            line = raw.rstrip("\n")
            tag = line.split(" ", 1)[0]
            if tag == "host":
                log.host = line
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


def state_hashes(log: Log) -> dict[str, str]:
    """q, ev and ticks: the first 16 hex digits of the SHA-256 of the state, event and tick lines; blocks: the first
    4 hex digits of the SHA-256 of the state and event lines of each ten frames"""
    blocks = []
    for i in range(0, len(log.groups), BLOCK):
        part = log.groups[i : i + BLOCK]
        blocks.append(sha_lines([x for g in part for x in g.state + g.events], 4))
    return {
        "frames": str(log.frames),
        "q": sha_lines([x for g in log.groups for x in g.state], 16),
        "ev": sha_lines([x for g in log.groups for x in g.events], 16),
        "ticks": sha_lines([x for g in log.groups for x in g.ticks], 16),
        "blocks": "".join(blocks),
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


class State:
    """the client's state as the log rebuilds it: configstrings, baselines, layout and inventory, the frame, the
    player state, the entities of the frame (each with the fields it was last written with)"""

    def __init__(self) -> None:
        self.values: dict[str, str] = {}  # "cs 33", "base 12.origin", "ps.fov", "frame.delta", "e 12.origin"...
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
        elif tag in ("base", "frame", "ps", "inv"):
            prefix = {"base": f"base {args[0]}.", "frame": "frame.", "ps": "ps.", "inv": "inv "}[tag]
            if tag == "frame":
                self.values["frame.number"] = args[0]
            for k, v in fields(args).items():
                self.values[prefix + k] = v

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

    def matches(self, d: Diff) -> bool:
        return (self.kind in ("any", d.kind)) and fnmatch.fnmatchcase(d.key, self.key)


def rule_key(where: str) -> str:
    """the key a rule names: entity and baseline numbers left out ("e 12.origin" is "field e.origin")"""
    head, _, name = where.partition(".")
    tag = head.split(" ")[0]
    if tag in ("e", "base"):
        return f"field {tag}.{name}" if name else f"entity {tag}"
    if tag in ("ps", "frame"):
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
    def __init__(self) -> None:
        self.diffs: dict[str, Diff] = {}
        self.frames = 0
        self.a, self.b = State(), State()  # the states the two logs rebuild
        self.equal = True  # they were equal after the last frame both logs have

    def note(self, frame: int | None, where: str, key: str, a: str | None, b: str | None) -> None:
        d = self.diffs.get(where)
        if d is None:
            va, vb = "-" if a is None else a, "-" if b is None else b
            d = self.diffs[where] = Diff(key, where, _value_kind(a, b), va, vb)
            d.first = frame
        elif d.kind != _value_kind(a, b):
            d.kind = "mixed"  # only an "any" rule covers it
        d.last = frame
        d.frames += 1

    def values(self, frame: int | None, a: dict[str, str], b: dict[str, str]) -> None:
        """a field the log never wrote for an entity, a baseline or the player state it has is 0"""
        for where in sorted(a.keys() | b.keys()):
            va, vb = _field(a, where), _field(b, where)
            if va != vb:
                self.note(frame, where, rule_key(where), va, vb)

    def lines(self, frame: int | None, tag: str, a: list[str], b: list[str]) -> None:
        """lists of lines of one kind, compared in order: the first differing field of each differing line"""
        for i in range(max(len(a), len(b))):
            la = a[i] if i < len(a) else None
            lb = b[i] if i < len(b) else None
            if la == lb:
                continue
            if la is None or lb is None:
                self.note(frame, f"{tag} lines", f"{tag} lines", la, lb)
                continue
            fa, fb = fields(split_quoted(la)), fields(split_quoted(lb))
            names = [k for k in sorted(fa.keys() | fb.keys()) if fa.get(k) != fb.get(k)]
            if names:
                for k in names:
                    self.note(frame, f"{tag} {k}", f"{tag} {k}", fa.get(k), fb.get(k))
            else:
                self.note(frame, f"{tag} text", f"{tag} text", la, lb)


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


def compare_frame(c: Comparison, frame: int | None, x: Group, y: Group) -> None:
    """compares one frame both logs have, after the frames before it"""
    for line in x.state + x.events:
        c.a.apply(line)
    for line in y.state + y.events:
        c.b.apply(line)
    if x.ticks != y.ticks:
        c.lines(frame, "tick", x.ticks, y.ticks)
    if x.state + x.events == y.state + y.events and c.equal:
        return
    snap_a, snap_b = c.a.snapshot(), c.b.snapshot()
    c.values(frame, snap_a, snap_b)
    for tag in DATAGRAMS:
        c.lines(frame, tag, _of(x.state, tag), _of(y.state, tag))
    prints = _of(x.events, "print"), _of(y.events, "print")
    if prints[0] != prints[1]:
        c.note(frame, "print", "event print", "\n".join(prints[0]), "\n".join(prints[1]))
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


def compare(a: Log, b: Log) -> Comparison:
    """compares two logs frame by frame; the state is compared in full only where the lines differ"""
    c = Comparison()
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


def read_rules(path: Path) -> list[Rule]:
    rules = []
    for n, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        body, _, reason = line.partition("#")
        parts = body.split(None, 1)
        if len(parts) != 2 or parts[0] not in ("only-a", "only-b", "changed", "any") or not reason.strip():  # noqa: PLR2004
            msg = f"{path}:{n}: a rule is 'KIND KEY # reason' (KIND: only-a, only-b, changed, any)"
            raise SystemExit(msg)
        rules.append(Rule(n, parts[0], parts[1].strip(), reason.strip()))
    return rules


def verdict(c: Comparison, rules: list[Rule]) -> str:
    for d in c.diffs.values():
        d.rule = next((r for r in rules if r.matches(d)), None)
        if d.rule:
            d.rule.used += 1
    open_diffs = [d for d in c.diffs.values() if not d.rule]
    if any(d.serious for d in open_diffs):
        return "DIFFERENT"
    if any(d.rule for d in c.diffs.values()):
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
    c = compare(a, b)
    v = verdict(c, rules)
    shown = {"DIFFERENT": 0, "EXPECTED": 0, "TINY": 0}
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
    args = p.parse_args()
    rules = read_rules(Path(args.rules)) if args.rules else []
    out: list[str] = []
    v = report(read_log(Path(args.a)), read_log(Path(args.b)), rules, args.limit, out)
    print("\n".join(out))
    return 0 if v in ("SAME", "TINY", "EXPECTED") else 1


if __name__ == "__main__":
    sys.exit(main())
