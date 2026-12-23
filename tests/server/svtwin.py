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
"""svtwin.py: the twin runs of the server scenario host: the same scripted play at N clients over protocol 32 and over
KPNP, and what each cost (tests/README.md, "The twin runs").

For each client count, svtwin builds one seeded script (the clients' joins and moves, the game's entities and sounds)
and plays it with all clients over KPNP and with all over protocol 32, several times each, and once with half the
clients of each. The scenarios are made in memory with svscenes.py's helpers and written to the output folder; none is
a registered scenario and none has a hash. From each play's logs svtwin reads the datagrams and bytes each way, the
server's send time by phase and the scene's own statistics, and writes them as one kpnp-lab/1 file (the libkpnp
repository's tests/perf/lab/results-schema.md, side `engine`) and as a table of text.

A figure the play does not give is left out of the file, never written as 0. The play's clock is virtual and every play
of one script gives the same datagrams, so the byte, datagram and scene figures are the first play's (a repeat that
differs is said); only the times of the server's phases are of real time, and those are taken over all repeats."""

import argparse
import json
import os
import platform
import random
import re
import statistics
import subprocess
import sys
import time
import uuid
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import svplay
import svscenes

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))
import play

SCHEMA = "kpnp-lab/1"
SCENE, MIXED_SCENE = "twin_walk", "twin_mixed"  # the case's scene name; the half and half play's
STEADY_AFTER = 2000  # milliseconds after the last client joined that the steady window opens
JOIN_FROM, JOIN_STEP, JOIN_JITTER = 500, 250, 100  # the first join, the step between joins and the seeded shift (ms)
PLAY_MSEC = 20000  # how long each client plays after the last one joined
LEAVE_STEP = 50  # the step between the clients' leaves (ms)
ENTITIES, GLIDING, SPAWNED_LATER, SOUNDS = 60, 20, 10, 12  # the game's entities, those that glide, those spawned later
TICK_USEC = 100000  # the server's frame, 10 a second
PERF_WINDOW = "0.05"  # the seconds of a perf.window (real time; a whole play takes a fraction of a second)
MIN_FRAMES = 10  # a perf.window of fewer host frames (the first, which holds the start-up) is left out
DEFAULT_CLIENTS, DEFAULT_REPEATS, DEFAULT_SEED = "2", 1, 1
MARK_LIMIT = 0.05  # a scene statistic that differs between the two protocols by more is marked, as the lab's join
WIRE_OVERHEAD = 28  # an IPv4 and a UDP header, bytes
STATS = ("changes_per_frame", "visible_per_snapshot", "events_per_snapshot")
# the server's phases in the lab's names: the KPNP tick, and the send of snapshots (KPNP's per-connection send,
# protocol 32's frame write and transmit; a play with both has both), each with the perf.window members that hold it
PHASES = (("s.tick", ("kpnp_tick",)), ("s.snap", ("send_kpnp_sum", "send_p32_sum")))

WAKE_LINE = re.compile(r"^wake (\d+) msec=(\d+)")
DATAGRAM = re.compile(r"^(in|out|kin|kout) (\d+) .*?\blen=(\d+)")
FRAME_LINE = re.compile(r"^frame (\d+) time=(\d+)")
KPNP_LINE = re.compile(r'^kpnp (\d+) "(\S+)(?: (.*))?"$')
SNAP_ENTS = re.compile(r"\bents=(\d+)")
SPAWNED = re.compile(r"^cl (\d+) state=spawned")  # the slot of a client in the game
KEYVAL = re.compile(r"(\w+)=(\"[^\"]*\"|\S+)")


@dataclass
class Run:
    """one play of a script: which clients were KPNP, and the window the figures are of"""

    clients: int
    kpnp: frozenset[int]  # the scripted clients that ask for KPNP
    steady_from: int  # milliseconds of the virtual clock
    steady_to: int
    seconds: float = 0.0  # the play's real time


@dataclass
class Figures:
    """what one play's logs gave"""

    # (way, window): client: [datagrams, bytes]
    counts: dict[tuple[str, str], dict[int, list[int]]] = field(default_factory=dict)
    by_protocol: dict[str, dict[str, int]] = field(default_factory=dict)  # protocol: datagrams and bytes each way
    changes: list[int] = field(default_factory=list)  # the entities written in each server frame of the steady window
    visible: list[int] = field(default_factory=list)  # the entities of each KPNP snapshot of the steady window
    events: list[int] = field(default_factory=list)  # the events between one KPNP snapshot and the next
    snap_us: list[int] = field(default_factory=list)  # the spacing of a KPNP client's snapshots
    frame_ms: list[int] = field(default_factory=list)  # the spacing of the server's frames
    host_ms: int = 0  # the virtual time of a host frame
    slots: set[int] = field(default_factory=set)  # the slots that reached the game
    accepted: set[int] = field(default_factory=set)  # the scripted clients the server accepted as KPNP clients
    windows: list[dict[str, float]] = field(default_factory=list)  # the server's perf.window events


class Reader:
    """reads a play's server log (svrec.txt) into Figures"""

    def __init__(self, run: Run) -> None:
        self.run = run
        self.f = Figures()
        self.now = 0
        self.in_frame = False
        self.changes = 0
        self.last_frame = -1
        self.last_snap: dict[int, int] = {}
        self.events: dict[int, int] = {}

    def steady(self) -> bool:
        return self.run.steady_from <= self.now <= self.run.steady_to

    def read(self, path: Path) -> Figures:
        for line in path.read_text(errors="replace").splitlines():
            self.line(line)
        return self.f

    def line(self, line: str) -> None:
        """one line of the log"""
        if m := WAKE_LINE.match(line):
            self.now, self.f.host_ms = int(m[1]), int(m[2])
        elif m := DATAGRAM.match(line):
            self.datagram(m[1], int(m[2]), int(m[3]))
        elif m := FRAME_LINE.match(line):
            self.in_frame, self.changes = True, 0
            if self.last_frame >= 0 and self.steady():
                self.f.frame_ms.append(int(m[2]) - self.last_frame)
            self.last_frame = int(m[2])
        elif line.startswith("e ") and self.in_frame:
            self.changes += 1
        elif line.startswith("c ") and self.in_frame:
            self.in_frame = False
            if self.steady():
                self.f.changes.append(self.changes)
        elif m := SPAWNED.match(line):
            self.f.slots.add(int(m[1]))
        elif m := KPNP_LINE.match(line):
            self.kpnp(int(m[1]), m[2], m[3] or "")

    def datagram(self, kind: str, client: int, length: int) -> None:
        """a datagram the server read or sent: in the run's figures, and the steady window's if it falls in it"""
        way = "s2c" if kind in ("out", "kout") else "c2s"
        for window in ("run", "steady"):
            if window == "run" or self.steady():
                per = self.f.counts.setdefault((way, window), {}).setdefault(client, [0, 0])
                per[0] += 1
                per[1] += length
        both = self.f.by_protocol.setdefault("kpnp" if kind.startswith("k") else "p32", {})
        for key, n in ((f"{way}_datagrams", 1), (f"{way}_bytes", length)):
            both[key] = both.get(key, 0) + n

    def kpnp(self, client: int, word: str, rest: str) -> None:
        """a line of a KPNP client's library: that it was accepted, and its snapshots and events"""
        if word == "accepted":
            self.f.accepted.add(client)
        elif word == "snap":
            if self.steady():
                if m := SNAP_ENTS.search(rest):
                    self.f.visible.append(int(m[1]))
                if client in self.last_snap:
                    self.f.events.append(self.events.get(client, 0))
                    self.f.snap_us.append((self.now - self.last_snap[client]) * 1000)
            self.last_snap[client] = self.now
            self.events[client] = 0
        elif word in ("event", "legacy"):
            self.events[client] = self.events.get(client, 0) + 1


def read_windows(home: Path) -> list[dict[str, float]]:
    """the server's perf.window events from the play's structured log (last-run.log): their numbers by name"""
    found = sorted(home.rglob("last-run.log"))
    out: list[dict[str, float]] = []
    for line in found[0].read_text(errors="replace").splitlines() if found else []:
        words = {k: v.strip('"') for k, v in KEYVAL.findall(line)}
        if words.get("ev") == "perf.window":
            out.append({k: float(v) for k, v in words.items() if re.fullmatch(r"-?[0-9.]+", v)})
    return out


# ---- the script ----


def script(clients: int, kpnp: frozenset[int], seed: int) -> svscenes.Scenario:
    """Clients join a quarter of a second apart (with a seeded shift), each walks one of four ways for twenty
    seconds, and they leave in turn. The game spawns sixty entities in the near room, glides twenty of them, spawns and
    removes some while the clients are in, and plays sounds from entities and at positions. The seed makes the joins,
    the ways, the sounds and the entities' positions; which clients ask for KPNP changes nothing else."""
    rng = random.Random(seed)  # noqa: S311
    s = svscenes.Scenario(" ".join((script.__doc__ or "").split()), 0)
    s.maxclients = max(2, clients)  # (one place would make the server a single-player one, with no KPNP)
    s.set("sv_kpnp", "1" if kpnp else "0")
    joins = [JOIN_FROM + JOIN_STEP * i + rng.randrange(JOIN_JITTER) for i in range(clients)]
    kinds = [rng.randrange(4) for _ in range(clients)]
    for i in range(clients):
        c = s.client(joins[i], joins[-1] + PLAY_MSEC + LEAVE_STEP * i, options=("kpnp",) if i + 1 in kpnp else ())
        svscenes.round_walk(c, kinds[i], PLAY_MSEC)
    s.end = -(-(joins[-1] + PLAY_MSEC + LEAVE_STEP * clients + 1500) // 1000) * 1000
    first, late = s.first, joins[-1] // 100 + 10  # (the server's frames are 100 milliseconds)
    for i in range(ENTITIES):
        model = (svscenes.BOX, svscenes.BALL, svscenes.CUBE)[i % 3]
        s.sv(0, "spawn", first + i, model, 24 + rng.randrange(300), 24 + rng.randrange(180), rng.randrange(40))
    for i in range(GLIDING):
        s.sv(20, "glide", first + i, rng.choice((-1, 1)) * rng.randrange(1, 4), 0, 0, 0, rng.randrange(8), 0, 200)
    for i in range(SPAWNED_LATER):
        at = late + i * 40
        s.sv(at, "spawn", first + ENTITIES + i, svscenes.BALL, 40 + rng.randrange(260), 40 + rng.randrange(140), 16)
        s.sv(at + 60 + rng.randrange(60), "remove", first + ENTITIES + i)
    for _ in range(SOUNDS):
        at = rng.randrange(late + 10, s.end // 100 - 30)
        if rng.randrange(2):
            s.sv(at, "sound", first + rng.randrange(ENTITIES), 1, "gen/beep.wav", 1, 1, 0)
        else:
            s.sv(at, "psound", 40 + rng.randrange(260), 40 + rng.randrange(140), 24, 0, "gen/beep.wav", 1, 1)
    return s


def play_run(a: argparse.Namespace, clients: int, kpnp: frozenset[int], folder: Path) -> tuple[Run, Figures] | None:
    """one play of the seeded script with the clients in kpnp over KPNP: its figures, or None when the play failed or
    was not what was asked for (a client that never reached the game, a KPNP client the server did not accept, or a
    protocol 32 client it did)"""
    s = script(clients, kpnp, a.seed)
    folder.mkdir(parents=True, exist_ok=True)
    for file, text in s.files(SCENE).items():
        (folder / file).write_text(text, newline="\n")
    run = Run(clients, kpnp, max(c.join for c in s.clients) + STEADY_AFTER, min(c.leave for c in s.clients))
    code, run.seconds = svplay.play_scenario(
        a.kphost,
        a.game,
        folder / f"{SCENE}.txt",
        a.wake,
        folder,
        trace=False,
        settings=[["perf_window", a.perf_window]],
    )
    if code:
        print(f"svtwin: {folder.name}: the play failed (see {folder / 'console.log'})")
        return None
    f = Reader(run).read(folder / "svrec.txt")
    f.windows = read_windows(folder / "home")
    if len(f.slots) < clients or f.accepted != set(kpnp):
        print(f"svtwin: {folder.name}: {len(f.slots)} of {clients} in the game, KPNP accepted {sorted(f.accepted)}")
        return None
    return run, f


# ---- figures ----


def summary(values: list[int]) -> dict[str, int]:
    """n, sum, min, median, p90, p99, max of integer values (nearest rank)"""
    v = sorted(values)
    n = len(v)

    def rank(p: int) -> int:
        return v[min(n - 1, max(0, -(-p * n // 100) - 1))]

    return {"n": n, "sum": sum(v), "min": v[0], "median": rank(50), "p90": rank(90), "p99": rank(99), "max": v[-1]}


def summary_clients(per_client: dict[int, int]) -> dict[str, int]:
    """the summary over clients, with the one that had the most"""
    s = summary(list(per_client.values()))
    s["worst_client"] = max(per_client, key=lambda c: (per_client[c], -c))
    return s


def way_figures(f: Figures, run: Run, way: str, window: str) -> tuple[dict[str, object], dict[str, object]]:
    """the bytes and the datagrams of one way in one window (members of the schema's `bytes` and `datagrams`)"""
    got = f.counts.get((way, window), {})
    clients = {c: got.get(c, [0, 0]) for c in range(1, run.clients + 1)}
    total_d, total_b = sum(v[0] for v in clients.values()), sum(v[1] for v in clients.values())
    if window != "steady":
        return {"total": total_b}, {"total": total_d}
    us = (run.steady_to - run.steady_from) * 1000

    def rate(value: int) -> int:
        return value * 1000000 // us

    return (
        {
            "total": total_b,
            "per_second": summary_clients({c: rate(v[1]) for c, v in clients.items()}),
            "wire_per_second": summary_clients({c: rate(v[1] + WIRE_OVERHEAD * v[0]) for c, v in clients.items()}),
        },
        {
            "total": total_d,
            "per_second": summary_clients({c: rate(v[0]) for c, v in clients.items()}),
            "window_us": us * run.clients,
            "clients": run.clients,
        },
    )


def phase_values(f: Figures, keys: tuple[str, ...]) -> list[int] | None:
    """a server phase's time for a server frame, in nanoseconds, one value for each perf.window of the play (the
    window's sum over the server frames it held), or None when the play gave no figure: no usable window, or a figure
    that reads 0 in every window (the KPNP tick is a mean for a host frame to two decimals, which a host frame of a
    millisecond rounds to 0: not measured)"""
    if not f.frame_ms or not f.host_ms:
        return None
    per_host = f.host_ms / statistics.median(f.frame_ms)  # server frames in one host frame
    values: list[int] = []
    for w in f.windows:
        frames = w.get("frames", 0)
        if frames < MIN_FRAMES:
            continue
        ms = sum(w.get("kpnp_tick_ms", 0) * frames if k == "kpnp_tick" else w.get(f"{k}_ms", 0) for k in keys)
        values.append(round(ms * 1000000 / (frames * per_host)))
    return values if any(values) else None


def timed(per_repeat: list[list[int]]) -> dict[str, object]:
    """a phase's TIMED member: per_tick_ns is the summary over the windows of every repeat; the medians and p99s are
    each repeat's"""
    medians = [statistics.median_low(r) for r in per_repeat]
    return {
        "per_tick_ns": summary([v for r in per_repeat for v in r]),
        "calls": sum(len(r) for r in per_repeat),
        "repeat_medians": medians,
        "repeat_p99s": [summary(r)["p99"] for r in per_repeat],
        "spread": max(medians) - min(medians),
    }


# ---- the cases ----


@dataclass
class Case:
    """the plays of one script at one client count and one protocol (or the mix)"""

    clients: int
    protocol: str  # kpnp, p32 or mixed
    runs: list[tuple[Run, Figures]] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)

    @property
    def name(self) -> str:
        return f"{MIXED_SCENE if self.protocol == 'mixed' else SCENE}_{self.clients}_{self.protocol}"


def server_cpu(c: Case) -> dict[str, object]:
    """the case's cpu.server: each phase over the plays, and the total of the phases"""
    out: dict[str, object] = {}
    sums: list[list[int]] = []
    for name, keys in PHASES:
        if per_repeat := [v for _, f in c.runs if (v := phase_values(f, keys))]:
            out[name] = timed(per_repeat)
    for _, f in c.runs:
        if parts := [v for _, keys in PHASES if (v := phase_values(f, keys))]:
            sums.append([sum(w) for w in zip(*parts, strict=False)])
    if out:
        out["total"] = {k: v for k, v in timed(sums).items() if k != "calls"}
    return out


def scene_stats(f: Figures) -> dict[str, dict[str, int]]:
    """the scene's statistics of one play; a statistic the play gave no values of is left out"""
    got = {"changes_per_frame": f.changes, "visible_per_snapshot": f.visible, "events_per_snapshot": f.events}
    return {k: summary(v) for k, v in got.items() if v}


def case_json(c: Case) -> dict[str, Any]:
    """the case in kpnp-lab/1. A half and half play has no protocol of its own to name: it is written as `kpnp`, in the
    scene twin_mixed, which no other case shares, so that no join pairs it, and says how its clients divide."""
    run, f = c.runs[0]
    us = (run.steady_to - run.steady_from) * 1000
    sent: dict[str, dict[str, Any]] = {"bytes": {}, "datagrams": {}}
    for way in ("s2c", "c2s"):
        parts = {w: way_figures(f, run, way, w) for w in ("steady", "run")}
        sent["bytes"][way] = {w: p[0] for w, p in parts.items()}
        sent["datagrams"][way] = {w: p[1] for w, p in parts.items()}
    out: dict[str, Any] = {
        "scene": MIXED_SCENE if c.protocol == "mixed" else SCENE,
        "scene_source": "synthetic",
        "clients": c.clients,
        "protocol": "p32" if c.protocol == "p32" else "kpnp",
        "link_name": "clean",
        "seconds": us // 1000000,
        "tick_usec": TICK_USEC,
        "steady_from_us": run.steady_from * 1000,
        "steady_us": us,
        **sent,
    }
    if f.snap_us or f.frame_ms:
        out["snap_usec"] = int(statistics.median(f.snap_us) if f.snap_us else statistics.median(f.frame_ms) * 1000)
    if stats := scene_stats(f):
        out["scene_stats"] = stats
    if c.protocol == "mixed":
        out["clients_by_protocol"] = {"kpnp": len(run.kpnp), "p32": run.clients - len(run.kpnp)}
        out["by_protocol"] = f.by_protocol
    if cpu := server_cpu(c):
        out["cpu"] = {"server": cpu}
    return out


def mark(cases: list[Case]) -> list[str]:
    """what the lab's join would refuse in the pairs (all KPNP and all protocol 32 at one client count): a scene
    statistic that differs by more than 5 %, or that one side has no figure for"""
    out: list[str] = []
    by = {(c.clients, c.protocol): scene_stats(c.runs[0][1]) for c in cases if c.runs}
    for (n, protocol), k in sorted(by.items()):
        if protocol != "kpnp" or (n, "p32") not in by:
            continue
        for name in STATS:
            a, b = k.get(name), by[(n, "p32")].get(name)
            if not a or not b:
                out.append(f"N={n}: {name}: no figure on {'protocol 32' if a else 'KPNP' if b else 'either side'}")
                continue
            top = max(a["median"], b["median"])
            if top and abs(a["median"] - b["median"]) / top > MARK_LIMIT:
                out.append(f"N={n}: {name}: median {a['median']} against {b['median']}: more than 5 % apart")
    return out


def table(cases: list[Case]) -> str:
    """the cases as text, one line each: the medians over the clients of the steady window, and the server's times"""
    head = ["case", "s2c B/s", "c2s B/s", "s2c dg/s", "c2s dg/s", "tick us", "snap us", "chg/fr", "vis/snap", "ev/snap"]
    rows = [head]
    for c in cases:
        if not c.runs:
            rows.append([c.name, "no play"])
            continue
        j = case_json(c)
        cpu = j.get("cpu", {}).get("server", {})
        stats = j.get("scene_stats", {})
        rate = [j[k][w]["steady"]["per_second"]["median"] for k in ("bytes", "datagrams") for w in ("s2c", "c2s")]
        times = [round(cpu[p]["per_tick_ns"]["median"] / 1000, 1) if p in cpu else "-" for p in ("s.tick", "s.snap")]
        rows.append([c.name, *rate, *times, *(stats[s]["median"] if s in stats else "-" for s in STATS)])
    lines = ["".join(f"{x!s:<{26 if i == 0 else 10}}" for i, x in enumerate(r)).rstrip() for r in rows]
    lines.extend(f"note: {c.name}: {n}" for c in cases for n in c.notes)
    return "\n".join(lines)


def build_cases(a: argparse.Namespace, out: Path) -> list[Case]:
    """every case: all KPNP and all protocol 32 at each client count, repeated, and one half and half play"""
    cases: list[Case] = []
    for n in a.clients:
        for protocol, kpnp in (("kpnp", frozenset(range(1, n + 1))), ("p32", frozenset[int]())):
            c = Case(n, protocol)
            for r in range(a.repeats):
                if got := play_run(a, n, kpnp, out / f"n{n}_{protocol}_r{r + 1}"):
                    c.runs.append(got)
            if len(c.runs) < a.repeats:
                c.notes.append(f"{a.repeats - len(c.runs)} of {a.repeats} plays failed")
            if any(f.counts != c.runs[0][1].counts for _, f in c.runs[1:]):
                c.notes.append("the plays gave different datagrams: the first one's are written")
            cases.append(c)
    n = max(a.clients)
    if n >= 2:  # noqa: PLR2004
        c = Case(n, "mixed")  # every other client asks for KPNP, so that both have each way of walking
        if got := play_run(a, n, frozenset(range(1, n + 1, 2)), out / f"n{n}_mixed"):
            c.runs.append(got)
        cases.append(c)
    return cases


# ---- the file ----


def git(*args: str) -> str:
    return subprocess.run(  # noqa: S603
        ["git", "-C", str(play.REPO), *args],  # noqa: S607
        capture_output=True,
        text=True,
        check=True,
    ).stdout.strip()


def cmake_value(cache: str, key: str) -> str:
    m = re.search(rf"^{key}:\w+=(.*)$", cache, re.MULTILINE)
    return m[1].strip() if m else ""


def machine() -> dict[str, object]:
    """the machine as the platform tells: os, cpu and ram where /proc has them, and the logical processors"""
    m: dict[str, object] = {"os": platform.platform()}
    if os.cpu_count():
        m["threads"] = os.cpu_count()
    try:
        lines = Path("/proc/cpuinfo").read_text().splitlines() + Path("/proc/meminfo").read_text().splitlines()
    except OSError:
        return m
    for line in lines:
        if line.startswith("model name") and "cpu" not in m:
            m["cpu"] = line.split(":", 1)[1].strip()
        elif line.startswith("MemTotal"):
            m["ram_mb"] = int(line.split()[1]) // 1024
    return m


def run_json(a: argparse.Namespace) -> dict[str, object]:
    """the file's run block: what the harness knows of the build and the machine, and no more"""
    host = Path(a.kphost).resolve()
    info: dict[str, object] = {"side": "engine", "repeats": a.repeats, "warmup": 0}
    info["started"] = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    info["session_id"] = uuid.uuid4().hex[:16]
    try:
        info["commit"] = git("rev-parse", "--short", "HEAD")
        info["dirty"] = bool(git("status", "--porcelain", "--untracked-files=no"))
    except (OSError, subprocess.CalledProcessError):
        pass
    if cache_file := next((p / "CMakeCache.txt" for p in host.parents if (p / "CMakeCache.txt").exists()), None):
        cache = cache_file.read_text()
        info["preset"] = cache_file.parent.name
        build_type = cmake_value(cache, "CMAKE_BUILD_TYPE")
        flags = [cmake_value(cache, "CMAKE_C_FLAGS"), cmake_value(cache, f"CMAKE_C_FLAGS_{build_type.upper()}")]
        found = {
            "compiler": Path(cmake_value(cache, "CMAKE_C_COMPILER")).name,
            "build_type": build_type,
            "c_flags": " ".join(x for x in flags if x),
        }
        info.update({k: v for k, v in found.items() if v})
    head = host.read_bytes()[:5]
    if head[:4] == b"\x7fELF":
        info["pointer_bits"] = 64 if head[4] == 2 else 32  # noqa: PLR2004
    info["machine"] = machine()
    return info


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--kphost", required=True, help="the test host")
    p.add_argument("--game", required=True, help="the game folder")
    p.add_argument("--out", required=True, help="the folder for the runs and their figures")
    p.add_argument("--clients", default=DEFAULT_CLIENTS, help="the client counts, such as 1,4,16")
    p.add_argument("--repeats", type=int, default=DEFAULT_REPEATS, help="plays of each all-KPNP and all-p32 case")
    p.add_argument("--seed", type=int, default=DEFAULT_SEED, help="the script's seed")
    p.add_argument("--wake", default="every", choices=svplay.WAKES)
    p.add_argument("--perf-window", default=PERF_WINDOW, help="the seconds of the server's perf windows (real time)")
    a = p.parse_args()
    a.clients = [int(x) for x in a.clients.split(",")]
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    cases = build_cases(a, out)
    done = [c for c in cases if c.runs]
    if not done:
        print("svtwin: no play gave figures")
        return 1
    result = {"schema": SCHEMA, "run": run_json(a), "cases": [case_json(c) for c in done]}
    (out / "twin.json").write_text(json.dumps(result, indent=1) + "\n")
    text = "\n".join([table(cases), "", *mark(cases)])
    (out / "twin.txt").write_text(text + "\n")
    print(text)
    print(f"svtwin: {len(done)} cases in {time.monotonic() - start:.0f} s: {out / 'twin.json'}")
    return 0 if len(done) == len(cases) else 1


if __name__ == "__main__":
    sys.exit(main())
