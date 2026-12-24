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

The scene is the walk (the script above) or a fight: every client and 200 movers in one room, each client shooting (a
temporary entity, a sound and a projectile that glides for a second), as libkpnp's lab scene `fight`. The clients state
the engine's limits or the lab's. The scene's statistics are the scene's, not what was sent: they are read from the
server's view of the world (the entities each spawned client should see, the entities the game changed in a server
frame, the events the game made), so that the two protocols give the same figures and the lab's join pairs them.
What the protocols did with the budget is reported beside: for each client the bytes a second sent against the rate it
stated, and what the server held back (KPNP: the time paced; protocol 32: the frames its rate suppressed, and the
messages that overflowed). With --stepbacks the scripted KPNP clients count the step-backs and gaps of the hold-back
(svkpnp.c), which are written to stepbacks.txt; the timed run leaves it off, so that the KPNP side does no work the
other has not.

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
import twinstats

SCHEMA = "kpnp-lab/1"
SCENE, MIXED_SCENE = "twin_walk", "twin_mixed"  # the walk's case scene name; the half and half play's
# the fight's: the names libkpnp's lab files give the scene at each set of limits (the join pairs by them)
FIGHT_SCENES = {"engine": "fight-engine", "lab": "fight"}
FIGHT_MIXED_SCENE = "twin_fight_mixed"
LIMITS_RATE = {"engine": 40000, "lab": 1000000}  # the rate a KPNP client states, bytes a second (the engine's: its rate
# at its default); a protocol 32 client asks for svscenes.RATE, as the engine does
FIGHT_MOVERS, FIGHT_POOL = 200, 6  # the movers, and the projectile entities each client uses in turn
FIGHT_SHOT_MS, FIGHT_SHOT_LIFE = 500, 10  # a client's shots apart (at least), and a projectile's life, server frames
FIGHT_LEG_MSEC = 600  # a client walks out and back in legs of this length
SV_LINE_LIMIT = 8000  # the sv lines the stub game takes (it stops a scenario at 8192): fewer shots when more are needed
SHOT_LINES = 5  # the sv lines of a shot: temporary entity, sound, projectile's spawn, glide and removal
EVENT_VERBS = ("sound", "psound", "tent", "te")  # the sv lines that make an event every client sees
# a step-back of more than this many origin units is one a player sees (one snapshot of walking is 30)
STEPBACK_VISIBLE = 8
GAP_MOST = 16  # the snapshots an entity may be absent and be counted as a gap when it comes back (svkpnp.c)
DELAYED_FROM, DELAYED_DATAGRAMS = 300, 4000  # the datagrams of a client the option --delay covers (after its sign-on)
CLOCK_TICKS = 100  # the jiffies a second of /proc/stat (Linux counts in 1/100 s)
LOAD_LIMIT = 0.05  # the share of the machine other work may take beside a timed repeat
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
PHASES = (("s.tick", ("kpnp_tick_sum",)), ("s.snap", ("send_kpnp_sum", "send_p32_sum")))

WAKE_LINE = re.compile(r"^wake (\d+) msec=(\d+)")
DATAGRAM = re.compile(r"^(in|out|kin|kout) (\d+) .*?\blen=(\d+)")
FRAME_LINE = re.compile(r"^frame (\d+) time=(\d+)")
ENTITY_LINE = re.compile(r"^([ex]) (\d+)")  # an entity in use (e) or no longer (x)
CLIENT_LINE = re.compile(r"^cl (\d+) state=(\w+)")
CONSOLE_LINE = re.compile(r'^con ".*?(msg|datagram) overflowed for (\S+?)(?:\\n)?"')
BACK_LINE = re.compile(r"^(stepback|gap) e=(\d+) dist=([0-9.]+) snaps=(\d+) player=(\d) at=(\d+)")
COUNTED_LINE = re.compile(
    r"^counted stepbacks=(\d+) step_snaps=(\d+) step_players=(\d+) gaps=(\d+) gap_players=(\d+) snaps=(\d+) "
    r"based=(\d+) old_based=(\d+) held=(\d+)"
)
KPNP_LINE = re.compile(r'^kpnp (\d+) "(\S+)(?: (.*))?"$')
SNAP_ENTS = re.compile(r"\bents=(\d+)")


@dataclass
class Run:
    """one play of a script: which clients were KPNP, and the window the figures are of"""

    clients: int
    kpnp: frozenset[int]  # the scripted clients that ask for KPNP
    steady_from: int  # milliseconds of the virtual clock
    steady_to: int
    seconds: float = 0.0  # the play's real time
    events: dict[int, int] = field(default_factory=dict)  # the events the game makes in a server frame, by frame
    rate: int = 0  # the rate the clients state, bytes a second
    present_ms: list[int] = field(default_factory=list)  # the milliseconds each client is in the game
    stepbacks: bool = False  # the scripted KPNP clients count step-backs and gaps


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
    sent_visible: list[int] = field(default_factory=list)  # the entities KPNP snapshots held (what was sent)
    sent_events: list[int] = field(default_factory=list)  # the events between one KPNP snapshot and the next
    made_events: int = 0  # the events the game made in the steady window, one to each frame
    got_events: int = 0  # the events the KPNP clients were given in it
    overflows: dict[str, int] = field(default_factory=dict)  # protocol 32: messages that overflowed, by client name
    backs: list[tuple[str, int, float, int, int]] = field(
        default_factory=list
    )  # (stepback or gap, client, dist, snaps, player)
    counted: dict[int, tuple[int, ...]] = field(default_factory=dict)  # a client's totals at its end
    held: list[dict[str, float]] = field(default_factory=list)  # what the server held back from each client (read_held)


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
        self.in_use: set[int] = set()
        self.spawned: set[int] = set()  # the slots of the clients in the game
        self.frame = -1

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
            self.in_frame, self.changes, self.frame = True, 0, int(m[1])
            if self.last_frame >= 0 and self.steady():
                self.f.frame_ms.append(int(m[2]) - self.last_frame)
            self.last_frame = int(m[2])
        elif m := ENTITY_LINE.match(line):
            self.entity(m[1], int(m[2]))
        elif line.startswith("c ") and self.in_frame:
            self.in_frame = False
            if self.steady():
                self.end_frame()
        elif m := CLIENT_LINE.match(line):
            self.client_state(int(m[1]), m[2])
        else:
            self.other(line)

    def other(self, line: str) -> None:
        """a line of a KPNP client's library, or of the server's console"""
        if m := KPNP_LINE.match(line):
            self.kpnp(int(m[1]), m[2], m[3] or "")
        elif m := CONSOLE_LINE.match(line):
            self.f.overflows[m[2]] = self.f.overflows.get(m[2], 0) + 1

    def entity(self, kind: str, number: int) -> None:
        """an entity of the server's frame that is in use (e) or is no longer (x)"""
        if kind == "x":
            self.in_use.discard(number)
        else:
            self.in_use.add(number)
            self.changes += self.in_frame

    def client_state(self, slot: int, state: str) -> None:
        """the server's record of a client: whether it is in the game"""
        if state == "spawned":
            self.spawned.add(slot)
            self.f.slots.add(slot)
        else:
            self.spawned.discard(slot)

    def end_frame(self) -> None:
        """the end of a server frame in the steady window: the scene's statistics of it, as the server has the world. A
        client should see every entity in use but its own; the game made the events its script makes in the frame"""
        self.f.changes.append(self.changes)
        for slot in sorted(self.spawned):
            self.f.visible.append(len(self.in_use) - (slot in self.in_use))
        made = self.run.events.get(self.frame, 0)
        self.f.events.append(made)
        self.f.made_events += made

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
                    self.f.sent_visible.append(int(m[1]))
                if client in self.last_snap:
                    self.f.sent_events.append(self.events.get(client, 0))
                    self.f.snap_us.append((self.now - self.last_snap[client]) * 1000)
            self.last_snap[client] = self.now
            self.events[client] = 0
        elif word in ("event", "legacy"):
            self.events[client] = self.events.get(client, 0) + 1
            self.f.got_events += self.steady()
        elif m := BACK_LINE.match(f"{word} {rest}"):
            self.f.backs.append((m[1], client, float(m[3]), int(m[4]), int(m[5])))
        elif m := COUNTED_LINE.match(f"{word} {rest}"):
            self.f.counted[client] = tuple(int(x) for x in m.groups())


def read_held(folder: Path) -> list[dict[str, float]]:
    """what the server held back from each client, from the close lines of the play's structured log: a KPNP client's
    time paced (paced_ms) and its bytes and seconds, a protocol 32 client's frames the rate suppressed (rate_suppressed)
    and its bytes and frames"""
    out = []
    for ev, keys in twinstats.read_events(folder):
        if (ev == "kpnp.closed" and "client" in keys) or (ev == "client.closed" and keys.get("protocol") == "32"):
            out.append(
                {
                    k: float(v)
                    for k, v in keys.items()
                    if k in ("paced_ms", "rate_suppressed", "bytes_sent", "seconds", "frames_sent")
                    and re.fullmatch(r"[0-9.]+", v)
                }
                | {"kpnp": float(ev == "kpnp.closed")}
            )
    return out


def read_windows(folder: Path) -> list[dict[str, float]]:
    """the server's perf.window events from the play's structured log (last-run.log): their numbers by name"""
    return [
        {k: float(v) for k, v in keys.items() if re.fullmatch(r"-?[0-9.]+", v)}
        for ev, keys in twinstats.read_events(folder)
        if ev == "perf.window"
    ]


# ---- the script ----


def events_by_frame(s: svscenes.Scenario) -> dict[int, int]:
    """the events the game makes in each server frame of the script: the sounds and temporary entities all see"""
    out: dict[int, int] = {}
    for frame, line in s.sv_lines:
        if line.split()[2] in EVENT_VERBS:
            out[frame] = out.get(frame, 0) + 1
    return out


def join_times(rng: random.Random, clients: int) -> list[int]:
    return [JOIN_FROM + JOIN_STEP * i + rng.randrange(JOIN_JITTER) for i in range(clients)]


def walk_script(clients: int, kpnp: frozenset[int], seed: int, a: argparse.Namespace) -> svscenes.Scenario:
    """Clients join a quarter of a second apart (with a seeded shift), each walks one of four ways for twenty
    seconds, and they leave in turn. The game spawns sixty entities in the near room, glides twenty of them, spawns and
    removes some while the clients are in, and plays sounds from entities and at positions. The seed makes the joins,
    the ways, the sounds and the entities' positions; which clients ask for KPNP changes nothing else."""
    rng = random.Random(seed)  # noqa: S311
    s = svscenes.Scenario(" ".join((walk_script.__doc__ or "").split()), 0)
    s.maxclients = max(2, clients)  # (one place would make the server a single-player one, with no KPNP)
    s.set("sv_kpnp", "1" if kpnp else "0")
    joins = join_times(rng, clients)
    kinds = [rng.randrange(4) for _ in range(clients)]
    for i in range(clients):
        c = s.client(
            joins[i], joins[-1] + PLAY_MSEC + LEAVE_STEP * i, options=client_options(a, kpnp=i + 1 in kpnp, s=s)
        )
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


def client_options(a: argparse.Namespace, *, kpnp: bool, s: svscenes.Scenario) -> tuple[str, ...]:
    """a scripted client's options: for KPNP, the limits it states and whether it counts step-backs"""
    if not kpnp:
        return ()
    limits = ("lab",) if a.limits == "lab" else (f"rate={LIMITS_RATE[a.limits]}",)
    return ("kpnp", *limits, *((f"stepbacks={s.maxclients}",) if a.stepbacks else ()))


def fight_walk(c: svscenes.Client, kind: int, until: int) -> None:
    """a client's short walk out and back along one of four lines, so that it stays in the room"""
    yaw = 45 * kind
    svscenes.walk(c, [(FIGHT_LEG_MSEC, yaw, 40, 0, 0), (FIGHT_LEG_MSEC, yaw + 180, 40, 0, 0)], until)


def shot_period(clients: int) -> int:
    """the time between one client's shots, in milliseconds: FIGHT_SHOT_MS, or more (a whole number of server frames)
    when the stub game could not hold the sv lines of that many shots (the movers' spawns and glides take the rest)"""
    room = SV_LINE_LIMIT - 2 * FIGHT_MOVERS
    period = FIGHT_SHOT_MS
    while clients * -(-PLAY_MSEC // period) * SHOT_LINES > room:
        period += 100
    return period


def fight_script(clients: int, kpnp: frozenset[int], seed: int, a: argparse.Namespace) -> svscenes.Scenario:
    """Clients join a quarter of a second apart (with a seeded shift) and walk short legs in one room for twenty
    seconds. The game spawns two hundred movers in the same room that glide all the while, so that every client sees
    them all, and each client shoots every half second at a seeded offset: a temporary entity and a sound at the
    shooter, and a projectile that glides for a second and goes. The seed makes the joins, the ways, the movers and the
    offsets; which clients ask for KPNP changes nothing else."""
    rng = random.Random(seed)  # noqa: S311
    s = svscenes.Scenario(" ".join((fight_script.__doc__ or "").split()), 0)
    s.maxclients = max(2, clients)
    s.set("sv_kpnp", "1" if kpnp else "0")
    joins = join_times(rng, clients)
    kinds = [rng.randrange(4) for _ in range(clients)]
    for i in range(clients):
        c = s.client(
            joins[i],
            joins[-1] + PLAY_MSEC + LEAVE_STEP * i,
            options=client_options(a, kpnp=i + 1 in kpnp, s=s),
        )
        fight_walk(c, kinds[i], PLAY_MSEC)
    s.end = -(-(joins[-1] + PLAY_MSEC + LEAVE_STEP * clients + 1500) // 1000) * 1000
    first, late = s.first, joins[-1] // 100 + 10
    for i in range(FIGHT_MOVERS):
        model = (svscenes.BOX, svscenes.BALL, svscenes.CUBE)[i % 3]
        s.sv(0, "spawn", first + i, model, 24 + rng.randrange(300), 24 + rng.randrange(180), rng.randrange(40))
        move = (rng.choice((-1, 1)) * rng.randrange(1, 4), rng.choice((-1, 1)) * rng.randrange(0, 3), 0)
        s.sv(20, "glide", first + i, *move, 0, rng.randrange(8), 0, 200)
    period = shot_period(clients) // 100  # server frames
    pool = first + FIGHT_MOVERS
    for i in range(clients):
        at, number = late + rng.randrange(period), 0
        while at < late + PLAY_MSEC // 100:
            where = (128 + rng.randrange(-40, 40), 128 + rng.randrange(-40, 40), 32)
            s.sv(at, "tent", "all", *where)
            s.sv(at, "psound", *where, 0, "gen/beep.wav", 1, 1)
            shot = pool + i * FIGHT_POOL + number % FIGHT_POOL
            s.sv(at, "spawn", shot, svscenes.BALL, *where)
            s.sv(at + 1, "glide", shot, rng.choice((-1, 1)) * 12, rng.choice((-1, 1)) * 12, 0, 0, 0, 0, FIGHT_SHOT_LIFE)
            s.sv(at + FIGHT_SHOT_LIFE, "remove", shot)
            at, number = at + period, number + 1
    return s


def script(clients: int, kpnp: frozenset[int], seed: int, a: argparse.Namespace) -> svscenes.Scenario:
    """the scene's script (--scene)"""
    s = (fight_script if a.scene == "fight" else walk_script)(clients, kpnp, seed, a)
    for i in range(clients if a.delay else 0):  # (a slow link: the base of a snapshot is older)
        s.net(f"delay c2s {i + 1} {DELAYED_FROM}..{DELAYED_DATAGRAMS} by {a.delay}")
    return s


def scene_name(a: argparse.Namespace, *, mixed: bool) -> str:
    """the case's scene name: the walk's, or the fight's as libkpnp's lab files name it at these limits"""
    if a.scene == "fight":
        return FIGHT_MIXED_SCENE if mixed else FIGHT_SCENES[a.limits]
    return MIXED_SCENE if mixed else SCENE


def play_run(a: argparse.Namespace, clients: int, kpnp: frozenset[int], folder: Path) -> tuple[Run, Figures] | None:
    """one play of the seeded script with the clients in kpnp over KPNP: its figures, or None when the play failed or
    was not what was asked for (a client that never reached the game, a KPNP client the server did not accept, or a
    protocol 32 client it did)"""
    s = script(clients, kpnp, a.seed, a)
    folder.mkdir(parents=True, exist_ok=True)
    for file, text in s.files(SCENE).items():
        (folder / file).write_text(text, newline="\n")
    run = Run(clients, kpnp, max(c.join for c in s.clients) + STEADY_AFTER, min(c.leave for c in s.clients))
    run.events = events_by_frame(s)
    run.rate = LIMITS_RATE[a.limits] if a.scene == "fight" and kpnp else svscenes.RATE
    run.present_ms = [c.leave - c.join for c in s.clients]
    run.stepbacks = a.stepbacks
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
    f.windows = read_windows(folder)
    f.held = read_held(folder)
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
    that reads 0 in every window (not measured)"""
    if not f.frame_ms or not f.host_ms:
        return None
    per_host = f.host_ms / statistics.median(f.frame_ms)  # server frames in one host frame
    values: list[int] = []
    for w in f.windows:
        frames = w.get("frames", 0)
        if frames < MIN_FRAMES:
            continue
        ms = sum(w.get(f"{k}_ms", 0) for k in keys)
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
    scene: str  # the case's scene name
    runs: list[tuple[Run, Figures]] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)
    loads: list[float | None] = field(default_factory=list)  # the share of the machine other work took beside each play

    @property
    def name(self) -> str:
        return f"{self.scene}_{self.clients}_{self.protocol}"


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
        "scene": c.scene,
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
    if f.frame_ms:  # (the scene's: the spacing of the server's frames, which both protocols are sent at)
        out["snap_usec"] = int(statistics.median(f.frame_ms) * 1000)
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


def pct(values: list[float], p: int) -> float:
    """the value at the nearest rank p percent of the way up (0 for none)"""
    v = sorted(values)
    return v[min(len(v) - 1, max(0, -(-p * len(v) // 100) - 1))] if v else 0.0


def spread(values: list[float]) -> str:
    """median, 90th percentile and most of values, as text"""
    return f"median {pct(values, 50):.1f}, p90 {pct(values, 90):.1f}, most {max(values, default=0):.1f}"


def evidence(c: Case) -> dict[str, Any]:
    """whether the play reached the budget: each client's bytes a second in the steady window against the rate it
    stated, and what the server held back (KPNP: the time paced; protocol 32: the frames its rate suppressed and the
    messages that overflowed). A case that held nothing back did not exercise the hold-back"""
    run, f = c.runs[0]
    us = (run.steady_to - run.steady_from) * 1000
    got = f.counts.get(("s2c", "steady"), {})
    per_second = [got.get(n, [0, 0])[1] * 1000000 / us for n in range(1, run.clients + 1)]
    paced = [h.get("paced_ms", 0) for h in f.held if h.get("kpnp")]
    suppressed = [h.get("rate_suppressed", 0) for h in f.held if not h.get("kpnp")]
    out: dict[str, Any] = {
        "stated_rate": run.rate,
        "bytes_per_second": per_second,
        "share_of_rate": [x / run.rate for x in per_second],
        "paced_ms": paced,
        "rate_suppressed": suppressed,
        "overflowed": sum(f.overflows.values()),
    }
    out["exercised"] = any(paced) or any(suppressed) or bool(f.overflows)
    return out


def evidence_text(c: Case) -> str:
    e = evidence(c)
    share = [100 * x for x in e["share_of_rate"]]
    line = f"{c.name}: bytes a second sent to a client against its rate {e['stated_rate']}: {spread(share)} %"
    if e["paced_ms"]:
        paced = sum(1 for x in e["paced_ms"] if x)
        line += f"; KPNP time paced (ms): {spread(e['paced_ms'])}, {paced} of {len(e['paced_ms'])} clients"
    if e["rate_suppressed"]:
        line += f"; protocol 32 frames suppressed by the rate: {spread(e['rate_suppressed'])}"
    if c.protocol != "kpnp" or e["overflowed"]:
        line += f"; messages that overflowed: {e['overflowed']}"
    return f"{line}; hold-back {'exercised' if e['exercised'] else 'NOT exercised'}"


def back_figures(c: Case, kind: str) -> dict[str, Any]:
    """the step-backs (kind stepback) or gaps (gap) the scripted KPNP clients of the case's first play counted: their
    number and how often for each client-minute, the distance (origin units) and how many snapshots each lasted, how
    many
    were of a player, and how many a player would see (more than STEPBACK_VISIBLE units)"""
    run, f = c.runs[0]
    rows = [(d, n, pl) for k, _, d, n, pl in f.backs if k == kind]
    minutes = sum(run.present_ms[i - 1] for i in run.kpnp) / 60000
    dist, snaps = [d for d, _, _ in rows], [float(n) for _, n, _ in rows]
    return {
        "count": len(rows),
        "per_client_minute": len(rows) / minutes if minutes else 0.0,
        "visible": sum(1 for d in dist if d > STEPBACK_VISIBLE),
        "players": sum(pl for _, _, pl in rows),
        "distance": {"median": pct(dist, 50), "p90": pct(dist, 90), "most": max(dist, default=0.0)},
        "snapshots": {"median": pct(snaps, 50), "p90": pct(snaps, 90), "most": max(snaps, default=0.0)},
        "client_minutes": minutes,
    }


def stepback_text(cases: list[Case]) -> str:
    """the step-backs and gaps of each case with KPNP clients, with the evidence that its budget was reached"""
    lines = [
        "step-backs: an entity a snapshot shows at its base's row after the snapshot before showed it elsewhere;",
        (
            "gaps: an entity the snapshot before showed, absent from one whose base did not hold it, back within "
            f"{GAP_MOST} snapshots; visible: a distance over {STEPBACK_VISIBLE} origin units."
        ),
        "Every figure is from the case's first play.",
    ]
    for c in cases:
        if not c.runs or c.protocol == "p32":
            continue
        e = evidence(c)
        lines.append("")
        lines.append(
            evidence_text(c)
            if e["exercised"]
            else evidence_text(c) + ": hold-back not exercised, no count is a measure"
        )
        for kind, name in (("stepback", "step-backs"), ("gap", "gaps")):
            b = back_figures(c, kind)
            lines.append(
                f"  {name}: {b['count']} in {b['client_minutes']:.1f} client-minutes "
                f"({b['per_client_minute']:.2f} a client-minute), "
                f"{b['visible']} visible, {b['players']} of players; distance {b['distance']['median']:.1f} / "
                f"{b['distance']['p90']:.1f} / {b['distance']['most']:.1f} (median / p90 / most); lasted "
                f"{b['snapshots']['median']:.0f} / {b['snapshots']['p90']:.0f} / {b['snapshots']['most']:.0f} snapshots"
            )
        _, f = c.runs[0]
        mine = [sum(v[i] for v in f.counted.values()) for i in (0, 3, 5, 6, 7, 8)]
        lines.append(
            f"  clients' own totals at their end ({len(f.counted)} clients): {mine[0]} step-backs, {mine[1]} gaps, "
            f"{mine[2]} snapshots, {mine[3]} with a base, {mine[4]} with a base older than the snapshot before, "
            f"{mine[5]} entity rows that are their base's"
        )
    return "\n".join(lines)


def cpu_seconds() -> tuple[float, float, float] | None:
    """(the machine's busy and total processor seconds so far, this process's children's), or None where /proc has no
    figure"""
    try:
        parts = Path("/proc/stat").read_text().splitlines()[0].split()[1:]
        jiffies = [int(x) for x in parts]
    except (OSError, ValueError, IndexError):
        return None
    tick = CLOCK_TICKS
    total = sum(jiffies[:8]) / tick  # (user nice system idle iowait irq softirq steal)
    busy = total - (jiffies[3] + jiffies[4]) / tick
    own = os.times()
    return busy, total, own.children_user + own.children_system


def load_beside(before: tuple[float, float, float] | None, after: tuple[float, float, float] | None) -> float | None:
    """the share of the machine that work other than this process's children took between two readings"""
    if not before or not after or after[1] <= before[1]:
        return None
    return max(0.0, ((after[0] - before[0]) - (after[2] - before[2])) / (after[1] - before[1]))


def timed_play(a: argparse.Namespace, c: Case, kpnp: frozenset[int], folder: Path) -> tuple[Run, Figures] | None:
    """a play of the case, run again (up to --requiet times) while other work took more than LOAD_LIMIT of the machine
    beside it; the share beside the play that is kept is in the case's loads"""
    got = None
    for attempt in range(a.requiet + 1):
        before = cpu_seconds()
        got = play_run(a, c.clients, kpnp, folder)
        beside = load_beside(before, cpu_seconds())
        if beside is not None and beside > LOAD_LIMIT and attempt < a.requiet and got:
            c.notes.append(f"{folder.name}: other work took {beside:.0%} of the machine: run again")
            continue
        c.loads.append(beside)
        break
    return got


def build_cases(a: argparse.Namespace, out: Path) -> list[Case]:
    """every case: all KPNP and all protocol 32 at each client count, repeated, and one half and half play"""
    cases: list[Case] = []
    for n in a.clients:
        for protocol, kpnp in (("kpnp", frozenset(range(1, n + 1))), ("p32", frozenset[int]())):
            c = Case(n, protocol, scene_name(a, mixed=False))
            for r in range(a.repeats):
                if got := timed_play(a, c, kpnp, out / f"n{n}_{protocol}_r{r + 1}"):
                    c.runs.append(got)
            if len(c.runs) < a.repeats:
                c.notes.append(f"{a.repeats - len(c.runs)} of {a.repeats} plays failed")
            if any(f.counts != c.runs[0][1].counts for _, f in c.runs[1:]):
                c.notes.append("the plays gave different datagrams: the first one's are written")
            cases.append(c)
    n = max(a.clients)
    if n >= 2:  # noqa: PLR2004
        c = Case(
            n, "mixed", scene_name(a, mixed=True)
        )  # every other client asks for KPNP, so that both have each way of walking
        if got := timed_play(a, c, frozenset(range(1, n + 1, 2)), out / f"n{n}_mixed"):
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
    """the machine as the platform tells: os (as libkpnp's lab writes it, so that its join sees one machine), cpu and
    ram where /proc has them, and the logical processors"""
    m: dict[str, object] = {"os": f"{platform.system()} {platform.release()} {platform.version()}"}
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
    p.add_argument("--scene", default="walk", choices=("walk", "fight"))
    p.add_argument("--limits", default="engine", choices=("lab", "engine"))
    p.add_argument("--stepbacks", action="store_true")
    p.add_argument("--requiet", type=int, default=0)
    p.add_argument(
        "--delay", type=int, default=0, help="milliseconds each client's datagrams to the server are delayed"
    )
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
    run = run_json(a)
    pairs = [c for c in done if c.protocol != "mixed"]
    (out / "twin.json").write_text(
        json.dumps({"schema": SCHEMA, "run": run, "cases": [case_json(c) for c in pairs]}, indent=1) + "\n"
    )
    if mixed := [
        c for c in done if c.protocol == "mixed"
    ]:  # (a case no other pairs with: a file of its own, so that the lab's join has none to refuse)
        (out / "twin-mixed.json").write_text(
            json.dumps({"schema": SCHEMA, "run": run, "cases": [case_json(c) for c in mixed]}, indent=1) + "\n"
        )
    head = [f"scene {a.scene}, limits {a.limits}, seed {a.seed}, {a.repeats} repeat(s)"]
    if a.scene == "fight" and (period := shot_period(max(a.clients))) > FIGHT_SHOT_MS:
        head.append(
            f"shots: every {period} ms at {max(a.clients)} clients, not {FIGHT_SHOT_MS} (sv lines: {SV_LINE_LIMIT})"
        )
    text = "\n".join([*head, table(cases), "", *mark(cases), "", *notes(done), *(evidence_text(c) for c in done)])
    (out / "twin.txt").write_text(text + "\n")
    if a.stepbacks:
        (out / "stepbacks.txt").write_text(stepback_text(done) + "\n")
    extra = {
        c.name: {
            "evidence": evidence(c),
            **(
                {"stepbacks": back_figures(c, "stepback"), "gaps": back_figures(c, "gap")}
                if a.stepbacks and c.protocol != "p32"
                else {}
            ),
        }
        for c in done
    }
    (out / "extra.json").write_text(json.dumps(extra, indent=1) + "\n")
    print(text)
    if a.stepbacks:
        print()
        print(stepback_text(done))
    print(f"svtwin: {len(done)} cases in {time.monotonic() - start:.0f} s: {out / 'twin.json'}")
    return 0 if len(done) == len(cases) else 1


def notes(cases: list[Case]) -> list[str]:
    """what the plays' figures leave out: the scene as the clients were sent it, and the load beside each play"""
    out = []
    for c in cases:
        _, f = c.runs[0]
        if f.sent_visible or f.sent_events:
            out.append(
                f"note: {c.name}: KPNP snapshots held {spread([float(x) for x in f.sent_visible])} entities, "
                f"the server's view {spread([float(x) for x in f.visible])}; {f.got_events} events given to the "
                f"clients, {f.made_events} made (each given to every client, so about "
                f"{f.made_events * len(c.runs[0][0].kpnp)})"
            )
        if shown := [x for x in c.loads if x is not None]:
            out.append(f"note: {c.name}: other work beside the plays, share of the machine: {max(shown):.1%} at most")
    return out


if __name__ == "__main__":
    sys.exit(main())
