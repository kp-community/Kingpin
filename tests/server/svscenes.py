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
"""svscenes.py: the server scenarios, each a function that writes a scenario file and its scripted clients' input files
for kphost --server (tests/README.md, "The server scenarios"). The engine's dedicated server runs with the stub game,
which plays the scenario's sv lines; the scripted clients play their input files. Each scenario sends well-formed
messages only, on the generated content."""

import hashlib
import math
import struct
import sys
import textwrap
from collections.abc import Callable
from dataclasses import dataclass, field, fields
from pathlib import Path

import svfiles
from gen import bsp
from gen import content as gencontent

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile

MAP = "gen_rooms"
MAXCLIENTS = 4
RATE = svfiles.RATE  # a client's default rate
MOVE_MSEC = 20  # the milliseconds of each move command
BOX, TWOBOX, CUBE, BALL = "models/gen/box.md2", "models/gen/twobox.mdx", "models/gen/cube.md2", "models/gen/ball.mdx"
SETTLE = 2  # the frames the server runs as a map settles: the stub game's frames count them, the server's do not
FAST = 40  # the frame rate (sv_fps) of the scenarios of a fast server
GMF_VARIABLE_FPS = 0x800  # kpded2's game feature: the game follows sv_fps
MASK_ALL = -1  # the contents masks of game/q_shared.h the collision scenario sweeps with
CONTENTS_WATER = 32
CONTENTS_MONSTER = 0x2000000
CONTENTS_DEADMONSTER = 0x4000000
MASK_PLAYERSOLID = 1 | 2 | 0x10000 | CONTENTS_MONSTER  # solid, window, player clip, monster


def short(degrees: float) -> int:
    """an angle as a move command carries it: a signed 16-bit share of a turn"""
    v = round(degrees * 65536 / 360) & 0xFFFF
    return v - 0x10000 if v >= 0x8000 else v  # noqa: PLR2004


def at(frame: int, fps: int) -> int:
    """the stub game's frame (an sv line's) at the time of its frame at 10 frames a second, on a server at fps: the
    server's frames are 1000 / fps ms long and the settling frames are not stretched (frame 2 or later)"""
    return (frame - SETTLE) * fps // 10 + SETTLE


def per(value: float, k: int) -> str:
    """a glide's step for a server k times as fast, so it goes as far in the same time (4 at 10 a second, 1 at 40)"""
    return f"{value / k:g}"


def quoted(s: str) -> str:
    """a string of an input file (rrtext.h's form)"""
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


@dataclass
class Client:
    """a scripted client: when it joins and leaves (milliseconds; leave 0: it stays), its options (the client line's
    words after the input file), its rate, and its input file's lines; a query client has oob and wait lines only; a
    local one is the server's local client (its datagrams come from the loopback)"""

    number: int
    join: int
    leave: int
    lines: list[str] = field(default_factory=list)
    rate: int | str = RATE
    options: list[str] = field(default_factory=list)
    query: bool = False
    local: bool = False
    buttons: int = field(default=0, init=False)
    ver: int = 122

    def __post_init__(self) -> None:
        if self.query:
            return
        self.info(rate=self.rate, ver=self.ver)

    def move(
        self, msec: int, *, yaw: float = 0, pitch: float = 0, fwd: int = 0, side: int = 0, up: int = 0, buttons: int = 0
    ) -> None:
        """move commands for msec milliseconds, one every MOVE_MSEC; the buttons are written once a move has pressed
        one (a move that names no field keeps its last value)"""
        cmd = f"angles={short(pitch)},{short(yaw)},0 forwardmove={fwd} sidemove={side} upmove={up}"
        if buttons or self.buttons:
            cmd += f" buttons={buttons}"
        self.buttons = buttons
        self.lines.extend([f"u {MOVE_MSEC} {cmd}"] * (msec // MOVE_MSEC))

    def impulse(self, number: int) -> None:
        """a command with an impulse (a game that logs commands, `cmdlog 1`, prints it), then one without: the other
        fields stay what the move before had"""
        self.lines.extend([f"u {MOVE_MSEC} impulse={number}", f"u {MOVE_MSEC} impulse=0"])

    def info(
        self,
        *,
        name: str = "",
        skin: str = "male_thug/001 001 001",
        rate: int | str = RATE,
        msg: int = 0,
        ver: int = 122,
    ) -> None:
        """a userinfo: the first is the one the client connects with, a later one a change (the name is botNN unless
        given; rate is a number or any text the client states; msg, when above 0, is the message level the client asks
        for; ver is the release it states)"""
        info = f"\\name\\{name or f'bot{self.number:02d}'}\\skin\\{skin}\\rate\\{rate}\\hand\\0\\fov\\90\\ver\\{ver}"
        if msg:
            info += f"\\msg\\{msg}"
        self.lines.append(f"info {quoted(info)}")

    def cmd(self, text: str) -> None:
        """a string command, sent with the next datagram"""
        self.lines.append(f"cmd {quoted(text)}")

    def gamecmd(self, text: str) -> None:
        """a string command whose word is the game library's own (not one of cmd's words; svin.c refuses a typo of
        those), sent as a client's forwarded command, over KPNP and protocol 32 alike"""
        self.lines.append(f"gamecmd {quoted(text)}")

    def wait(self, msec: int) -> None:
        """nothing is sent for msec milliseconds"""
        self.lines.append(f"wait {msec}")

    def oob(self, text: str) -> None:
        """a connectionless datagram (a query client's)"""
        self.lines.append(f"oob {quoted(text)}")

    def text(self) -> str:
        return "\n".join(["svin 1", *self.lines]) + "\n"

    @property
    def address(self) -> str:
        """the client line's address: a remote player's own, or the loopback's"""
        return "local" if self.local else f"10.0.0.{self.number}:27901"


@dataclass
class Scenario:
    """a scenario being written: the map, the settings, the clients, the operator's lines, the stub game's sv lines
    (for the first map, in the order of their frames), the expectations svplay.py checks and the files the play
    writes"""

    doc: str
    end: int
    map: str = MAP
    maxclients: int = MAXCLIENTS
    clients: list[Client] = field(default_factory=list)
    sets: list[tuple[str, str]] = field(default_factory=list)
    assets: str = ""
    ops: list[tuple[int, str]] = field(default_factory=list)
    nets: list[str] = field(default_factory=list)
    sv_lines: list[tuple[int, str]] = field(default_factory=list)
    expects: list[str] = field(default_factory=list)
    written: list[str] = field(default_factory=list)
    content: dict[str, bytes] = field(default_factory=dict)  # files written into the play's home folder (svfiles.py)

    @property
    def door(self) -> int:
        """the map's door, the entity after the clients"""
        return self.maxclients + 1

    @property
    def first(self) -> int:
        """the first entity number a scenario spawns"""
        return self.maxclients + 2

    def client(
        self,
        join: int,
        leave: int = 0,
        *,
        options: tuple[str, ...] = (),
        query: bool = False,
        rate: int | str = RATE,
        ver: int = 122,
        local: bool = False,
    ) -> Client:
        c = Client(
            len(self.clients) + 1, join, leave, rate=rate, options=list(options), query=query, ver=ver, local=local
        )
        self.clients.append(c)
        return c

    def set(self, name: str, value: str) -> None:
        """a setting on the server's command line"""
        self.sets.append((name, value))

    def sources(self, *words: str) -> None:
        """the host's asset sources (tests/loaders/assets.c) the server starts with: the words of its spec"""
        self.assets = "|".join(words)

    def op(self, time: int, command: str) -> None:
        self.ops.append((time, command))

    def net(self, line: str) -> None:
        """an impairment of one scripted client's datagrams in one direction (the net line without its first word,
        tests/README.md)"""
        self.nets.append(line)

    def sv(self, frame: int, *words: object) -> None:
        self.sv_lines.append((frame, " ".join(["sv", str(frame), *(str(w) for w in words)])))

    def expect(self, number: int, state: str, time: int) -> None:
        self.expects.append(f"expect {number} {state} at {time}")

    def expect_sent(self, number: int, text: str) -> None:
        """the server sent client number a connectionless datagram that starts with text (as the log writes it)"""
        self.expects.append(f'expect {number} sent "{text}"')

    def expect_repeated(self, number: int, text: str) -> None:
        """more than one connectionless datagram to client number starts with text, and they are all the same"""
        self.expects.append(f'expect {number} repeated "{text}"')

    def expect_sent_ends(self, number: int, text: str) -> None:
        """the server sent client number a connectionless datagram that ends with text (as the log writes it)"""
        self.expects.append(f'expect {number} sent_ends "{text}"')

    def expect_no_sent(self, number: int, text: str) -> None:
        """no connectionless datagram the server sent client number starts with text"""
        self.expects.append(f'expect {number} nosent "{text}"')

    def expect_got(self, number: int, text: str) -> None:
        """a datagram of client number's connection, sent in the game, holds text (as the log writes it)"""
        self.expects.append(f'expect {number} got "{text}"')

    def expect_no_got(self, number: int, text: str) -> None:
        """no datagram of client number's connection holds text"""
        self.expects.append(f'expect {number} nogot "{text}"')

    def expect_ge_count(self, count: int, *texts: str) -> None:
        """exactly count calls into the game, in the game-interface trace, hold every one of texts"""
        self.expects.append(f"expect ge_count {count} " + " ".join(f'"{t}"' for t in texts))

    def expect_ge_levels(self, count: int, first: int, last: int, *texts: str) -> None:
        """exactly count calls into the game hold every one of texts, among the calls from the first to the last level
        the game started (counted from 1: a level is the calls from a SpawnEntities to the next)"""
        self.expects.append(f"expect ge_levels {count} {first} {last} " + " ".join(f'"{t}"' for t in texts))

    def expect_status_ping(self, number: int, name: str, least: int, most: int) -> None:
        """the last status reply to query client number lists player name with a ping of least to most milliseconds"""
        self.expects.append(f'expect {number} status_ping "{name}" {least} {most}')

    def expect_status_rtt(self, number: int, name: str, within: int) -> None:
        """the last status reply to query client number lists player name with a ping within the given milliseconds of
        the round trip the server's kpnp.closed event for the player gives (rtt_smoothed_us)"""
        self.expects.append(f'expect {number} status_rtt "{name}" {within}')

    def expect_kpnp(self, number: int, text: str) -> None:
        """the KPNP library of client number told it something that starts with text (a kpnp line of the log)"""
        self.expects.append(f'expect {number} kpnp "{text}"')

    def expect_no_kpnp(self, number: int, text: str) -> None:
        """no kpnp line of client number starts with text"""
        self.expects.append(f'expect {number} nokpnp "{text}"')

    def expect_kpnp_count(self, number: int, text: str, count: int) -> None:
        """exactly count kpnp lines of client number start with text"""
        self.expects.append(f'expect {number} kpnp_count "{text}" {count}')

    def expect_kpnp_order(self, number: int, *texts: str) -> None:
        """kpnp lines of client number start with each of texts, in that order (others may lie between)"""
        self.expects.append(f"expect {number} kpnp_order " + " ".join(f'"{t}"' for t in texts))

    def expect_kpnp_holds(self, number: int, text: str) -> None:
        """a kpnp line of client number holds text anywhere"""
        self.expects.append(f'expect {number} kpnp_holds "{text}"')

    def expect_kpnp_reach(self, number: int, entity: int, x: int) -> None:
        """a snapshot KPNP client number read lists entity at an x of at least x units (its snap line's first
        entities)"""
        self.expects.append(f"expect {number} kpnp_reach {entity} {x}")

    def expect_kpnp_ticks(self, number: int, step: int) -> None:
        """each snapshot KPNP client number read is of the tick step after the one before"""
        self.expects.append(f"expect {number} kpnp_ticks {step}")

    def expect_file(self, *texts: str) -> None:
        """a line of the server's file list (the log's file lines, written when it changes: the server's own list,
        before the paths the protocol refuses are left out) holds every one of texts"""
        self.expects.append("expect file " + " ".join(f'"{t}"' for t in texts))

    def expect_no_file(self, *texts: str) -> None:
        """no line of the server's file list holds all of texts"""
        self.expects.append("expect no_file " + " ".join(f'"{t}"' for t in texts))

    def expect_file_count(self, count: int, *texts: str) -> None:
        """exactly count lines of the server's file list hold every one of texts"""
        self.expects.append(f"expect file_count {count} " + " ".join(f'"{t}"' for t in texts))

    def expect_file_order(self, *texts: str) -> None:
        """lines of the server's file list hold each of texts, in that order (others may lie between)"""
        self.expects.append("expect file_order " + " ".join(f'"{t}"' for t in texts))

    def expect_clean(self, number: int) -> None:
        """KPNP client number's library reported nothing that makes a play unfit: no fault of its own, no snapshot
        dropped, no class it could not hold, no fault of the library's"""
        for text in ("fault", "diag SNAP_DROPPED", "diag CANNOT_HOLD", "diag OWN_FAULT"):
            self.expect_no_kpnp(number, text)

    def expect_con(self, *texts: str) -> None:
        """the server's console printed a line with all of texts in it (as the log writes them); an error line that
        holds them is expected, not a failure of the play"""
        self.expects.append("expect con " + " ".join(f'"{t}"' for t in texts))

    def expect_no_con(self, *texts: str) -> None:
        """no line of the server's console has all of texts in it"""
        self.expects.append("expect nocon " + " ".join(f'"{t}"' for t in texts))

    def fast(self, fps: int = FAST) -> None:
        """the server runs at fps frames a second, with a stub game that follows sv_fps (GMF_VARIABLE_FPS); none of the
        server's refusals (each ends "runs at 10") may print"""
        self.set("sv_fps", str(fps))
        self.sv(0, "features", GMF_VARIABLE_FPS)
        self.expect_no_con("runs at 10")

    def expect_log(self, *texts: str) -> None:
        """an event of the server's structured log (last-run.log, from the event's name on: the server's kpnp.closed is
        there and never on the console) has all of texts in it"""
        self.expects.append("expect log " + " ".join(f'"{t}"' for t in texts))

    def expect_no_log(self, *texts: str) -> None:
        """no event of the structured log has all of texts in it"""
        self.expects.append("expect nolog " + " ".join(f'"{t}"' for t in texts))

    def expect_conn(self, number: int, *texts: str) -> None:
        """for each KPNP connection the server accepted for client number (the cid= of its answers), an event of the
        structured log holds conn= with that identifier and every one of texts"""
        self.expects.append(f"expect {number} conn " + " ".join(f'"{t}"' for t in texts))

    def expect_log_count(self, count: int, *texts: str) -> None:
        """exactly count events of the structured log have all of texts in it"""
        self.expects.append(f"expect log_count {count} " + " ".join(f'"{t}"' for t in texts))

    def expect_server_clean(self, name: str) -> None:
        """the server's event for the end of name's KPNP connection holds no snapshot or event it dropped, and no event
        of any connection holds a class or value that could not be held or a fault of the library's"""
        self.expect_log("kpnp.closed", f"client={name}", "snaps_dropped=0", "events_dropped=0")
        self.expect_server_no_fault()

    def expect_server_no_fault(self) -> None:
        """no event of any connection holds a class or value that could not be held or a fault of the library's"""
        for text in ("CANNOT_HOLD", "OWN_FAULT", "cause=fault"):
            self.expect_no_log("kpnp.closed", text)

    def expect_left(self, number: int, *, levels: bool = False) -> None:
        """KPNP client number left with its own CLOSE, which its library counted, and the server's event says so; the
        server's events of its connection (opened, signed on to the level, closed) name it by its identifier. A client
        that was sent more than one level on the connection (levels) may have had events dropped at a change (the
        library drops a row event still queued when its level ends): only its snapshots dropped or a fault fail it"""
        name = f"bot{number:02d}"
        self.expect_kpnp(number, "kpnp_stats snaps_received=")
        self.expect_kpnp(number, "closed reason=0 cause=2")
        self.expect_log("kpnp.closed", f"client={name}", "reason=finished", "cause=peer", "by_peer=1")
        self.expect_conn(number, "kpnp.open", f"client={name}", "max_entities=")
        self.expect_conn(number, "kpnp.level", f"client={name}", "reached=snapshot")
        self.expect_conn(number, "kpnp.closed", f"client={name}", "reason=finished")
        if levels:
            self.expect_log("kpnp.closed", f"client={name}", "snaps_dropped=0")
            self.expect_server_no_fault()
        else:
            self.expect_server_clean(name)

    def expect_gaps(self, number: int) -> None:
        """client number is not held to being sent a datagram in every ten server frames"""
        self.expects.append(f"expect {number} gaps")

    def expect_rate(self, number: int, rate: int, time: int) -> None:
        """the server's rate for client number is rate at that time"""
        self.expects.append(f"expect {number} rate {rate} at {time}")

    def expect_suppressed(self, number: int) -> None:
        """the server suppressed the frames to client number (its rate was too low) at some time"""
        self.expects.append(f"expect {number} suppressed")

    def file(self, path: str) -> None:
        """a file the play writes under its game folder: svplay.py requires every play to write the same bytes and
        puts their hash in the hash file"""
        self.written.append(path)

    def files(self, name: str) -> dict[str, str]:
        """the scenario file and its input files, by file name"""
        head = [f"# {line}" for line in textwrap.wrap(self.doc, 116)]
        clients = [
            " ".join(
                [
                    f"client {c.number} {c.address} {1000 + c.number} {c.join} {c.leave}",
                    f"{name}.{c.number}.txt",
                    *c.options,
                ]
            )
            for c in self.clients
        ]
        sets = [f"set {n} {v}" for n, v in self.sets]
        ops = [f"op {t} {command}" for t, command in sorted(self.ops, key=lambda o: o[0])]
        sv = [line for _, line in sorted(self.sv_lines, key=lambda t: t[0])]
        body = [
            *head,
            f"map {self.map}",
            f"set maxclients {self.maxclients}",
            *sets,
            *([f"assets {self.assets}"] if self.assets else []),
            f"end {self.end}",
            *clients,
            *ops,
            *(f"net {n}" for n in self.nets),
            *sv,
        ]
        out = {f"{name}.txt": "\n".join([*body, *self.expects, *(f"file {p}" for p in self.written)]) + "\n"}
        out.update({f"{name}.{c.number}.txt": c.text() for c in self.clients})
        return out


SCENARIOS: dict[str, Callable[[], Scenario]] = {}


def scenario(f: Callable[[], Scenario]) -> Callable[[], Scenario]:
    SCENARIOS[f.__name__] = f
    return f


def new(f: Callable[[], Scenario], end: int) -> Scenario:
    """a scenario described by the function's docstring"""
    return Scenario(" ".join((f.__doc__ or "").split()), end)


@scenario
def join_leave() -> Scenario:
    """One client asks for a challenge, connects, follows the handshake, stands for two seconds and disconnects; its
    slot goes through its zombie time and is free again."""
    s = new(join_leave, 6000)
    c = s.client(500, 3000)
    c.move(MOVE_MSEC)
    s.expect(1, "spawned", 1500)
    s.expect(1, "zombie", 3500)
    s.expect(1, "free", 6000)
    return s


@scenario
def long_scenario() -> Scenario:
    """A scenario with more lines of each kind than the host once took. Twenty set lines, the last of which names the
    server; three hundred operator lines, each an echo of its number, and one that prints the server's name; seventy
    net lines, each delaying a datagram to the client by two seconds; over eight thousand sv lines, a hundred a frame,
    that change an entity's frame; and an inventory line of fifty items, longer than 256 characters and of more than
    sixteen words. One client joins, stays for eleven and a half seconds and leaves."""
    s = new(long_scenario, 16000)
    s.client(500, 12000).move(MOVE_MSEC)
    for i in range(19):
        s.set(f"host_line{i:02d}", str(i))
    s.set("hostname", "long_scenario")
    for i in range(300):
        s.op(1000 + 10 * i, f"echo opline{i + 1}")
    s.op(4500, "hostname")
    for position in range(30, 100):
        s.net(f"delay s2c 1 {position} by 2000")
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    for i in range(8300):
        s.sv(1 + i // 100, "set", s.first, "frame", i % 4)
    s.sv(40, "inventory", *(w for item in range(1, 51) for w in (item, 100)))
    s.expect(1, "spawned", 1500)
    s.expect_con("opline300")
    s.expect_no_con("kphost: datagram")  # none of the delayed datagrams dropped (net_queue.c)
    s.expect_con("hostname", "long_scenario")
    s.expect(1, "free", 16000)
    return s


def walk(c: Client, legs: list[tuple[int, float, int, int, int]], until: int) -> None:
    """moves along the legs (milliseconds, yaw, forward, side, up), again and again, for until milliseconds"""
    time = 0
    while time < until:
        for msec, yaw, fwd, side, up in legs:
            c.move(msec, yaw=yaw, fwd=fwd, side=side, up=up)
            time += msec


def round_walk(c: Client, kind: int, until: int) -> None:
    """one of round_4's four ways of moving, for until milliseconds: along the doorway and back, along the near room,
    up and down while turning, turning on the spot"""
    if kind == 0:
        walk(c, [(2400, 0, 40, 0, 0), (2400, 180, 40, 0, 0)], until)
    elif kind == 1:
        walk(c, [(1600, 90, 30, 0, 0), (400, 0, 0, 20, 0), (1600, 270, 30, 0, 0), (400, 180, 0, 20, 0)], until)
    elif kind == 2:  # noqa: PLR2004
        for i in range(until // 1000):
            c.move(500, yaw=i * 12, fwd=30, up=40)
            c.move(500, yaw=i * 12 + 6, fwd=30, up=-40)
    else:
        for i in range(until // 500):
            c.move(500, yaw=i * 9, pitch=(i % 5) * 4 - 8)


@scenario
def round_4() -> Scenario:
    """Four clients join a second apart and move for thirty seconds: through the doorway into the far room and back,
    along the near room, up and down while turning, and turning on the spot with a chat line. The game spawns, moves
    and removes entities in both rooms and slides the door; the doorway's area portal is open, then closed for five
    seconds, while each client is sent only the entities of its own room. Each leaves in turn at the end."""
    s = new(round_4, 36000)
    clients = [s.client(500 + 1000 * i, 32000 + 250 * i) for i in range(4)]
    for i in range(3):
        round_walk(clients[i], i, 30000)
    clients[3].move(10000, yaw=0)
    clients[3].cmd("say hello from the round")
    round_walk(clients[3], 3, 20000)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.sv(0, "spawn", s.first + 1, TWOBOX, 400, 200, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(40, "glide", s.first, 0, 4, 0, 0, 10, 0, 30)
    s.sv(80, "spawn", s.first + 2, BALL, 420, 64, 16)
    s.sv(100, "portal", 1, "closed")
    s.sv(120, "glide", s.door, 0, 4, 0, 0, 0, 0, 10)
    s.sv(150, "portal", 1, "open")
    s.sv(160, "remove", s.first + 1)
    s.sv(200, "set", s.first, "frame", 2)
    s.sv(220, "glide", s.first + 2, -4, 0, 0, 0, 0, 0, 25)
    s.sv(260, "spawn", s.first + 1, CUBE, 128, 200, 8)
    s.sv(300, "remove", s.first + 2)
    for c in clients:
        s.expect(c.number, "spawned", c.join + 1000)
        s.expect(c.number, "spawned", 31000)
    s.expect(4, "free", 36000)
    return s


@scenario
def map_change() -> Scenario:
    """Two clients are in the game when the operator changes the map with gamemap (the clients are told the server is
    changing, then to reconnect, and follow the handshake again on the new spawn count) and later with map (the game
    starts again and the clients connect again from the challenge)."""
    s = new(map_change, 14000)
    for join in (500, 1000):
        c = s.client(join)
        walk(c, [(1000, 90 * join / 500, 30, 0, 0), (1000, 90 * join / 500 + 180, 30, 0, 0)], 13000)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.sv(0, "spawn", s.first + 1, BALL, 400, 200, 8)
    s.op(4000, "gamemap gen_rooms2")
    s.op(9000, "map gen_rooms")
    for t in (3000, 8000, 13000):
        s.expect(1, "spawned", t)
        s.expect(2, "spawned", t)
    return s


@scenario
def edicts_over_limit() -> Scenario:
    """The stub game allows one entity more than MAX_EDICTS, the most the server keeps a baseline for, when it first
    starts. The server refuses the game when it loads, with an error that names both numbers. The operator starts the
    map again, the game allows MAX_EDICTS this time, and a client joins it."""
    s = new(edicts_over_limit, 4000)
    s.sv(0, "edicts", 2049)
    s.op(500, f"map {MAP}")
    s.client(1500).move(MOVE_MSEC)
    s.expect_con("game allows 2049 entities, more than the protocol's 2048 (lower maxentities)")
    s.expect(1, "spawned", 2500)
    return s


@scenario
def closed_level_refusal() -> Scenario:
    """A client with the protocol of Kingpin 1.21 asks for a level of the QBSP map layout, one the original game
    cannot load. The server refuses it after its challenge with the print that names the map, and it has no
    slot."""
    s = new(closed_level_refusal, 4000)
    s.map = "gen_rooms_q"
    s.client(500).move(MOVE_MSEC)
    s.expect_sent(1, "print\\x0aThis client can't play the map gen_rooms_q over the network.")
    s.expect_con("The map gen_rooms_q can't be played by network clients: no client can join.")
    s.expect(1, "free", 3000)
    return s


@scenario
def closed_level_by_areas() -> Scenario:
    """A client with the protocol of Kingpin 1.21 asks for a level of the original map layout that has 301 areas, more
    than the original game takes and nothing else past its limits. The server refuses it as it refuses a level of the
    QBSP layout."""
    s = new(closed_level_by_areas, 4000)
    s.map = "gen_areas_i"
    s.client(500).move(MOVE_MSEC)
    s.expect_sent(1, "print\\x0aThis client can't play the map gen_areas_i over the network.")
    s.expect(1, "free", 3000)
    return s


@scenario
def open_level_by_areas() -> Scenario:
    """A client with the protocol of Kingpin 1.21 joins a level of the original map layout that has 130 areas and 256
    area portal records, the most the original game takes: the level is open, the client is let in and walks, and each
    frame carries the 32 bytes of
    area bits the protocol holds."""
    s = new(open_level_by_areas, 4000)
    s.map = "gen_areas_o"
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3000)
    s.expect(1, "spawned", 2000)
    return s


@scenario
def closed_level_by_lightmap() -> Scenario:
    """A client with the protocol of Kingpin 1.21 asks for a level of the original map layout that has a face with a
    lightmap of 31 by 28 luxels, 868, one more than the original game's renderer takes, and nothing else past its
    limits. The server refuses it as it refuses a level of the QBSP layout."""
    s = new(closed_level_by_lightmap, 4000)
    s.map = "gen_luxels_i"
    s.client(500).move(MOVE_MSEC)
    s.expect_sent(1, "print\\x0aThis client can't play the map gen_luxels_i over the network.")
    s.expect(1, "free", 3000)
    return s


@scenario
def open_level_by_lightmap() -> Scenario:
    """A client with the protocol of Kingpin 1.21 joins a level of the original map layout that has a face with a
    lightmap of 51 by 17 luxels, 867, the most the original game's renderer takes: the level is open and the client is
    let in and walks."""
    s = new(open_level_by_lightmap, 4000)
    s.map = "gen_luxels_o"
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3000)
    s.expect(1, "spawned", 2000)
    return s


@scenario
def closed_level_short_request() -> Scenario:
    """A client with a short userinfo asks for a level that is not open. The answer is the print, its text cut from the
    end to the request's length and ended by its line feed."""
    s = new(closed_level_short_request, 4000)
    s.map = "gen_rooms_q"
    c = s.client(500)
    c.lines = ["info " + quoted("\\name\\a")]
    c.move(MOVE_MSEC)
    s.expect_sent(1, "print\\x0aThis client can't play the m\\x0a")
    s.expect(1, "free", 3000)
    return s


@scenario
def closed_level_change() -> Scenario:
    """One client is in the game on an open level when the operator changes to a level of the QBSP layout (gamemap): the
    server drops it with the print and the disconnect. The operator changes back to the open level (map) and a client
    that asks then is let in."""
    s = new(closed_level_change, 14000)
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3900)
    s.client(11000).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.op(4000, "gamemap gen_rooms_q")
    s.op(9000, "map gen_rooms")
    s.expect(1, "spawned", 3000)
    s.expect(1, "zombie", 4500)
    s.expect(1, "free", 8000)
    s.expect(2, "spawned", 13000)
    return s


@scenario
def closed_level_change_quiet() -> Scenario:
    """The client that is in the game on an open level asked for chat only (msg 3) when the operator changes to a level
    of the QBSP layout: it still gets the print that says why, before the disconnect."""
    s = new(closed_level_change_quiet, 8000)
    c = s.client(500)
    c.lines = []
    c.info(msg=3)
    walk(c, [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3900)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.op(4000, "gamemap gen_rooms_q")
    s.expect(1, "spawned", 3000)
    s.expect_got(1, "This client can't play the map gen_rooms_q over the network.")
    s.expect(1, "free", 7000)
    return s


@scenario
def too_many_inline_models() -> Scenario:
    """One client is in the game when the operator starts a map of 1,024 models (the world and 1,023 inline ones, the
    most a map has), more than the protocol's 256 model numbers: the server refuses the map with an error that names
    the limit and writes nothing past its model table, and drops the client. The operator then starts the first map
    again and a client that asks is let in."""
    s = new(too_many_inline_models, 9000)
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3900)
    s.client(7000).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.op(4000, "map gen_t3_inline1024")
    s.op(6000, "map gen_rooms")
    s.expect(1, "spawned", 3000)
    s.expect_con(
        "SV_SpawnServer: map has too many inline models (1024 >= 256) for a game that does not declare wide tables"
    )
    s.expect(2, "spawned", 8500)
    return s


@scenario
def round_16() -> Scenario:
    """Sixteen clients join a quarter of a second apart and move for nine seconds, four ways, then leave in turn. The
    game spawns thirty entities in the near room and slides ten of them, spawns forty more once the clients are in,
    kills one client and brings it back, and removes the last ten."""
    s = new(round_16, 13000)
    s.maxclients = 16
    for i in range(16):
        round_walk(s.client(500 + 250 * i, 10000 + 50 * i), i % 4, 9000)
    first = s.first
    for i in range(30):
        s.sv(0, "spawn", first + i, BOX, 32 + 40 * (i % 6), 32 + 40 * (i // 6), 0)
    for i in range(10):
        s.sv(20, "glide", first + i, 0, 1, 0, 0, 6, 0, 40)
    for i in range(40):
        s.sv(30, "spawn", first + 30 + i, BALL, 24 + 28 * (i % 8), 24 + 40 * (i // 8), 16)
    s.sv(50, "damage", 1, 150, 2)
    s.sv(60, "respawn", 1)
    for i in range(30, 40):
        s.sv(70, "remove", first + 30 + i)
    for c in s.clients:
        s.expect(c.number, "spawned", 6000)
        s.expect(c.number, "spawned", 9500)
    s.expect_con("was killed by")
    s.expect(16, "free", 13000)
    return s


@scenario
def refusals() -> Scenario:
    """A server with two places refuses a third client (full) and a fourth with a wrong challenge. A client that
    connects again 1.5 seconds after it connected is ignored until it asks again; one that leaves and comes back after
    its place is free again is let in."""
    s = new(refusals, 10000)
    s.maxclients = 2
    s.client(500, 3000, options=("rejoin=6000",)).move(MOVE_MSEC)
    s.client(1000, 2000, options=("rejoin=2500",)).move(MOVE_MSEC)
    s.client(1500).move(MOVE_MSEC)
    s.client(2000, options=("challenge=wrong",)).move(MOVE_MSEC)
    s.expect_sent(3, "print\\x0aServer is full.")
    s.expect_sent(4, "print\\x0aBad challenge.")
    s.expect(1, "spawned", 2500)
    s.expect(1, "zombie", 3500)
    s.expect(1, "spawned", 8000)
    s.expect(2, "zombie", 2200)
    s.expect(2, "spawned", 8000)
    s.expect(3, "free", 9000)
    s.expect(4, "free", 9000)
    return s


@scenario
def queries() -> Scenario:
    """An address that is not a client asks the server for its status, its info (with the right and with another
    protocol version), a ping and an acknowledgement, while one player is in the game."""
    s = new(queries, 4000)
    s.client(500).move(MOVE_MSEC)
    q = s.client(2000, query=True)
    for text in ("status", "info 32", "ping", "ack", "info 31"):
        q.oob(text)
        q.wait(200)
    s.expect_sent(2, "print\\x0a")
    s.expect_sent(2, "info\\x0a")
    s.expect_sent(2, "ack")
    s.expect_con("Ping acknowledge from")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def rcon() -> Scenario:
    """An address that is not a client sends remote console lines with the right password and with a wrong one: a
    status and a say are run and answered, the wrong one is refused, and the console records each."""
    s = new(rcon, 4500)
    s.set("rcon_password", "rigpass")
    s.client(500).move(MOVE_MSEC)
    q = s.client(2000, query=True)
    q.oob("rcon rigpass status")
    q.wait(300)
    q.oob("rcon wrong status")
    q.wait(300)
    q.oob("rcon rigpass say from rcon")
    s.expect_sent(2, "print\\x0a")
    s.expect_con("Bad rcon")
    s.expect_con("Rcon from")
    s.expect_con("from rcon")
    s.expect(1, "spawned", 4000)
    return s


@scenario
def configstrings() -> Scenario:
    """The game changes the level name, a light style and the status bar while one client plays, then a general string,
    a model and a picture a frame apart as a second client connects, and empties the general string."""
    s = new(configstrings, 5000)
    s.client(500).move(MOVE_MSEC)
    s.client(2000).move(MOVE_MSEC)
    s.sv(5, "cs", "name", 0, '"Rig level"')
    s.sv(10, "cs", "light", 1, "abcdefghijklmnopqrstuvwxyz")
    s.sv(15, "cs", "statusbar", 0, '"xv 0 yb -24 num 3 1"')
    s.sv(22, "cs", "general", 3, '"general three"')
    s.sv(23, "model", CUBE)
    s.sv(24, "image", "pics/gen_back.tga")
    s.sv(30, "cs", "general", 3, '""')
    s.expect(1, "spawned", 4500)
    s.expect(2, "spawned", 4500)
    return s


@scenario
def prints_sounds_effects() -> Scenario:
    """Two clients stand in different rooms, the doorway's area portal closed. The game prints at each level, centre
    prints, sends a layout, plays sounds and spawns explosions to everyone, to the clients that can hear or see the
    point, and to one client, reliably and not."""
    s = new(prints_sounds_effects, 4500)
    s.client(500).move(MOVE_MSEC)
    s.client(800).move(MOVE_MSEC)
    near, far = (160, 64, 32), (400, 128, 32)
    s.sv(15, "player", 2)
    s.sv(15, "ps", "origin", *far)
    s.sv(15, "portal", 1, "closed")
    for level, text in enumerate(("low", "medium", "high", "chat")):
        s.sv(20, "print", level, text)
    s.sv(20, "player", 1)
    s.sv(20, "cprint", '"to client one"')
    s.sv(20, "center", '"centre one"')
    s.sv(20, "layout", '"xv 0 yv 0 string one"')
    s.sv(22, "sound", 1, 0, "gen/beep.wav", 1, 1, 0)
    s.sv(22, "psound", *far, 0, "gen/far.wav", 1, 1)
    for i, target in enumerate(("all", "phs", "pvs", "all_r", "phs_r", "pvs_r")):
        s.sv(24 + i, "tent", target, *near)
    s.sv(30, "player", 2)
    s.sv(30, "tent", "unicast", *near)
    s.sv(30, "tent", "unicast_r", *near)
    s.expect(1, "spawned", 4000)
    s.expect(2, "spawned", 4000)
    return s


def handshake_level(s: Scenario) -> None:
    """a level with as many models, pictures, general strings and entities as a real one has, so that the handshake
    takes many reliable datagrams"""
    for i in range(180):
        s.sv(0, "model", f"models/gen/hs{i:03d}.md2")
        s.sv(0, "image", f"pics/gen/hs{i:03d}.tga")
    for i in range(100):
        s.sv(0, "cs", "general", i, f'"handshake string number {i:03d}, a general string"')
    for i in range(150):
        s.sv(0, "set", 20 + i, "model", f"models/gen/hs{i:03d}.md2")
        s.sv(0, "set", 20 + i, "origin", 16 * (i % 20), 16 * (i // 20), 32)


@scenario
def handshake() -> Scenario:
    """Two clients join one after the other and follow the handshake of a level with many models, pictures, general
    strings and entities. Each writes a line with the number of reliable datagrams it was sent from its new to its
    precache and a hash of the configstrings and baselines in them, so a change to how the server paces the handshake
    shows as a count and not as other data."""
    s = new(handshake, 7000)
    handshake_level(s)
    s.client(500, options=("handshake",)).move(MOVE_MSEC)
    s.client(3500, options=("handshake",)).move(MOVE_MSEC)
    s.expect(1, "spawned", 3300)
    s.expect(2, "spawned", 6500)
    return s


def slow_handshake(f: Callable[[], Scenario], lost: int = 0) -> Scenario:
    """One client joins a level that takes several reliable datagrams over a link with a round trip of 300 ms (150 ms
    each way for the first sixty datagrams in each direction), and the datagram of the server at position lost, if any,
    is lost (a datagram that is delayed is delivered whatever else the scenario says of it). It writes the line of the
    handshake scenario."""
    s = new(f, 8000)
    for i in range(100):
        s.sv(0, "model", f"models/gen/hs{i:03d}.md2")
        s.sv(0, "image", f"pics/gen/hs{i:03d}.tga")
    for i in range(50):
        s.sv(0, "cs", "general", i, f'"handshake string number {i:03d}, a general string"')
    for i in range(80):
        s.sv(0, "set", 20 + i, "model", f"models/gen/hs{i:03d}.md2")
        s.sv(0, "set", 20 + i, "origin", 16 * (i % 20), 16 * (i // 20), 32)
    s.client(500, options=("handshake",)).move(MOVE_MSEC)
    s.net("delay c2s 1 1..60 by 150")
    if lost:
        s.net(f"delay s2c 1 1..{lost - 1} by 150")
        s.net(f"drop s2c 1 {lost}")
        s.net(f"delay s2c 1 {lost + 1}..60 by 150")
    else:
        s.net("delay s2c 1 1..60 by 150")
    return s


@scenario
def handshake_delay() -> Scenario:
    """A client joins over a link with a round trip of 300 ms and no loss. Its spawn data takes several reliable
    datagrams, and the server sends each once: nothing is sent again before its acknowledgement can have arrived."""
    s = slow_handshake(handshake_delay)
    s.expect(1, "spawned", 7000)
    return s


@scenario
def handshake_resend() -> Scenario:
    """The same join, and the fifth datagram of the server to the client, the third of its spawn data, is lost. The
    server sends it again after the round trip of the link and a margin, not after a second, so the client is in the
    game sooner."""
    s = slow_handshake(handshake_resend, 5)
    s.expect(1, "spawned", 5000)  # with the fixed second of the server it is in the game at 5400
    return s


@scenario
def handshake_cmp() -> Scenario:
    """The level of the handshake scenario, and a client that sent the connect word cmp=1 (kpded2): the server sends
    the spawn data compressed (svc_cpacket). Its line holds the same hash as the first client's of the handshake
    scenario, in fewer datagrams."""
    s = new(handshake_cmp, 7000)
    handshake_level(s)
    s.client(500, options=("handshake", "cmp")).move(MOVE_MSEC)
    s.expect(1, "spawned", 3300)
    return s


@scenario
def userinfo_commands() -> Scenario:
    """One client changes its name, its skin and its rate, says a line to all and to its team, and sends the commands
    players, score and info, which the game or the server answers; the game then stuffs a line into the client's
    command buffer."""
    s = new(userinfo_commands, 5000)
    c = s.client(500)
    s.client(700).move(MOVE_MSEC)
    c.move(1000)
    c.info(name="bot01b")
    c.move(200)
    c.info(name="bot01b", skin="female_thug/001 001 001")
    c.move(200)
    c.info(name="bot01b", skin="female_thug/001 001 001", rate=10000)
    for text in ("say hello all", "say_team to the team", "players", "score", "info"):
        c.move(200)
        c.cmd(text)
    c.move(200)
    s.sv(30, "player", 1)
    s.sv(30, "stuff", '"echo from the game"')
    s.expect_con("hello all")
    s.expect(1, "spawned", 4500)
    s.expect(2, "spawned", 4500)
    return s


@scenario
def command_text() -> Scenario:
    """One client sends chat lines with quotes and with $ in them; the game is handed the words as the server splits
    them."""
    s = new(command_text, 4000)
    c = s.client(500)
    s.client(700).move(MOVE_MSEC)
    c.move(1000)
    for text in ('say "quoted words"', 'say a "b c" d', "say $hostname", "say $$", 'say_team "$maxclients"'):
        c.cmd(text)
        c.move(200)
    for words in ('\\"quoted words\\"', 'a \\"b c\\" d', "$hostname", "$$"):
        s.expect_con(f"bot01: {words}")
    s.expect_con('bot01: \\"$maxclients\\"')
    s.expect(1, "spawned", 3500)
    s.expect(2, "spawned", 3500)
    return s


@scenario
def console() -> Scenario:
    """The operator reads back the five settings the server was started with on its command line, then runs
    serverinfo, dumpuser, say, set, sv, heartbeat and kick on the console of a server with two clients in the game;
    the kicked client's place goes through its zombie time."""
    s = new(console, 6500)
    for name, value in (("hostname", "RigStart"), ("timelimit", "17"), ("fraglimit", "23"), ("cashlimit", "41")):
        s.set(name, value)
    for i, (name, value) in enumerate((("maxclients", str(s.maxclients)), *s.sets)):
        s.op(1700 + 100 * i, name)
        s.expect_con(f'\\"{name}\\" is \\"{value}\\"')
    s.client(500).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    for time, command in (
        (2200, "serverinfo"),
        (2400, "dumpuser 1"),
        (2600, "say operator line"),
        (2800, "set hostname RigHost"),
        (3000, "sv hello"),
        (3200, "heartbeat"),
        (3400, "kick 1"),
    ):
        s.op(time, command)
    s.expect_con("bot02 was kicked")
    s.expect_con("sv hello")
    s.expect(1, "spawned", 6000)
    s.expect(2, "zombie", 3600)
    s.expect(2, "free", 6000)
    return s


@scenario
def object_bounds() -> Scenario:
    """The game loads the part boxes of three MDX models and of a missing one with gi.GetObjectBounds and asks the
    server's object bounds extension how many frames each block it was given holds; it loads one model again (the
    server's cache gives the same blocks) and asks for slots that hold no block; it clears the server's cache and fills
    its first slot again with another model."""
    s = new(object_bounds, 3000)
    s.client(500).move(MOVE_MSEC)
    six = "models/gen/bodyup6.mdx"
    s.sv(3, "bounds", TWOBOX, BALL, six, "models/gen/missing.mdx")
    s.sv(4, "bounds", TWOBOX)
    s.sv(4, "boundsframes", 0, -1, 6, 2048, 2049)
    s.sv(5, "boundsclear")
    s.sv(5, "bounds", BALL)
    s.sv(5, "boundsframes", 1, 2)
    for line in (
        f"bounds {TWOBOX} slots=1,2 frames=8,8",
        f"bounds {BALL} slots=3 frames=2",
        f"bounds {six} slots=4,5 frames=6,6",
        "bounds models/gen/missing.mdx slots=- frames=-",
        "boundsframes 0=0 -1=0 6=0 2048=0 2049=0",
        f"bounds {BALL} slots=1 frames=2",
        "boundsframes 1=2 2=8",
    ):
        s.expect_con(line)
    s.expect(1, "spawned", 3000)
    return s


def _point(words: str) -> str:
    """a point of a scene line ("300 128 48") as the stub game's trace lines write it"""
    return ",".join(f"{float(w):.2f}" for w in words.split())


def _missed(status: int, start: int, end: str, entity: int) -> str:
    """what a traceent line says after its mask of a sweep that hit nothing (start: startsolid)"""
    return (
        f"status={status} allsolid=0 startsolid={start} fraction=1.000 endpos={_point(end)} normal=0.00,0.00,0.00 "
        f"contents=0 entity={entity} surface=-/0/0"
    )


def _hit(fraction: str, endpos: str, normal: str, what: str) -> str:
    """what a traceent line says after its mask of a sweep stopped by the entity (what: its contents, entity and
    surface)"""
    return f"status=0 allsolid=0 startsolid=0 fraction={fraction} endpos={endpos} normal={normal} {what}"


@scenario
def entity_collision() -> Scenario:
    """The game sweeps points and boxes through single entities with the server's collision extension and compares
    some sweeps with gi.trace: the map's door, a turned copy of it, boxes, trigger volumes of the door's model (one
    turned) and of a model that is not the map's, a dead body, a turned box, a box under the floor of the world, the
    entities that cannot be hit, the arguments the extension refuses, and a sweep that goes on from the last one's
    endpos."""
    s = new(entity_collision, 3000)
    s.client(500).move(MOVE_MSEC)
    box = (-16, -16, -24, 16, 16, 32)
    door, turned, solid, under, trigger, trigger_turned, trigger_box, dead = range(s.door, s.door + 8)
    box_turned, free, unlinked, nonsolid, nomodel = range(dead + 1, dead + 6)
    for e, kind, at, model in (
        (turned, "bsp", (256, 0, 0, 90), ("*1",)),
        (solid, "bbox", (400, 128, 48, 0), box),
        (under, "bbox", (450, 60, -60, 0), box),  # under the floor, the world's one brush
        (trigger, "trigger", (64, -64, 0, 0), ("*1",)),
        (trigger_turned, "trigger", (64, -64, 0, 45), ("*1",)),
        (trigger_box, "trigger", (400, 200, 48, 0), box),
        (dead, "bbox", (400, 236, 48, 0), box),
        (box_turned, "bbox", (400, 170, 48, 45), box),
        (free, "bbox", (450, 20, 48, 0), box),  # out of the way of every gi.trace
        (unlinked, "bbox", (450, 20, 48, 0), box),
        (nonsolid, "bbox", (450, 20, 48, 0), box),
        (nomodel, "bsp", (450, 20, 48, 0), box),
    ):
        s.sv(3, "shape", e, kind, *at, *model)
    s.sv(3, "dead", dead)
    s.sv(3, "set", trigger_box, "model", BOX)  # a model that is not one of the map's: the trigger is its box
    s.sv(4, "remove", free)
    s.sv(4, "unlink", unlinked)
    s.sv(4, "solid", nonsolid, 0)  # SOLID_NOT, still linked
    x0 = "-1.00,0.00,0.00"

    def brush(e: int) -> str:  # the door's model: its brush's contents and the map's surface
        return f"contents=1 entity={e} surface=gen/wall/0/0"

    def cube(e: int) -> str:  # a box: CONTENTS_MONSTER and no surface
        return f"contents={CONTENTS_MONSTER} entity={e} surface=-/0/0"

    # each sweep: the entity (None: gi.trace), the mask, the start, the end, and what its line says after the mask
    sweeps: list[tuple[int | None, int, str, str, str]] = [
        (door, MASK_ALL, "200 128 48", "300 128 48", _hit("0.480", "247.97,128.00,48.00", x0, brush(door))),
        (None, MASK_ALL, "200 128 48", "300 128 48", f"fraction=0.480 entity={door}"),
        (door, MASK_ALL, "200 128 48", "220 128 48", _missed(0, 0, "220 128 48", -1)),
        (door, MASK_ALL, "256 128 48", "300 128 48", _missed(0, 1, "300 128 48", door)),
        (
            turned,
            MASK_ALL,
            "100 200 48",
            "100 300 48",
            _hit("0.480", "100.00,247.97,48.00", "0.00,-1.00,0.00", brush(turned)),
        ),
        (None, MASK_ALL, "100 200 48", "100 300 48", f"fraction=0.480 entity={turned}"),
        (turned, MASK_ALL, "200 128 48", "300 128 48", _missed(0, 0, "300 128 48", -1)),
        (solid, MASK_ALL, "300 128 48", "500 128 48", _hit("0.420", "383.97,128.00,48.00", x0, cube(solid))),
        (None, MASK_ALL, "300 128 48", "500 128 48", f"fraction=0.420 entity={solid}"),
        (solid, MASK_ALL, "300 128 100", "500 128 100", _missed(0, 0, "500 128 100", -1)),
        (solid, MASK_ALL, "400 128 48", "500 128 48", _missed(0, 1, "500 128 48", solid)),
        (
            under,
            MASK_ALL,
            "450 60 48",
            "450 60 -150",
            _hit("0.384", "450.00,60.00,-27.97", "0.00,0.00,1.00", cube(under)),
        ),
        (None, MASK_ALL, "450 60 48", "450 60 -150", "fraction=0.242 entity=0"),  # stopped by the floor
        (trigger, MASK_ALL, "300 64 48", "400 64 48", _hit("0.120", "311.97,64.00,48.00", x0, brush(trigger))),
        (None, MASK_ALL, "300 64 48", "400 64 48", "fraction=1.000 entity=0"),  # through the trigger
        (trigger, MASK_PLAYERSOLID, "300 64 48", "400 64 48", _hit("0.120", "311.97,64.00,48.00", x0, brush(trigger))),
        (trigger, CONTENTS_WATER, "300 64 48", "400 64 48", _missed(0, 0, "400 64 48", -1)),
        (
            trigger_turned,
            MASK_ALL,
            "300 64 48",
            "400 64 48",
            _hit("0.120", "311.97,64.00,48.00", x0, brush(trigger_turned)),
        ),
        (
            trigger_box,
            MASK_ALL,
            "300 200 48",
            "500 200 48",
            _hit("0.420", "383.97,200.00,48.00", x0, cube(trigger_box)),
        ),
        (dead, CONTENTS_MONSTER, "300 236 48", "500 236 48", _hit("0.420", "383.97,236.00,48.00", x0, cube(dead))),
        (None, CONTENTS_MONSTER, "300 236 48", "500 236 48", "fraction=1.000 entity=0"),  # without the dead body
        (dead, CONTENTS_DEADMONSTER, "300 236 48", "500 236 48", _missed(0, 0, "500 236 48", -1)),
        (dead, MASK_ALL, "300 236 48", "500 236 48", _hit("0.420", "383.97,236.00,48.00", x0, cube(dead))),
        (box_turned, MASK_ALL, "300 170 48", "500 170 48", _hit("0.420", "383.97,170.00,48.00", x0, cube(box_turned))),
        *(
            (e, MASK_ALL, "350 20 48", "550 20 48", _missed(1, 0, "550 20 48", -1))
            for e in (free, unlinked, nonsolid, nomodel, 0)
        ),
    ]
    for who, mask, start, end, said in sweeps:
        s.sv(4, *(("trace",) if who is None else ("traceent", who)), mask, start, end)
        if who is None:
            s.expect_con(f"trace mask={mask} {said} end={_point(end)}")
        else:
            s.expect_con(f"traceent {who} mask={mask} {said}")
    inside = f"0 entity={solid} surface=-/0/0"
    for start, end, half, said in (
        ("400 128 48", "405 128 48", (1,), "fraction=0.000 endpos=400.00,128.00,48.00"),  # a cube wholly inside
        ("395 128 48", "395 128 48", (), "fraction=0.000 endpos=395.00,128.00,48.00"),  # no move, inside
    ):
        s.sv(4, "traceent", solid, MASK_ALL, start, end, *half)
        s.expect_con(
            f"traceent {solid} mask={MASK_ALL} status=0 allsolid=1 startsolid=1 {said} normal=0.00,0.00,0.00 "
            f"contents={inside}"
        )
    s.sv(4, "traceent", door, MASK_ALL, "200 128 48", "300 128 48", 4)  # a cube
    s.expect_con(f"traceent {door} mask={MASK_ALL} " + _hit("0.440", "243.97,128.00,48.00", x0, brush(door)))
    s.sv(4, "tracebad", solid)
    s.expect_con(
        "tracebad null_start=-1 null_end=-1 null_out=-1 nan_start=-1 nan_end=-1 inf_mins=-1 inverted=-1 negative=-1 "
        "past=-1 clear=1 nullbox=1 overlap=1"
    )
    s.expect_con(f"WARNING: entity {nomodel} is SOLID_BSP, but model index 0 is not a brush model")
    s.expect(1, "spawned", 3000)
    return s


@scenario
def file_service() -> Scenario:
    """The game reads files with the server's file service and asks where each is: loose files of the home folder
    (one of them empty, one named in other letter case), a home file that hides the installation's pak file's, a pak
    file's file behind a home folder of the same name, a file of a folder an asset source mounted, a file a link names,
    a module source's asset and one it cannot give, a folder, a missing file, names the service refuses, source names
    that do not fit their buffer, NULL arguments, and a buffer the game keeps and does not give back (the release
    itself is the unit test's)."""
    s = new(file_service, 3000)
    s.client(500).move(MOVE_MSEC)
    s.content = {
        "kpfile/loose.txt": b"a loose file\n",
        "kpfile/empty.txt": b"",
        "pics/gen_dlpak.tga": b"home copy",  # the installation's pak9.pak has it too
        "maps/gen_dlpak.bsp/inside.txt": b"a folder",  # a folder with the name of the installation's pak9.pak's map
    }
    s.sources(
        "mem~kpfile/mod.txt~L~module%20bytes", "mem~kpfile/broken.txt~L~x~bad=zero", "src~0", "rawfolder~0~main/maps~L"
    )
    s.op(100, "link kpfile/linked/ main/maps/")
    long = "kpfile/" + "n" * 52 + ".txt"  # 63 bytes
    bad = ("../kpfile/loose.txt", "kpfile\\loose.txt", "c:/kpfile/loose.txt", "/kpfile/loose.txt", '""', long + "x")
    found = (
        ("kpfile/loose.txt", "size=13 zero=1 text=a loose file.", "home:main/-"),
        ("KPFILE/LOOSE.TXT", "size=13 zero=1 text=a loose file.", "home:main/-"),
        ("kpfile/empty.txt", "size=0 zero=1 text=-", "home:main/-"),
        ("pics/gen_dlpak.tga", "size=9 zero=1 text=home copy", "home:main/-"),
        ("maps/gen_dlpak.bsp", "size=14 zero=1 text=a map in a pak", "install:main/pak9.pak"),
        ("gen_rooms.bsp", "size=", "mount:maps/-"),
        ("kpfile/linked/gen_rooms.bsp", "size=", "link:-/-"),
        ("kpfile/mod.txt", "size=12 zero=1 text=module bytes", "module:-/-"),
    )
    s.sv(3, "fileload", *(path for path, _, _ in found))
    s.sv(3, "fileload", "kpfile", "kpfile/none.txt", long, "kpfile/broken.txt")
    s.sv(3, "fileload", *bad)
    for path, _, _ in found:
        s.sv(4, "filesource", path, 64)
    s.sv(4, "filesource", "kpfile", 64)
    s.sv(4, "filesource", "../kpfile/loose.txt", 64)
    for size in (12, 11, 1, 0):
        s.sv(5, "filesource", "kpfile/loose.txt", size)
    s.sv(5, "filebad")
    s.sv(5, "filekeep", "kpfile/loose.txt")
    for path, said, source in found:
        s.expect_con(f"fileload [{path}] status=0 {said}")
        s.expect_con(f"filesource [{path}] size=64 status=0 name={source} beyond=1")
    for path, status in (("kpfile", 1), ("kpfile/none.txt", 1), (long, 1), ("kpfile/broken.txt", 5)):
        s.expect_con(f"fileload [{path}] status={status} size=0 zero=0 text=-")
    for path in bad:  # an expectation's text holds no backslash: the line is matched by the parts on either side
        s.expect_con(*f"fileload [{path.strip(chr(34))}] status=2 size=0 zero=0 text=-".split("\\"))
    s.expect_con("filesource [kpfile] size=64 status=1 name=- beyond=1")
    s.expect_con("filesource [../kpfile/loose.txt] size=64 status=2 name=- beyond=1")
    s.expect_con("filesource [kpfile/loose.txt] size=12 status=0 name=home:main/- beyond=1")
    for size in (11, 1, 0):
        s.expect_con(f"filesource [kpfile/loose.txt] size={size} status=6 name=- beyond=1")
    s.expect_con("filebad load=2,2,2 source=2,2")
    s.expect_con("filekeep [kpfile/loose.txt] status=0")
    s.expect_con("asset sources: host_mem has kpfile/broken.txt but cannot load it")
    s.expect(1, "spawned", 3000)
    return s


@scenario
def idle() -> Scenario:
    """The game suspends itself on a server with no client; a client connects later, the game wakes and the client
    plays."""
    s = new(idle, 6000)
    s.client(3000).move(MOVE_MSEC)
    s.sv(10, "idle")
    s.expect_con("Game suspended")
    s.expect(1, "spawned", 4500)
    return s


def server_demo(f: Callable[[], Scenario], fps: int) -> Scenario:
    """serverrecord's play on a server at fps frames a second: the game's lines at the same times, its glides as far
    in the same time"""
    s = new(f, 6000)
    k = fps // 10
    if fps != 10:  # noqa: PLR2004
        s.fast(fps)
    for join, kind in ((500, 0), (1000, 1)):
        round_walk(s.client(join), kind, 5500)
    s.op(1000, "serverrecord rigdemo")
    s.sv(at(20, fps), "spawn", s.first, BOX, 160, 64, 0)
    s.sv(at(20, fps), "glide", s.first, 0, per(4, k), 0, 0, per(10, k), 0, 30 * k)
    s.sv(at(25, fps), "tent", "all", 160, 64, 32)
    s.sv(at(30, fps), "spawn", s.first + 1, BALL, 400, 200, 8)
    s.sv(at(30, fps), "glide", s.first + 1, per(-4, k), 0, 0, 0, 0, 0, 25 * k)
    s.op(5000, "serverstop")
    s.file("demos/rigdemo.dm2")
    s.expect(1, "spawned", 5500)
    s.expect(2, "spawned", 5500)
    return s


@scenario
def serverrecord() -> Scenario:
    """The operator starts a server demo with two clients in the game and stops it later; the game spawns and slides
    entities and sends an explosion to everyone meanwhile. The demo's bytes are the same in every play."""
    return server_demo(serverrecord, 10)


@scenario
def downloads() -> Scenario:
    """One client downloads a file a block at a time with download and nextdl, asks for a name the server refuses and
    one that is not there, and downloads another file with download5 and nextdl2."""
    s = new(downloads, 6000)
    s.set("allow_download", "1")
    c = s.client(500)
    c.move(1000)
    c.cmd("download pics/gen_panel.tga")
    for _ in range(8210 // 1024 + 1):
        c.move(100)
        c.cmd("nextdl")
    for text in ("download autoexec.cfg", "download pics/nothere.tga", "download5 pics/gen_icon.tga 1000"):
        c.move(100)
        c.cmd(text)
    for chunk in range(1, 4114 // 1024 + 1):
        c.move(100)
        c.cmd(f"nextdl2 {chunk}")
    c.move(100)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def download_maps() -> Scenario:
    """One client asks, with download and with download5, for the map of the server's folder, for a map and a picture
    in a pak (the map is refused, the picture is sent) and for a map that is not there."""
    s = new(download_maps, 6000)
    s.set("allow_download", "1")
    c = s.client(500)
    c.move(1000)
    for text in (
        f"download maps/{MAP}.bsp",
        "nextdl",
        "download maps/gen_dlpak.bsp",
        "download pics/gen_dlpak.tga",
        "nextdl",
        f"download5 maps/{MAP}.bsp 0",
        "nextdl2 1",
        "download5 maps/gen_dlpak.bsp 0",
        "download5 pics/gen_dlpak.tga 0",
        "nextdl2 1",
        "download maps/nothere.bsp",
    ):
        c.move(100)
        c.cmd(text)
    c.move(100)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def download_assets() -> Scenario:
    """The host's memory source (tests/loaders/assets.c) holds a map, a picture and a model, and a picture of the name a
    loose file has, in front of the server's folders. One client asks, with download and with download5, for each of
    them (a module's asset is never sent, whatever its type), for a loose file the source does not hold and for a name
    that is not there."""
    s = new(download_assets, 6000)
    s.sources(
        "mem~maps/gen_modmap.bsp~L~a%20map",
        "mem~pics/gen_modpic.tga~L~a%20picture",
        "mem~models/gen/modmodel.md2~S~a%20model",
        "mem~pics/gen_panel.tga~L~shadows%20a%20loose%20file",
        "src~0",
    )
    c = s.client(500)
    c.move(1000)
    for text in (
        "download maps/gen_modmap.bsp",
        "download pics/gen_modpic.tga",
        "download models/gen/modmodel.md2",
        "download pics/gen_panel.tga",
        "download5 maps/gen_modmap.bsp 0",
        "download5 pics/gen_modpic.tga 0",
        "download5 models/gen/modmodel.md2 0",
        "download5 pics/gen_panel.tga 0",
        "download5 pics/gen_icon.tga 0",
        "nextdl2 1",
        "download pics/nothere.tga",
    ):
        c.move(100)
        c.cmd(text)
    c.move(100)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def download_assets_reassembled() -> Scenario:
    """The same asks as download_assets, after the list of sources is assembled again (a console command of the host, as
    a module's call is): the source that held nothing the client asks for now holds the map, the picture and the
    models, and the server still sends none of a module's assets, whatever their type, and sends the loose files as
    before."""
    s = new(download_assets_reassembled, 6000)
    s.sources("mem~x.txt~L~nothing%20asked", "src~0")
    s.op(
        400,
        "host_assets mem~maps/gen_modmap.bsp~L~a%20map|mem~pics/gen_modpic.tga~L~a%20picture|"
        "mem~models/gen/modmodel.md2~S~a%20model|mem~pics/gen_panel.tga~L~shadows%20a%20loose%20file|src~0",
    )
    s.op(450, "host_reassemble")
    c = s.client(500)
    c.move(1000)
    for text in (
        "download maps/gen_modmap.bsp",
        "download pics/gen_modpic.tga",
        "download models/gen/modmodel.md2",
        "download pics/gen_panel.tga",
        "download5 maps/gen_modmap.bsp 0",
        "download5 pics/gen_modpic.tga 0",
        "download5 models/gen/modmodel.md2 0",
        "download5 pics/gen_panel.tga 0",
        "download5 pics/gen_icon.tga 0",
        "nextdl2 1",
        "download pics/nothere.tga",
    ):
        c.move(100)
        c.cmd(text)
    c.move(100)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def loss() -> Scenario:
    """Two clients walk for ten seconds while datagrams are lost, repeated, swapped and delayed in both directions, and
    all the datagrams of the server to one client are lost for three seconds, more than the frames the server keeps.
    The game changes a configstring while that client is cut off."""
    s = new(loss, 12000)
    for join in (500, 700):
        walk(s.client(join), [(1000, 0, 40, 0, 0), (1000, 180, 40, 0, 0)], 10000)
    s.net("drop c2s 1 40")
    s.net("drop c2s 1 60..62")
    s.net("dup c2s 1 80")
    s.net("swap c2s 1 100 101")
    s.net("delay c2s 1 120 by 150")
    s.net("drop s2c 2 30")
    s.net("dup s2c 2 50")
    s.net("swap s2c 2 70 71")
    s.net("drop s2c 1 50..80")
    s.sv(60, "cs", "general", 1, '"during the gap"')
    s.expect(1, "spawned", 11000)
    s.expect(2, "spawned", 11000)
    s.expect_gaps(1)
    return s


@scenario
def timeout() -> Scenario:
    """The operator sets the timeout to four seconds. One client stops sending after two seconds of moves, one leaves
    without a word, and one stays: the server drops the first two as timed out, straight to a free slot."""
    s = new(timeout, 11000)
    s.op(1, "timeout 4")
    c = s.client(500)
    c.move(2000)
    c.wait(20000)
    s.client(700, 3000, options=("silent",)).move(2300)
    s.client(900).move(10000)
    s.expect_con("timed out")
    s.expect(1, "spawned", 6500)
    s.expect(2, "spawned", 6500)
    s.expect(1, "free", 7500)
    s.expect(2, "free", 7500)
    s.expect(3, "spawned", 10500)
    s.expect_gaps(1)
    s.expect_gaps(2)
    return s


@scenario
def rate() -> Scenario:
    """One client has a rate of 1000 and one the default; both stand in the near room while twenty entities move
    there, more than the low rate lets through, so the server suppresses frames to the first."""
    s = new(rate, 8000)
    s.client(500, rate=1000).move(7000)
    s.client(700).move(7000)
    for i in range(20):
        s.sv(5, "spawn", s.first + i, BOX, 100 + 10 * i, 64, 0)
        s.sv(5, "glide", s.first + i, 0, 4, 0, 0, 10, 0, 100)
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    s.expect_suppressed(1)
    s.expect_gaps(1)
    return s


@scenario
def rate_text() -> Scenario:
    """One client states rates that are not plain numbers between 100 and 15000: it connects with one past what any
    integer holds, which the server holds to 15000, then states one as far below, held to 100, then 2^32 + 100 (which
    a 32-bit integer would read as 100), held to 15000, then a word, read as 0 and held to 100, and last 8000 with
    text after it, read as 8000."""
    s = new(rate_text, 6000)
    c = s.client(500, rate="99999999999999999999")
    c.move(1000)
    for text in ("-99999999999999999999", "4294967396", "fast", "8000bytes"):
        c.info(rate=text)
        c.move(800)
    c.move(500)
    for held, time in ((15000, 1200), (100, 2300), (15000, 3100), (100, 3900), (8000, 5000)):
        s.expect_rate(1, held, time)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def maxrate_suppressed() -> Scenario:
    """The rate scenario with both clients at the default rate, which lets its twenty moving entities through (as its
    second client shows): two seconds in, the operator sets sv_maxrate 1000, and when the entities appear half a
    second later the server suppresses frames to both, their rates held to 1000."""
    s = new(maxrate_suppressed, 8000)
    s.client(500).move(7000)
    s.client(700).move(7000)
    s.op(2000, "sv_maxrate 1000")
    for i in range(20):
        s.sv(25, "spawn", s.first + i, BOX, 100 + 10 * i, 64, 0)
        s.sv(25, "glide", s.first + i, 0, 4, 0, 0, 10, 0, 100)
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    for n in (1, 2):
        s.expect_rate(n, 15000, 1900)
        s.expect_rate(n, 1000, 2100)
        s.expect_rate(n, 1000, 7500)
    s.expect_suppressed(1)
    s.expect_suppressed(2)
    s.expect_gaps(1)
    s.expect_gaps(2)
    return s


@scenario
def reliable_overflow() -> Scenario:
    """The game prints forty long lines to one client in one frame, more than a reliable message holds: the server
    drops that client and the other stays."""
    s = new(reliable_overflow, 6000)
    s.client(500).move(5000)
    s.client(700).move(5000)
    s.sv(30, "flood", 1, 40, '"a line of sixty characters to fill the reliable message buffer"')
    s.expect_con("overflowed")
    s.expect(1, "zombie", 3500)
    s.expect(1, "free", 5800)
    s.expect(2, "spawned", 5500)
    return s


LAG_FRAME = 70  # the frame of a lag compensation scenario's shot
LAG_DELAYED = 30  # the first of the shooter's datagrams from the server that is delayed
LAG_SHOOTER = (64, 32, 32)  # where the shooter stands, looking along +y (yaw 90) at the target's path
LAG_SEEN, LAG_NOW = (64, 160, 32), (192, 160, 32)  # the target in the shooter's line, and clear of it


def lag_shot(
    f: Callable[[], Scenario],
    delay: int,
    *,
    antilag: str = "",
    seen: tuple[int, int, int] = LAG_SEEN,
    now: tuple[int, int, int] = LAG_NOW,
    shooter: tuple[int, int, int] = LAG_SHOOTER,
    yaw: float = 90,
    teleport: bool = False,
    fps: int = 10,
    options: tuple[str, ...] = (),
    local: bool = False,
) -> Scenario:
    """a lag compensation scenario (sv_antilag): the shooter (client 1) sees the server delay milliseconds late and
    fires once at frame LAG_FRAME; the target (client 2) stands at seen until the last frame the shooter can see then,
    and at now from the frame after (with a teleport event when teleport). Both are frozen and placed by the game, so
    only the script moves them. The shooter's view stands from delay + 80 to delay milliseconds behind the frame (the
    newest frame it acknowledges is delay old; each of its five moves a frame moves the view 20 ms on), so the target
    leaves seen a frame after the newest frame that view reaches, and a view a frame later or earlier still finds it
    at seen. On a server at fps frames a second (options are the shooter's client options) every line of the game comes
    at its time at 10 (at), and attack counts for the 100 ms from LAG_FRAME's time, in which one press falls."""
    s = new(f, 8000)
    sent = "one a frame" if fps == 10 or "fps" in options or "kpnp" in options else "one every 100 ms"  # noqa: PLR2004
    s.doc += (
        f" The shooter and the target are frozen where the game puts them at frame {at(20, fps)}; the shooter presses"
        f" attack in one move a frame, and the game shoots at frame {at(LAG_FRAME, fps)}'s press only. The server's"
        f" datagrams to the shooter are {delay} ms late from the {LAG_DELAYED}th on: its handshake takes fewer, and"
        f" once it is in the game it is sent {sent}, so the delay starts within three seconds of its join and holds"
        " for well over a second before the shot."
    )
    if antilag:
        s.set("sv_antilag", antilag)
    if fps != 10:  # noqa: PLR2004
        s.fast(fps)
    c = s.client(500, options=options, local=local)
    for _ in range(7500 // 100):
        c.move(MOVE_MSEC, yaw=yaw, buttons=1)
        c.move(100 - MOVE_MSEC, yaw=yaw)
    s.client(600).move(MOVE_MSEC)
    s.net(f"delay s2c 1 {LAG_DELAYED}..400 by {delay}")
    start = at(20, fps)
    s.sv(start, "player", 1)
    s.sv(start, "ps", "pm_type", "freeze")
    s.sv(start, "ps", "origin", *shooter)
    s.sv(start, "player", 2)
    s.sv(start, "ps", "pm_type", "freeze")
    leaves = at(LAG_FRAME - delay // 100 + 2, fps)
    for frame in range(start, at(LAG_FRAME + 2, fps)):
        if frame == leaves and teleport:
            s.sv(frame, "teleport", *now)
        else:
            s.sv(frame, "ps", "origin", *(seen if frame < leaves else now))
    s.sv(at(LAG_FRAME, fps), "guns", 1)
    s.sv(at(LAG_FRAME + 1, fps), "guns", 0)
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    return s


@scenario
def antilag_hit() -> Scenario:
    """Lag compensation: a shooter who sees the server 200 ms late fires at a target where he sees it, which has
    since stepped out of the line of fire; the server puts the target back for the shot, and it hits."""
    s = lag_shot(antilag_hit, 200)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def antilag_off() -> Scenario:
    """The shot of antilag_hit with lag compensation off (sv_antilag 0): it misses the target, which stands clear of the
    line of fire."""
    s = lag_shot(antilag_off, 200, antilag="0")
    s.expect_con("shot 1 0 ")
    return s


@scenario
def antilag_cap() -> Scenario:
    """A shooter who sees the server 800 ms late fires at a target where he sees it; the server reaches back only
    500 ms (the default cap), where the target already stood clear of the line of fire, and the shot misses."""
    s = lag_shot(antilag_cap, 800)
    s.expect_con("shot 1 0 ")
    return s


@scenario
def antilag_cap_raised() -> Scenario:
    """The shot of antilag_cap with the cap raised to 1000 ms (sv_antilag 1000): the server reaches back the whole
    800 ms, and the shot hits."""
    s = lag_shot(antilag_cap_raised, 800, antilag="1000")
    s.expect_con("shot 1 2 ")
    return s


@scenario
def antilag_teleport() -> Scenario:
    """The shot of antilag_hit, but the target teleports out of the line of fire: no shot reaches back past a teleport,
    so the server takes the target out for the shot, and it misses."""
    s = lag_shot(antilag_teleport, 200, teleport=True)
    s.expect_con("shot 1 0 ")
    return s


@scenario
def antilag_inside() -> Scenario:
    """A shooter who sees the server 200 ms late stands inside the target's box as he sees it, but not its box now, and
    fires away from it: the server leaves a target whose box held the shot's start where it is now, so the shot does
    not start inside it and misses."""
    s = lag_shot(antilag_inside, 200, seen=(72, 64, 32), now=(192, 192, 32), shooter=(64, 64, 32), yaw=180)
    s.expect_con("shot 1 0 ")
    return s


@scenario
def antilag_hit_40() -> Scenario:
    """The shot of antilag_hit on a server at 40 frames a second (sv_fps 40, a game that follows it) by a shooter sent
    10 frames a second: the server keeps a box every 25 ms, puts the target back for the shot, and it hits."""
    s = lag_shot(antilag_hit_40, 200, fps=FAST)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def antilag_hit_40_fps() -> Scenario:
    """The shot of antilag_hit_40 by a shooter that follows the server's rate (the connect word fps) and is sent 40
    frames a second, 25 ms apart: the server puts the target back for the shot, and it hits."""
    s = lag_shot(antilag_hit_40_fps, 200, fps=FAST, options=("fps",))
    s.expect_con("shot 1 2 ")
    return s


@scenario
def antilag_cap_40() -> Scenario:
    """The shot of antilag_cap on a server at 40 frames a second: of the 800 ms the server reaches back only 500 ms (the
    default cap), where the target already stood clear of the line of fire, and the shot misses."""
    s = lag_shot(antilag_cap_40, 800, fps=FAST)
    s.expect_con("shot 1 0 ")
    return s


def fast_server(f: Callable[[], Scenario], end: int = 4000) -> Scenario:
    """a scenario on a server at FAST frames a second with a game that follows sv_fps"""
    s = new(f, end)
    s.fast()
    return s


@scenario
def fps_refused() -> Scenario:
    """The operator sets sv_fps 30, not a rate the server runs at: the console says so, the server runs at 10 and the
    client plays."""
    s = new(fps_refused, 4000)
    s.set("sv_fps", "30")
    s.client(500).move(MOVE_MSEC)
    s.expect_con("sv_fps 30 is not a rate")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_unsupported() -> Scenario:
    """The operator sets sv_fps 40 for a game that does not follow it (no variable frame rate in g_features): the
    console says so, the server runs at 10 and the client plays."""
    s = new(fps_unsupported, 4000)
    s.set("sv_fps", str(FAST))
    s.client(500).move(MOVE_MSEC)
    s.expect_con("the game does not support it")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_legacy() -> Scenario:
    """A server at 40 frames a second and a client that does not follow it (no connect word fps, as the original
    game's client): the game is told it is sent 10 frames a second, and it walks, sent frames 100 ms apart and
    numbered as a 10 Hz server numbers them (the hash file holds the wire)."""
    s = fast_server(fps_legacy, 6000)
    walk(s.client(500), [(1000, 0, 40, 0, 0), (1000, 180, 40, 0, 0)], 5000)
    s.expect_con("framerate 1 10")
    s.expect(1, "spawned", 5500)
    return s


@scenario
def fps_client() -> Scenario:
    """A server at 40 frames a second and a client that follows it (the connect word fps): told the server's rate, it
    asks for it, and the game is told it is sent 40 frames a second."""
    s = fast_server(fps_client)
    walk(s.client(500, options=("fps",)), [(1000, 90, 30, 0, 0), (1000, 270, 30, 0, 0)], 3000)
    s.expect_con("framerate 1 40")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_request() -> Scenario:
    """A server at 40 frames a second and a client that asks for 30 updates a second, not a rate the server offers: it
    is sent the highest rate below that divides the server's, 20 a second, and the game is told so."""
    s = fast_server(fps_request)
    s.client(500, options=("fps=30",)).move(MOVE_MSEC)
    s.expect_con("framerate 1 20")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_slow_rate() -> Scenario:
    """A server at 40 frames a second and a client that follows it with a rate of 5000, below the 15000 that more than
    10 updates a second need: it is held at 10 a second, and the game is told so."""
    s = fast_server(fps_slow_rate)
    s.client(500, options=("fps",), rate=5000).move(MOVE_MSEC)
    s.expect_con("framerate 1 10")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_rate_lowered() -> Scenario:
    """A server at 40 frames a second and a client sent 40 updates a second (the connect word fps) that lowers its rate
    to 5000 in the game, below the 15000 that more than 10 updates a second need: it is moved to 10 a second, and the
    game is told so."""
    s = fast_server(fps_rate_lowered, 6000)
    c = s.client(500, options=("fps",))
    c.move(2000)
    c.info(rate=5000)
    c.move(2500)
    s.sv(at(50, FAST), "rates")
    s.expect_con("framerate 1 40")
    s.expect_con("framerate 1 10")
    s.expect(1, "spawned", 5500)
    return s


@scenario
def maxrate_fps() -> Scenario:
    """A server at 40 frames a second whose operator caps every client's rate with sv_maxrate 10000 on its command line,
    and a client that follows it with the default rate of 25000: it is held to 10000, below the 15000 that more than 10
    updates a second need, so it is sent 10 a second although it asks for 40. The operator then sets sv_maxrate 0: the
    first client's rate is 15000 again (it is sent 10 a second until it asks again), and a second client that joins
    after that is sent 40 a second; the game is told each rate."""
    s = fast_server(maxrate_fps, 6000)
    s.set("sv_maxrate", "10000")
    s.client(500, options=("fps",)).move(5000)
    s.client(3000, options=("fps",)).move(2500)
    s.op(2500, "sv_maxrate 0")
    s.sv(at(50, FAST), "rates")
    s.expect_con("framerate 1 10")
    s.expect_no_con("framerate 1 40")
    s.expect_con("framerate 2 40")
    s.expect_rate(1, 10000, 2400)
    s.expect_rate(1, 15000, 2600)
    s.expect_rate(2, 15000, 5500)
    s.expect(1, "spawned", 5500)
    s.expect(2, "spawned", 5500)
    return s


@scenario
def maxrate_lowered() -> Scenario:
    """A server at 40 frames a second and a client sent 40 updates a second (the connect word fps) at the default rate
    of 25000, when the operator sets sv_maxrate 10000 in the game: its rate is held to 10000, below the 15000 that more
    than 10 updates a second need, so it is moved to 10 a second at once, and the game is told so. The client then
    states its rate of 25000 again, and it is still held to 10000."""
    s = fast_server(maxrate_lowered, 6000)
    c = s.client(500, options=("fps",))
    c.move(3000)
    c.info()
    c.move(1500)
    s.op(3000, "sv_maxrate 10000")
    s.sv(at(50, FAST), "rates")
    s.expect_con("framerate 1 40")
    s.expect_con("framerate 1 10")
    s.expect_rate(1, 15000, 2900)
    s.expect_rate(1, 10000, 3100)
    s.expect_rate(1, 10000, 5500)
    s.expect(1, "spawned", 5500)
    return s


@scenario
def fps_stale_acks() -> Scenario:
    """A server at 40 frames a second and a client sent 40 updates a second whose datagrams from the server arrive
    900 ms late from the 80th on: the frames it acknowledges are older than the 16 the server keeps, so every frame it
    is sent is a full one. After 20 such acknowledgements in a row the server lowers its rate a step, to 20 a second,
    where 900 ms is still more than 16 frames, and then to 10, where it is 9: it stays there and stays in the game."""
    s = fast_server(fps_stale_acks, 10000)
    s.client(500, options=("fps",)).move(9000)
    s.net("delay s2c 1 80..2000 by 900")
    s.sv(at(85, FAST), "rates")
    s.expect_con("framerate 1 40")
    s.expect_con("framerate 1 10")
    s.expect(1, "spawned", 9500)
    return s


@scenario
def fps_map_change() -> Scenario:
    """A server at 40 frames a second and a client sent 40 updates a second when the operator changes the map with
    gamemap: the client keeps its rate, the server numbers its frames from the new map's start, and it is in the game
    on the new map."""
    s = fast_server(fps_map_change, 6000)
    walk(s.client(500, options=("fps",)), [(2000, 90, 30, 0, 0), (2000, 270, 30, 0, 0)], 5000)
    s.op(2500, "gamemap gen_rooms2")
    s.expect_con("framerate 1 40")
    s.expect(1, "spawned", 2000)
    s.expect(1, "spawned", 5500)
    return s


EVENT_FRAMES = (41 + SETTLE, 45 + SETTLE)  # the stub game's frames of fps_events' two events: the server's 41 and 45,
# neither a multiple of 4


@scenario
def fps_events() -> Scenario:
    """A server at 40 frames a second and a client sent 10 frames a second, in every fourth server frame (those the
    server numbers 0, 4, 8 and so on). In the stub game's frames 43 and 47 (the server's 41 and 45: the game counts the
    two frames the server runs as the map settles), neither of them a frame the client is sent, the game teleports the
    player (a teleport event) and gives an entity that has no model, effect or sound an event, its only news. Both
    events reach the client in its next frame (the server's 44 and 48), the entity although nothing else of it changed
    (the wire log shows it)."""
    s = fast_server(fps_events)
    s.client(500).move(MOVE_MSEC)
    s.sv(0, "set", s.first, "origin", 160, 64, 16)
    s.sv(EVENT_FRAMES[0], "teleport", 192, 96, 32)
    s.sv(EVENT_FRAMES[1], "event", s.first, 1)
    s.expect_con("framerate 1 10")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def fps_mixed_ring() -> Scenario:
    """It guards the size of the store of entity states that the clients' frames share on a fast server. Eight places:
    six clients sent 40 frames a second (the connect word fps) and one sent 10 (none), all in the near room among 48
    entities, half of them sliding, for eight seconds. The server's datagrams to the 10-update client arrive 900 ms
    late, so it acknowledges frames about nine of its own back and the server builds its frames as deltas from those,
    while each 40-update client takes the states of a new frame every 25 ms. No delta base may have been overwritten
    meanwhile (the server would print "delta base for"), and every client stays in the game. The game prints each
    client's rate once all are in."""
    s = fast_server(fps_mixed_ring, 10000)
    s.maxclients = 8
    for i in range(7):
        round_walk(s.client(500 + 250 * i, options=("fps",) if i < 6 else ()), 1 + i % 3, 9000)  # noqa: PLR2004
    s.net("delay s2c 7 30..400 by 900")
    for i in range(30):
        s.sv(0, "spawn", s.first + i, BOX, 32 + 40 * (i % 6), 32 + 40 * (i // 6), 0)
    for i in range(18):
        s.sv(0, "spawn", s.first + 30 + i, BALL, 24 + 28 * (i % 8), 24 + 40 * (i // 8), 16)
    for i in range(0, 48, 2):
        s.sv(at(20, FAST), "glide", s.first + i, 0, per(1, FAST // 10), 0, 0, per(6, FAST // 10), 0, 280)
    s.sv(at(60, FAST), "rates")
    for c in s.clients:
        s.expect(c.number, "spawned", 9500)
    s.expect_con("framerate 1 40")
    s.expect_con("framerate 7 10")
    s.expect_no_con("delta base for")
    return s


@scenario
def fps_serverrecord() -> Scenario:
    """serverrecord on a server at 40 frames a second with a game that follows it: the demo holds every server frame,
    the server's rate first; its bytes are the same in every play."""
    return server_demo(fps_serverrecord, FAST)


# ---- KPNP (KP-RFC 0003): scenarios named kpnp_*, played only by a build with libkpnp ----


@scenario
def kpnp_fps40() -> Scenario:
    """A server at 40 frames a second with a game that follows sv_fps, two KPNP clients and a protocol 32 client that
    asks for 20 updates a second (fps=20): each KPNP client is sent a snapshot in every server frame, each of the tick
    after the one before, and the game is told 40; the protocol 32 client is sent every second frame, and the game is
    told 20. The KPNP clients leave with their CLOSE."""
    s = fast_server(kpnp_fps40, 6000)
    s.set("sv_kpnp", "1")
    for number, join in ((1, 500), (2, 600)):
        walk(s.client(join, 5000, options=("kpnp",)), [(1000, 90, 30, 0, 0), (1000, 270, 30, 0, 0)], 4000)
        s.expect_con(f"framerate {number} {FAST}")
        s.expect_kpnp_ticks(number, 1)
        s.expect_left(number)
        s.expect_gaps(number)
    walk(s.client(700, options=("fps=20",)), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 5000)
    s.expect_con("framerate 3 20")
    s.expect(3, "spawned", 5500)
    return s


@scenario
def kpnp_maxrate() -> Scenario:
    """sv_maxrate caps what a KPNP client is sent through its snapshot interval, as the library paces it to the rate it
    states: on a server at 40 frames a second started with sv_maxrate 5000, client 1 states 40000 and client 2 states
    4000, and both are given 10 snapshots a second (a cap below 15000, as for protocol 32). Forty-eight turning entities
    appear. The operator lifts the cap, and both are given their own interval again, a tick. Once client 2 has left the
    operator sets sv_maxrate 100, which reads as 2500, the least a KPNP peer reads: client 1 is given 10 snapshots a
    second, and after a second whose bytes pass the cap, fewer."""
    s = fast_server(kpnp_maxrate, 9000)
    s.set("sv_kpnp", "1")
    s.set("sv_maxrate", "5000")
    s.client(500, 8500, options=("kpnp", "rate=40000")).move(7500)
    s.client(600, 6000, options=("kpnp", "rate=4000")).move(5000)
    for i in range(48):
        s.sv(at(25, FAST), "spawn", s.first + i, BOX, 24 + 28 * (i % 8), 24 + 40 * (i // 8), 0)
        s.sv(at(25, FAST), "glide", s.first + i, 0, 0, 0, 5, 7, 3, 1000)
    s.op(5000, "sv_maxrate 0")
    s.op(6500, "sv_maxrate 100")
    s.expect_conn(1, "kpnp.snap_cap", "client=bot01", "stated=40000 cap=5000 sent=0 interval_us=100000")
    s.expect_conn(1, "kpnp.snap_cap", "client=bot01", "stated=40000 cap=0 sent=0 interval_us=25000")
    s.expect_conn(1, "kpnp.snap_cap", "client=bot01", "stated=40000 cap=2500 sent=0 interval_us=100000")
    s.expect_conn(1, "kpnp.snap_cap", "client=bot01", "stated=40000 cap=2500 sent=", "interval_us=225000")
    s.expect_conn(1, "kpnp.closed", "client=bot01", "cap_interval_us=225000 ")
    s.expect_left(1)
    s.expect_conn(2, "kpnp.snap_cap", "client=bot02", "stated=4000 cap=5000 sent=0 interval_us=100000")
    s.expect_conn(2, "kpnp.snap_cap", "client=bot02", "stated=4000 cap=0 sent=0 interval_us=25000")
    s.expect_conn(2, "kpnp.closed", "client=bot02", "cap_interval_us=100000 ")
    s.expect_gaps(1)
    s.expect_gaps(2)
    return s


@scenario
def kpnp_antilag_hit() -> Scenario:
    """The shot of antilag_hit by a KPNP shooter: the server puts the target back to the tick of the snapshot the
    shooter held when it sent the command, and the shot hits."""
    s = lag_shot(kpnp_antilag_hit, 200, options=("kpnp",))
    s.set("sv_kpnp", "1")
    s.expect_gaps(1)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def kpnp_antilag_hit_local() -> Scenario:
    """The shot of kpnp_antilag_hit by the server's local client, a KPNP client whose datagrams come from the loopback:
    the server puts the target back to the tick of the snapshot the shooter held when it sent the command, and the shot
    hits, as the remote shooter's does."""
    s = lag_shot(kpnp_antilag_hit_local, 200, options=("kpnp",), local=True)
    s.set("sv_kpnp", "1")
    s.expect_gaps(1)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def kpnp_antilag_hit_40() -> Scenario:
    """The shot of kpnp_antilag_hit on a server at 40 frames a second (sv_fps 40, a game that follows it), where the
    KPNP shooter is sent a snapshot every tick, 25 ms apart: the server puts the target back for the shot, and it
    hits."""
    s = lag_shot(kpnp_antilag_hit_40, 200, fps=FAST, options=("kpnp",))
    s.set("sv_kpnp", "1")
    s.expect_gaps(1)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def kpnp_antilag_cap_raised() -> Scenario:
    """The shot of antilag_cap_raised by a KPNP shooter who sees the server 800 ms late, with the cap raised to 1000 ms
    (sv_antilag 1000): the target left the line of fire some 600 ms before the shot, so only a rewind to the tick of
    the snapshot the shooter held finds it there, and the shot hits."""
    s = lag_shot(kpnp_antilag_cap_raised, 800, antilag="1000", options=("kpnp",))
    s.set("sv_kpnp", "1")
    s.expect_gaps(1)
    s.expect_con("shot 1 2 ")
    return s


@scenario
def kpnp_join() -> Scenario:
    """With sv_kpnp 1 a client asks for KPNP with its connect word and is accepted: it says hello, is sent the level,
    enters it and is spawned, while a protocol 32 client plays beside it. The KPNP client leaves with its CLOSE, and its
    slot is free at once."""
    s = new(kpnp_join, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, 4000, options=("kpnp",)).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    s.expect_sent(1, "client_connect kpnp=1 cid=")
    s.expect_kpnp(1, "connected")
    s.expect_kpnp(1, "ready serial=1")
    s.expect_kpnp(1, "closed reason=0")
    s.expect(1, "spawned", 3500)
    s.expect(1, "free", 4500)
    s.expect(2, "spawned", 5500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_loss() -> Scenario:
    """A KPNP client whose first datagram (its HELLO) is lost, and some of whose datagrams from the server are lost,
    repeated and swapped: its library sends again, and it still reaches the level."""
    s = new(kpnp_loss, 5000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.net("drop c2s 1 3")
    s.net("drop s2c 1 4")
    s.net("dup s2c 1 5")
    s.net("swap s2c 1 6 7")
    s.expect_kpnp(1, "ready serial=1")
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_kick() -> Scenario:
    """The operator kicks a KPNP client: its connection is closed as removed by the server, with the kick's text, and
    its slot is free at once; a protocol 32 client stays."""
    s = new(kpnp_kick, 4000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    s.op(2000, "kick 0")  # the first slot
    s.expect_con("bot01 was kicked")
    s.expect_kpnp(1, "closed reason=4 cause=1 by_peer=1 text=You were kicked from the game")
    s.expect(1, "free", 2500)
    s.expect(2, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_map_change() -> Scenario:
    """Three clients are in the game, a protocol 32 one and two KPNP ones, the second of which is accepted but has not
    said hello yet. The operator changes the map with gamemap: the first KPNP client keeps its connection and is sent
    the new level (level serial 2), enters it and plays on, the protocol 32 client follows as before, and the second
    says hello later and is sent the level that runs. Then two gamemap lines at once, the first one's LEVEL
    delayed on its way to the KPNP clients: the second runs at the protocol 32 client's begin on the first's level (a
    console line left after a map change waits for a client's begin, as in Quake II), before the server begins either
    KPNP client on it. Each KPNP client is sent the last level and is begun on that one only, and the game is told of
    one ClientBegin for each client on it, and on the first only of the protocol 32 client's. A gamemap is no
    ClientConnect or ClientDisconnect for anyone. A map line then closes the KPNP connections with "connect again"
    (KP-RFC 0003 11.3, the server's game starts again), the clients connect again from the challenge and are sent the
    level and spawned. The second KPNP client says hello four seconds after its answer: the library ends a connection
    with no datagram five seconds after its last answer, on both sides."""
    s = new(kpnp_map_change, 20000)
    s.set("sv_kpnp", "1")
    s.client(500, 19500, options=("kpnp",)).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    s.client(1500, 19500, options=("kpnp", "late=4000")).move(MOVE_MSEC)  # hello at about five and a half seconds
    s.op(4000, "gamemap gen_rooms2")
    s.op(10000, "gamemap gen_rooms")
    s.op(10000, "gamemap gen_rooms2")  # left by the first's map change until a client's begin
    # the first of the pair's LEVEL datagrams to the KPNP clients arrive after the second's level has begun, so that
    # neither can enter the first (the positions are those of the server's datagrams to each client at 10000)
    s.net("delay s2c 1 108..109 by 50")
    s.net("delay s2c 3 50..51 by 50")
    s.op(14000, "map gen_rooms")
    for t in (8000, 13500, 18500):
        for number in (1, 2, 3):
            s.expect(number, "spawned", t)
    # the first client: the level change on its connection, and the restart that ends it
    s.expect_kpnp_count(1, "accepted", 2)
    s.expect_kpnp_order(
        1,
        "level serial=1 map=gen_rooms open=1",
        "entered serial=1",
        "level serial=2 map=gen_rooms2 open=1",
        "entered serial=2",
        "closed reason=6",
    )
    s.expect_kpnp(1, "entered serial=4")  # the second of the two gamemaps in a row
    s.expect_kpnp_count(1, "closed reason=6", 1)
    s.expect_kpnp_count(1, "level serial=1 map=gen_rooms open=1", 2)
    s.expect_log_count(1, "kpnp.closed", "client=bot01", "reason=restart", "cause=caller")
    # the second: no level before its hello, then the one that runs; entered in each level it was sent but the one that
    # was replaced
    s.expect_kpnp_count(3, "accepted", 2)
    s.expect_kpnp_count(3, "level serial=1 map=gen_rooms2 open=1", 1)
    s.expect_kpnp_count(3, "level serial=1 map=gen_rooms open=1", 1)
    s.expect_kpnp(3, "entered serial=3")
    s.expect_kpnp_count(3, "closed reason=6", 1)
    s.expect_log_count(1, "kpnp.closed", "client=bot03", "reason=restart", "cause=caller")
    for number in (1, 3):
        s.expect_kpnp(number, "closed reason=0 cause=2")
        s.expect_conn(number, "kpnp.open", f"client=bot{number:02d}", "max_entities=")
        s.expect_conn(number, "kpnp.level", f"client=bot{number:02d}", "reached=snapshot")
        s.expect_no_kpnp(number, "fault")
        s.expect_clean(number)
    s.expect_server_no_fault()
    # the game: one ClientBegin each on the first gamemap's level, one on the last, and a
    # ClientConnect for no one in the gamemaps' levels (levels count from the game's start: 1 is the map, 2 the first
    # gamemap, 3 and 4 the two in a row, 5 the map line)
    for ent in (1, 2, 3):
        s.expect_ge_levels(1, 2, 2, "ClientBegin", f"ent={ent}")
        s.expect_ge_levels(1, 4, 4, "ClientBegin", f"ent={ent}")
    # the replaced level: the protocol 32 client's begin, which runs the second gamemap (a console line left after a
    # map change waits for a client's begin, as in Quake II); no KPNP client's
    s.expect_ge_levels(1, 3, 3, "ClientBegin", "ent=2")
    s.expect_ge_levels(0, 3, 3, "ClientBegin", "ent=1")
    s.expect_ge_levels(0, 3, 3, "ClientBegin", "ent=3")
    s.expect_ge_levels(0, 2, 4, "ClientConnect ent=")
    s.expect_ge_levels(0, 2, 4, "ClientDisconnect")
    s.expect_ge_levels(3, 5, 5, "ClientConnect ent=")
    s.expect_ge_levels(3, 5, 5, "ClientBegin")
    s.expect_gaps(1)
    s.expect_gaps(3)
    return s


@scenario
def kpnp_timeout() -> Scenario:
    """The operator sets the timeout to four seconds; a KPNP client that sends no commands stays for eight: its
    library keeps the connection alive, and the server does not time it out."""
    s = new(kpnp_timeout, 9000)
    s.set("sv_kpnp", "1")
    s.op(1, "timeout 4")
    s.client(500, options=("kpnp", "idle")).move(MOVE_MSEC)
    s.expect_kpnp(1, "accepted")
    s.expect(1, "spawned", 8500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_lost_answer() -> Scenario:
    """The server's answer to a KPNP client's connect request is lost; the client asks again three seconds later, inside
    the reconnect limit (five seconds here), and is sent the same answer with the same identifier (KP-RFC 0003 4.4)."""
    s = new(kpnp_lost_answer, 7000)
    s.set("sv_kpnp", "1")
    s.op(1, "sv_reconnect_limit 5")  # the repeat comes three seconds later: inside the limit
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.net("drop s2c 1 2")
    s.expect_repeated(1, "client_connect kpnp=1 cid=")
    s.expect_kpnp(1, "ready serial=1")
    s.expect(1, "spawned", 6500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_never_heard() -> Scenario:
    """A KPNP client is accepted but none of its datagrams reaches the server: five seconds after the answer the
    library gives up the connection and the server frees the slot, printing that the client timed out."""
    s = new(kpnp_never_heard, 8000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.net("drop c2s 1 3..400")
    s.expect_kpnp(1, "accepted")
    s.expect_con("timed out")
    s.expect(1, "connected", 2000)
    s.expect(1, "free", 7000)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_repeat() -> Scenario:
    """Every answer to a KPNP client's connect request is lost, and it asks again every three seconds: each repeat is
    answered with the same identifier, but the time its HELLO is due runs from the first answer, so the slot is freed
    ten seconds after it; the next request is a new connection."""
    s = new(kpnp_repeat, 14000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.net("drop s2c 1 2..40")
    s.expect_no_kpnp(1, "accepted")  # none of the answers reaches it: its library never takes one
    s.expect(1, "connected", 9000)
    s.expect(1, "free", 11000)
    s.expect(1, "connected", 13000)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_refused() -> Scenario:
    """The library accepts a KPNP client but the game refuses it (the stub game refuses the name "refused"): the
    accepted connection is cancelled, the client is sent the game's reason, and no slot is taken."""
    s = new(kpnp_refused, 3000)
    s.set("sv_kpnp", "1")
    c = s.client(500, options=("kpnp",))
    c.lines.clear()
    c.info(name="refused")
    c.move(MOVE_MSEC)
    s.expect_no_kpnp(1, "accepted")  # the refusal is the answer it gets: its library never takes one
    s.expect_sent(1, "print\\x0arefused by the stub game")
    s.expect(1, "free", 2000)
    s.expect_gaps(1)
    return s


# ---- KPNP in the game: the scripted client plays its input file as commands and writes what the server sends ----


@scenario
def kpnp_play() -> Scenario:
    """A KPNP client and a protocol 32 client play together. The game slides the door, spawns an entity with a model
    and plays a sound that no configuration string held yet, prints, centre-prints, sends a layout and an inventory,
    sets two stats and removes the entity; the protocol 32 client says a line to everyone. The KPNP client sees the
    other player, the door and the entities, hears both sounds, reads each print, the status bar's table entry and the
    stats, and leaves with its CLOSE: the server's close line has reason 0 and no dropped snapshot, held class or fault
    of the library's, and the client's library saw none."""
    s = new(kpnp_play, 9000)
    s.set("sv_kpnp", "1")
    k = s.client(500, 7000, options=("kpnp",))
    k.move(5000)  # it stands near the box while the game plays
    walk(k, [(1200, 0, 40, 0, 0), (1200, 180, 40, 0, 0)], 1600)
    p = s.client(700)
    p.move(3000)
    p.cmd("say hello from the second client")
    p.move(5000)
    kpnp_play_game(s)
    kpnp_play_expects(s)
    return s


def kpnp_play_game(s: Scenario) -> None:
    """what the game does in kpnp_play: the door, two entities, sounds, prints, a layout, an inventory and stats"""
    first = s.first
    s.sv(0, "spawn", first, BOX, 160, 64, 0)
    s.sv(0, "glide", s.door, 0, 4, 0, 0, 0, 0, 40)
    s.sv(30, "spawn", first + 1, BALL, 160, 100, 0)  # a model no configuration string held
    s.sv(32, "sound", first, 1, "gen/beep.wav", 1, 1, 0)  # a sound none held
    s.sv(33, "sound", 1, 2, "gen/beep.wav", 1, 1, 0)
    s.sv(35, "psound", 160, 64, 24, 0, "gen/beep.wav", 1, 1)  # a sound from no entity
    s.sv(34, "center", '"centre for the first client"')
    s.sv(36, "print", 1, '"a print for everyone"')
    s.sv(38, "layout", '"xv 0 yv 0 string layout"')
    s.sv(40, "inventory", 1, 5, 2, 7)
    s.sv(42, "ps", "stat", 1, 33)
    s.sv(42, "ps", "stat", 2, 44)
    s.sv(50, "player", 2)
    s.sv(51, "center", '"centre for the second client"')
    s.sv(52, "player", 1)
    s.sv(60, "remove", first + 1)


def kpnp_play_expects(s: Scenario) -> None:
    """what kpnp_play shows: the KPNP client's log, the server's console and the clients' states"""
    first = s.first
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp_count(1, "class id=", 4)
    s.expect_kpnp(1, "tableset kp.models ")
    s.expect_kpnp(1, "tableset kp.level 7 ")  # the status bar
    s.expect_kpnp(1, "ready serial=1")
    s.expect_kpnp(1, "snap n=")
    for number in (2, s.door, first, first + 1):
        s.expect_kpnp(1, f"seen e={number} ")
    s.expect_kpnp(1, f"gone e={first + 1}")
    s.expect_kpnp(1, f"event sound entity={first} ")
    s.expect_kpnp(1, "event sound entity=1 ")
    s.expect_kpnp(1, "event sound entity=0 ")
    s.expect_kpnp(1, "legacy msgs=17 center=centre for the first client")
    s.expect_no_kpnp(1, "legacy msgs=17 center=centre for the second client")
    s.expect_kpnp(1, "legacy msgs=12 print=a print for everyone")
    s.expect_kpnp(1, "legacy msgs=12 print=bot02: hello from the second client")
    s.expect_kpnp(1, "legacy msgs=5 layout=xv 0 yv 0 string layout")
    s.expect_kpnp(1, "legacy msgs=6")
    s.expect_kpnp(1, "stats 1=33 2=44")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3000)
    s.expect(2, "spawned", 3000)
    s.expect(1, "free", 7500)
    s.expect(2, "spawned", 8500)
    s.expect_gaps(1)


@scenario
def kpnp_input() -> Scenario:
    """A KPNP client sends ten commands with an impulse each (11 to 20), among moves, while some of its datagrams are
    lost, repeated and swapped. The game prints each impulse to the client (`cmdlog 1`): each is applied once and in
    order, though the library sends the commands before the newest again in every datagram and the network repeats
    some. The newest command the server has applied, which each snapshot carries, never goes back and is never above
    the newest the client has sent."""
    s = new(kpnp_input, 7000)
    s.set("sv_kpnp", "1")
    k = s.client(500, 6000, options=("kpnp",))
    k.move(100)  # a frame after the client entered: the first impulse's print is not in the unit of its entry's
    for n in range(11, 21):  # two digits each, so that no text starts another
        k.impulse(n)
        k.move(80, fwd=3 * (n - 10))
    k.move(3000)
    s.sv(0, "cmdlog", 1)
    s.net("drop c2s 1 30")
    for position in (40, 45, 50, 55):
        s.net(f"dup c2s 1 {position}")
    s.net("swap c2s 1 60 61")
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp_order(1, *(f"legacy msgs=12 print=impulse {n}" for n in range(11, 21)))
    for n in range(11, 21):
        s.expect_kpnp_count(1, f"legacy msgs=12 print=impulse {n}", 1)
    s.expect_kpnp(1, "snap n=")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3000)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_configstring() -> Scenario:
    """The game uses a model, a sound and two configuration strings that no table entry held when the client entered
    the level, one string twice. Each reaches the client as a table entry before the snapshot or the sound event that
    uses it (the client's own check: a model or a sound with no entry is a fault line), and a string changed twice
    reaches it twice, in order."""
    s = new(kpnp_configstring, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, 5000, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(30, "spawn", s.first, BALL, 160, 64, 0)
    s.sv(35, "cs", "general", 3, '"first value"')
    s.sv(40, "cs", "general", 3, '"second value"')
    s.sv(45, "sound", s.first, 1, "gen/mid.wav", 1, 1, 0)
    s.sv(50, "cs", "light", 2, '"abc"')
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp_order(1, "tableset kp.general 3 len=11 first value", "tableset kp.general 3 len=12 second value")
    s.expect_kpnp_count(1, "tableset kp.general 3 ", 2)
    s.expect_kpnp(1, "tableset kp.lightstyles 2 len=3 abc")
    s.expect_kpnp(1, f"seen e={s.first} ")
    s.expect_kpnp(1, f"event sound entity={s.first} ")
    # an entry of each table arrives after the first snapshot, so after the client entered, and before its use
    s.expect_kpnp_order(1, "snap n=", "tableset kp.models ", f"seen e={s.first} ")
    s.expect_kpnp_order(1, "snap n=", "tableset kp.sounds ", f"event sound entity={s.first} ")
    s.expect_kpnp_order(1, "snap n=", "tableset kp.general 3 len=11 first value")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect(1, "free", 5400)
    s.expect_gaps(1)
    return s


@scenario
def game_words() -> Scenario:
    """A protocol 32 client sends words only a game library knows (`gamecmd`, which the input file's reader allows
    apart from `cmd`'s list): "boost 3" and "wavehand". The server hands each to the game as a client's forwarded
    command; the stub game does not know them and tells the client so."""
    s = new(game_words, 4000)
    p = s.client(500)
    s.client(700).move(MOVE_MSEC)
    p.move(1000)
    p.gamecmd("boost 3")
    p.move(500)
    p.gamecmd("wavehand")
    p.move(1500)
    s.expect_ge_count(2, "ClientCommand", "ent=1")
    s.expect_got(1, "boost")
    s.expect_got(1, "wavehand")
    s.expect(1, "spawned", 3500)
    s.expect(2, "spawned", 3500)
    return s


@scenario
def kpnp_game_words() -> Scenario:
    """A KPNP client sends the same words as a console command ("boost 3", "wavehand"): the server hands each to the
    game as it does a protocol 32 client's, with its arguments, and the stub game answers it."""
    s = new(kpnp_game_words, 4000)
    s.set("sv_kpnp", "1")
    k = s.client(500, 3800, options=("kpnp",))
    s.client(700).move(MOVE_MSEC)
    k.move(1000, yaw=90, fwd=30)
    k.gamecmd("boost 3")
    k.move(500, yaw=90, fwd=30)
    k.gamecmd("wavehand")
    k.move(1500, yaw=270, fwd=30)
    s.expect_kpnp(1, "accepted")
    s.expect_ge_count(2, "ClientCommand", "ent=1")
    s.expect_kpnp(1, "legacy msgs=12 print=Unknown command ?boost?")
    s.expect_kpnp(1, "legacy msgs=12 print=Unknown command ?wavehand?")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3500)
    s.expect(2, "spawned", 3500)
    return s


@scenario
def kpnp_signon_cmd() -> Scenario:
    """A KPNP client sends, as console commands, every sign-on and download command of protocol 32 that the server's
    table of commands holds (new, configstrings 0, baselines 0, begin, spawnack, download maps/x.bsp, nextdl, download2,
    download3, download4, download5 maps/x.bsp, nextdl2: twelve), "begin" twice more with a byte 0xFF, before it
    (0xFF, "begin 7") and between it and its argument ("begin", 0xFF, "5"), and the chat line "say xy", 0xFF, "zw";
    then "players". (An input file cannot hold those commands, so the option signon sends them for the input file's
    "say signon".) The server cuts a KPNP client's command at its first 0xFF, where protocol 32's reader ends a
    string, so no byte a protocol 32 client could not send reaches the game. The first form is then an empty command,
    which goes to the game as a protocol 32 client's would; the second is "begin" and is ignored with the twelve:
    thirteen are counted in the close line (signon_ignored); the chat line is "say xy". The game is told of the empty
    command, the chat line and "players", of no second ClientBegin and of no ClientConnect. The server's console and
    what a protocol 32 client in the level is sent hold "xy" and never "zw". The KPNP client leaves with its CLOSE."""
    s = new(kpnp_signon_cmd, 5000)
    s.set("sv_kpnp", "1")
    k = s.client(500, 4500, options=("kpnp", "signon"))
    s.client(700).move(MOVE_MSEC)
    k.move(1000)
    k.cmd("say signon")
    k.move(1000)
    k.cmd("players")
    k.move(2000)
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp_count(1, "signon sent=15", 1)
    s.expect_kpnp(1, "legacy msgs=12,12 print=1 bot01 print=2 bot02")  # "players" is answered
    s.expect_left(1)
    s.expect_log("kpnp.closed", "client=bot01", "signon_ignored=13")
    s.expect_clean(1)
    s.expect_ge_count(1, "ClientBegin", "ent=1")
    s.expect_ge_count(1, "ClientConnect", "ent=1")
    s.expect_ge_count(3, "ClientCommand", "ent=1")  # the empty command, "say xy" and "players"; none of the thirteen
    s.expect_con("bot01: xy")
    s.expect_no_con("xy", "zw")
    s.expect_got(2, "bot01: xy")
    s.expect_no_got(2, "zw")
    s.expect(1, "spawned", 4000)
    s.expect(1, "free", 4900)
    s.expect(2, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_view_cut() -> Scenario:
    """Two KPNP clients, one stating that it holds 64 entities, play in a level with an entity numbered 70. The game
    plays a sound from entity 70 and one from the first entity after the clients. The first client is sent no entity
    numbered 64 or above and no sound from one (entity 63 is sent, 64 is not), and stays connected; the second is sent
    both. The server's close line counts the entities left out (cut_entities) for the first and none for the second."""
    s = new(kpnp_view_cut, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, 5000, options=("kpnp", "view=64")).move(MOVE_MSEC)
    s.client(700, 5000, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.sv(0, "spawn", 70, BALL, 180, 64, 0)
    s.sv(0, "spawn", 63, BOX, 170, 64, 0)  # the last number the first client holds
    s.sv(0, "spawn", 64, BOX, 190, 64, 0)  # the first it does not
    s.sv(30, "sound", s.first, 1, "gen/low.wav", 1, 1, 0)
    s.sv(31, "sound", 70, 1, "gen/high.wav", 1, 1, 0)
    for number in (1, 2):
        s.expect_kpnp(number, "accepted")
        s.expect_kpnp(number, f"seen e={s.first} ")
        s.expect_kpnp(number, f"event sound entity={s.first} ")
        s.expect_clean(number)
        s.expect_gaps(number)
        s.expect_left(number)
    s.expect_kpnp(1, "seen e=63 ")
    s.expect_no_kpnp(1, "seen e=64 ")
    s.expect_kpnp(2, "seen e=63 ")
    s.expect_kpnp(2, "seen e=64 ")
    s.expect_kpnp(2, "seen e=70 ")
    s.expect_kpnp(2, "event sound entity=70 ")
    s.expect_no_kpnp(1, "seen e=70 ")
    s.expect_no_kpnp(1, "event sound entity=70 ")
    s.expect_no_kpnp(1, "closed reason=2")
    # the server counts what it left out: entities 64 and 70 for the first client, none for the second
    s.expect_no_log("kpnp.closed", "client=bot01", "cut_entities=0")
    s.expect_log("kpnp.closed", "client=bot02", "cut_entities=0")
    s.expect(1, "spawned", 4500)
    s.expect(2, "spawned", 4500)
    return s


@scenario
def kpnp_garbled() -> Scenario:
    """A KPNP client damages its first INPUT with commands: the count of commands is more than the protocol allows. The
    server's library closes the connection as a protocol error (reason 1) and the slot is free; the server runs on,
    and a protocol 32 client beside it plays to the end. (AddressSanitizer at integration is the real check.)"""
    s = new(kpnp_garbled, 5000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp", "garble")).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp(1, "garbled")
    s.expect_kpnp(1, "closed reason=1")
    s.expect_log("kpnp.closed", "client=bot01", "reason=protocol", "cause=protocol", "INPUT_BAD=1")
    s.expect(1, "free", 3500)
    s.expect(2, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_overflow() -> Scenario:
    """The game sends a KPNP client more reliable text in one frame than the server's queue for it can hold: the server
    drops the client at the send, printing that it overflowed, as it does a protocol 32 client whose reliable buffer
    is full; the game's calls that sent the text return, and the game and the protocol 32 client beside it play on."""
    s = new(kpnp_overflow, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    for _ in range(40):  # 8,000 prints: twice what the queue holds
        s.sv(30, "flood", 1, 200, '"a line of sixty characters to fill the reliable message buffer"')
    s.expect_kpnp(1, "accepted")
    s.expect_con("bot01 overflowed")
    s.expect_kpnp(1, "closed reason=0 cause=1")
    s.expect(1, "spawned", 2500)
    s.expect(1, "free", 4500)
    s.expect(2, "spawned", 5500)
    s.expect_gaps(1)
    return s


FLOW_FILL, FLOW_BYTES = 40, 1000  # kpnp_hud_flow's elements, and the text of each
FLOW_RATE = 25000  # the rate its HUD client states, bytes a second
HUD_RECORD = 64  # what the server's budget counts for a HUD record besides its text (server/sv_kpnphud.c)
HUD_BURST = 2048  # the most the server's budget holds at once (server/sv_kpnphud.c)
MSGK_HUD_ELEMENT, MSGK_HUD_CONTENT = 5, 6  # the HUD's event classes (qcommon/msg_kpnp.h), as the event lines name them


@scenario
def kpnp_hud_flow() -> Scenario:
    """Two KPNP clients, one with the option hud: the server's HELLO lists KP_DRAFT_HUD_1 for that one only. The game
    looks the extension up as the level spawns (hudtable); Shown answers OK for the first and NOT_SHOWN for the second.
    In one frame the game fills 40 elements of 1,000 bytes of text each for the first (hudfill), and it prints a
    reliable line to both clients in every frame while the records go out. The records reach the first client in their
    order, every element before any slot, over the following frames: the server sends within half the client's stated
    rate and at most 2,048 bytes at once, so the records arrive over more than 30 snapshots, not at once. Every print
    arrives, neither client is dropped, the server's close line for the first counts its 80 records with hud_unsent=0,
    and the second is sent no record."""
    fill, prints = 30, 40  # the fill's frame; the frames with a print, past the last record's
    s = new(kpnp_hud_flow, 9000)
    s.set("sv_kpnp", "1")
    s.client(500, 8500, options=("kpnp", "hud", f"rate={FLOW_RATE}")).move(MOVE_MSEC)
    s.client(700, 8500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "hudtable")
    s.sv(fill, "hudshown", 0, 1)
    s.sv(fill, "hudshown", 1, 1)
    s.sv(fill, "hudfill", 0, FLOW_FILL, FLOW_BYTES)
    for i in range(prints):
        s.sv(fill + i, "print", 2, f'"fill {i:02d}"')  # (PRINT_HIGH)
    s.expect_con("hudshown 0 1 0")
    s.expect_con("hudshown 1 1 1")
    s.expect_con(f"hudfill 0 {FLOW_FILL} {FLOW_BYTES} 0")
    s.expect_kpnp(1, "ext name=KP_DRAFT_HUD_1")
    s.expect_no_kpnp(2, "ext name=KP_DRAFT_HUD_1")
    element, content = f"event class={MSGK_HUD_ELEMENT} ", f"event class={MSGK_HUD_CONTENT} "
    s.expect_kpnp_count(1, element, FLOW_FILL)
    s.expect_kpnp_count(1, content, FLOW_FILL)
    s.expect_kpnp_order(1, *[element] * FLOW_FILL, *[content] * FLOW_FILL)
    # The server may send 2,048 bytes at once and 1,250 more each frame (half of 25,000 bytes a second, at 10 frames a
    # second). The records cost 40 * 64 + 40 * (1,000 + 64) = 45,120 bytes, more than the first frame's 2,048, so the
    # rest take (45,120 - 2,048) / 1,250 = 34 frames, a snapshot each; two fewer are asked for, as a margin.
    cost = FLOW_FILL * HUD_RECORD + FLOW_FILL * (FLOW_BYTES + HUD_RECORD)
    spread = (cost - HUD_BURST) // (FLOW_RATE // 20) - 2
    s.expect_kpnp_order(1, content, *["snap n="] * spread, content)
    for number in (1, 2):
        for i in range(prints):
            s.expect_kpnp_holds(number, f"print=fill {i:02d}")
        s.expect_kpnp(number, "accepted")
        s.expect_clean(number)
        s.expect_left(number)
        s.expect_gaps(number)
        s.expect(number, "spawned", 8000)
    s.expect_no_kpnp(2, element)
    s.expect_no_kpnp(2, content)
    s.expect_no_con("overflowed")
    s.expect_log("kpnp.closed", "client=bot01", f"hud_records={2 * FLOW_FILL} hud_unsent=0 stepbacks=")
    s.expect_log("kpnp.closed", "client=bot02", "hud_records=0 hud_unsent=0 stepbacks=")
    return s


BIND_TABLE = "name=KP_hud_binding entries=1024"  # the scripted KPNP client's line of the table's declaration, in part
BIND_SET = "tableset KP_hud_binding "  # and the start of its line for one entry of the table
HUD_OK, HUD_BAD_VALUE, HUD_NO_MODULE = 0, 3, 7  # Bind's statuses (game/kp_hud.h) the scenario shows
HUD_BIND_SOURCE_SPEED, HUD_BIND_SOURCE_RECORD_INT, HUD_BIND_KIND_NUMBER = 3, 2, 1  # a binding's sources and kinds


def float_bits(value: float) -> int:
    """a float's 32 bits read as an unsigned number, as a binding's value writes factor, limit and hold"""
    return int(struct.unpack("<I", struct.pack("<f", value))[0])


def bind_words(stat: int, source: int, index: int, factor: float, base: int) -> tuple[float, ...]:
    """the words of a hudbind line after the binding number: a number in the normal movement type (0)"""
    return (stat, 0, source, index, HUD_BIND_KIND_NUMBER, factor, base, 0, 0, 0)


def bind_value(stat: int, source: int, index: int, factor: float, base: int) -> str:
    """the value of such a binding's table entry: its record's fields after size, as decimal numbers"""
    fields = (stat, 0, source, index, HUD_BIND_KIND_NUMBER, float_bits(factor), base, 0, float_bits(0), float_bits(0))
    return " ".join(str(f) for f in fields)


def bind_entry(entry: int, value: str) -> str:
    """the scripted KPNP client's line for entry of the binding table: its length and value"""
    return f"{BIND_SET}{entry} len={len(value)} {value}".rstrip()


def bind_line(binding: int, words: tuple[float, ...] | str, status: int) -> str:
    """the console line of the stub game's hudbind of binding with those words, and the status Bind answered"""
    text = words if isinstance(words, str) else " ".join(str(w) for w in words)
    return f"hudbind {binding} {text} {status}"


@scenario
def kpnp_hud_bind() -> Scenario:
    """A game's stat bindings (game/kp_hud.h, Bind) over KPNP, on a level with no movement module. The game looks
    KP_DRAFT_HUD_1 up and binds stat 15 to the player's speed across the ground as the map spawns (binding 0): the
    server declares the table KP_hud_binding of 1,024 entries and the client is sent entry 0 with the level. At server
    frame 30 binding 1 (stat 17, all three axes, a factor of 0.5 and a base of 10) is one more entry, sent as it is
    bound; a duplicate (binding 2, stat 15 in the same movement type: BAD_VALUE) and a record source (binding 3: the
    server runs no movement module, NO_MODULE) are refused and send nothing. A second client that joins at 4 seconds
    is sent both held entries with the level, in the order of their numbers. At frame 60 the game empties binding 1
    (hudbind 1 -): both clients get entry 1 again, empty. At frame 80 the game changes the map: the new level's
    bindings are empty, so that binding 2, the same stat and movement type as the old binding 0, is accepted and sent
    as entry 2, and nothing else of the first level is sent again. Each client is sent four entries in all; neither is
    dropped."""
    level = "level serial="  # a level's line, whatever its serial
    ready = "ready serial="  # the end of a level's declarations
    at_spawn, mid_level = (15, HUD_BIND_SOURCE_SPEED, 0, 1, 0), (17, HUD_BIND_SOURCE_SPEED, 1, 0.5, 10)
    next_level = (15, HUD_BIND_SOURCE_SPEED, 0, 2, -5)
    s = new(kpnp_hud_bind, 13000)
    s.set("sv_kpnp", "1")
    s.client(500, 12500, options=("kpnp",)).move(MOVE_MSEC)
    s.client(4000, 12500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "hudtable")
    s.sv(0, "hudbind", 0, *bind_words(*at_spawn))
    s.sv(30, "hudbind", 1, *bind_words(*mid_level))
    s.sv(35, "hudbind", 2, *bind_words(*at_spawn))
    s.sv(36, "hudbind", 3, *bind_words(18, HUD_BIND_SOURCE_RECORD_INT, 0, 1, 0))
    s.sv(60, "hudbind", 1, "-")
    s.sv(80, "changemap", MAP)
    next_map(s, "hudtable")
    next_map(s, "hudbind", 2, *bind_words(*next_level), frame=10)
    s.expect_con(bind_line(0, bind_words(*at_spawn), HUD_OK))
    s.expect_con(bind_line(1, bind_words(*mid_level), HUD_OK))
    s.expect_con(bind_line(2, bind_words(*at_spawn), HUD_BAD_VALUE))
    s.expect_con(bind_line(3, bind_words(18, HUD_BIND_SOURCE_RECORD_INT, 0, 1, 0), HUD_NO_MODULE))
    s.expect_con(bind_line(1, "-", HUD_OK))
    s.expect_con(bind_line(2, bind_words(*next_level), HUD_OK))
    entry0 = bind_entry(0, bind_value(*at_spawn))
    entry1 = bind_entry(1, bind_value(*mid_level))
    entry2 = bind_entry(2, bind_value(*next_level))
    # the first client is sent entry 1 as it is bound; the late joiner with its level
    s.expect_kpnp_order(1, level, entry0, ready, entry1, bind_entry(1, ""), level, ready, entry2)
    s.expect_kpnp_order(2, level, entry0, entry1, ready, bind_entry(1, ""), level, ready, entry2)
    for number in (1, 2):
        s.expect_kpnp(number, "accepted")
        s.expect_kpnp_holds(number, BIND_TABLE)
        s.expect_kpnp_count(number, BIND_SET, 4)
        s.expect_no_kpnp(number, BIND_SET + "3 ")
        s.expect_clean(number)
        s.expect_left(number, levels=True)
        s.expect_gaps(number)
    s.expect(1, "spawned", 3500)
    s.expect(2, "spawned", 7000)
    s.expect_no_con("overflowed")
    return s


# ---- KPNP on a map that protocol 32 clients can't play, and a level change on one connection ----

REFUSED = "print\\x0aThis client can't play the map {} over the network."  # a refusal's sentence, as the log has it
KPNP_END = " (kpnp=1)\\x0a"  # what a server with KPNP adds to a refusal of a connect request (KP-RFC 0003 4.3)
CLOSED_CONSOLE = "The map {} can't be played over the original network protocol: only KPNP clients can join."


@scenario
def kpnp_closed_join() -> Scenario:
    """On a map of the QBSP layout (gen_rooms_q), which protocol 32 clients can't play, a KPNP client joins: its LEVEL
    has the open bit clear, it enters, walks and sees the box, and leaves with its CLOSE (reason 0, no class it could
    not hold, no fault); the one byte of area bits is logged once. A protocol 32 client that asks meanwhile is
    refused with the sentence and KPNP's ending, and has no slot."""
    s = new(kpnp_closed_join, 7000)
    s.map = "gen_rooms_q"
    s.set("sv_kpnp", "1")
    walk(s.client(500, 5500, options=("kpnp",)), [(1000, 0, 40, 0, 0), (1000, 180, 40, 0, 0)], 4000)
    s.client(1500).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.expect_con(CLOSED_CONSOLE.format("gen_rooms_q"))
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp(1, "level serial=1 map=gen_rooms_q open=0")
    s.expect_kpnp(1, "entered serial=1")
    s.expect_kpnp(1, f"seen e={s.first} ")
    s.expect_kpnp(1, "vis bytes=1")
    s.expect_kpnp_count(1, "vis bytes=", 1)
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3500)
    s.expect(1, "free", 6500)
    s.expect_sent(2, REFUSED.format("gen_rooms_q") + KPNP_END)
    s.expect(2, "free", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_closed_areas() -> Scenario:
    """On a map of 3,001 areas (gen_areas), whose area bits are 376 bytes where protocol 32 holds 255, a KPNP client
    joins and plays: every snapshot carries the 376 bytes (the client logs a length when it changes, so once), and the
    connection closes only with the client's own CLOSE, never for the size."""
    s = new(kpnp_closed_areas, 6000)
    s.map = "gen_areas"
    s.set("sv_kpnp", "1")
    walk(s.client(500, 4500, options=("kpnp",)), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3500)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp(1, "vis bytes=376")
    s.expect_kpnp_count(1, "vis bytes=", 1)
    s.expect_kpnp(1, "snap n=")
    s.expect_no_kpnp(1, "closed reason=2")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_closed_refusals() -> Scenario:
    """With sv_kpnp 1, requests to join a map protocol 32 clients can't play (the twins of closed_level_refusal,
    closed_level_by_areas and closed_level_short_request): a protocol 32 client is refused with the sentence and KPNP's
    ending, on a map of the QBSP layout and on one of 301 areas; a request too short for the whole is cut from the end
    of the sentence, the ending kept (the shortest request a client can send after its challenge is over the 20 bytes
    below which there is no answer, so that case is the library's own test); and two requests that carry a connect word
    the library refuses, kpnp=x (malformed) and kpnp=999 (no common version), are refused by the library with the
    print before the slot search, as one with no word is: the game hears of no connection from either."""
    s = new(kpnp_closed_refusals, 9000)
    s.map = "gen_rooms_q"
    s.set("sv_kpnp", "1")
    s.client(500).move(MOVE_MSEC)
    short = s.client(1000)
    short.lines = ["info " + quoted("\\name\\a")]
    short.move(MOVE_MSEC)
    s.client(1500, options=("kpnp", "word=kpnp=x")).move(MOVE_MSEC)
    s.client(2000, options=("kpnp", "word=kpnp=999")).move(MOVE_MSEC)
    s.op(5000, "map gen_areas_i")
    s.client(6500).move(MOVE_MSEC)
    s.expect_con(CLOSED_CONSOLE.format("gen_rooms_q"))
    s.expect_con(CLOSED_CONSOLE.format("gen_areas_i"))
    s.expect_sent(1, REFUSED.format("gen_rooms_q") + KPNP_END)
    s.expect_sent(2, "print\\x0aThis client can't ")
    s.expect_sent_ends(2, KPNP_END)
    s.expect_no_sent(2, "print\\x0aThis client can't play")
    for number in (3, 4):
        s.expect_no_kpnp(number, "accepted")
        s.expect_sent(number, REFUSED.format("gen_rooms_q") + KPNP_END)
        s.expect_ge_count(0, "ClientConnect", f"10.0.0.{number}:")
    s.expect_sent(5, REFUSED.format("gen_areas_i") + KPNP_END)
    for number, time in ((1, 4000), (2, 4000), (3, 4000), (4, 4000), (5, 8500)):
        s.expect(number, "free", time)
    return s


@scenario
def kpnp_closed_change() -> Scenario:
    """A KPNP client and a protocol 32 client are in the game on an open map when the operator changes to a map protocol
    32 clients can't play (gamemap): the protocol 32 client gets the in-game print, without KPNP's ending (that is
    only for a refusal of a connect request), and is disconnected, while the KPNP client stays on its connection,
    is sent the level (serial 2, open bit clear) and plays on. A protocol 32 client that asks then is refused with
    the ending. The operator changes back (gamemap): the KPNP client is sent serial 3, and a protocol 32 client that
    asks is let in."""
    s = new(kpnp_closed_change, 15000)
    s.set("sv_kpnp", "1")
    walk(s.client(500, 13000, options=("kpnp",)), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 12000)
    walk(s.client(700), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3300)
    s.client(6000).move(MOVE_MSEC)
    s.client(10000).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.op(4000, "gamemap gen_rooms_q")
    s.op(8000, "gamemap gen_rooms")
    s.expect_con(CLOSED_CONSOLE.format("gen_rooms_q"))
    s.expect_kpnp_order(
        1,
        "level serial=1 map=gen_rooms open=1",
        "entered serial=1",
        "level serial=2 map=gen_rooms_q open=0",
        "ready serial=2",
        "entered serial=2",
        "snap n=",
        "level serial=3 map=gen_rooms open=1",
        "entered serial=3",
    )
    s.expect_kpnp_count(1, "closed reason=", 1)  # its own CLOSE, at the end
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_no_kpnp(1, "fault")
    for time in (3500, 7500, 11500):
        s.expect(1, "spawned", time)
    s.expect(2, "spawned", 3000)
    s.expect(2, "zombie", 4500)
    s.expect(2, "free", 8000)
    s.expect_got(2, "This client can't play the map gen_rooms_q over the network.")
    s.expect_no_got(2, "(kpnp=1)")
    s.expect_sent(3, REFUSED.format("gen_rooms_q") + KPNP_END)
    s.expect(3, "free", 7500)
    s.expect(4, "spawned", 13500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_ping() -> Scenario:
    """The datagrams to a KPNP client are delayed by 150 milliseconds from the tenth on, so that its connection's round
    trip is about that: the ping a status reply gives for it is that round trip, in milliseconds, not the 0 of a
    connection with no sample, and is within 30 milliseconds of the smoothed round trip in the server's close line."""
    s = new(kpnp_ping, 10000)
    s.set("sv_kpnp", "1")
    s.client(500, 9000, options=("kpnp",)).move(MOVE_MSEC)
    s.net("delay s2c 1 10..9999 by 150")
    q = s.client(6500, query=True)
    q.oob("status")
    q.wait(1500)
    q.oob("status")
    s.expect_kpnp(1, "accepted")
    s.expect_status_ping(2, "bot01", 100, 260)
    s.expect_status_rtt(2, "bot01", 30)
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_limits_high() -> Scenario:
    """Two KPNP clients state a maximum of entities above what the server's game has: the greatest a client can state
    (4,294,967,295) and 100,000. The server cuts what it holds at its own MAX_EDICTS, so both are accepted, play, and
    are sent the entity with the highest number the game can have (2,047) and a sound from it; neither is closed. (A
    limit above the range the protocol allows is read as the greatest by the library, which the library's client cannot
    state: that case is the library's own test.)"""
    s = new(kpnp_limits_high, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, 5000, options=("kpnp", "view=4294967295")).move(MOVE_MSEC)
    s.client(700, 5000, options=("kpnp", "view=100000")).move(MOVE_MSEC)
    s.sv(0, "spawn", 2047, BOX, 160, 64, 0)
    s.sv(30, "sound", 2047, 1, "gen/low.wav", 1, 1, 0)
    for number in (1, 2):
        s.expect_kpnp(number, "accepted")
        s.expect_kpnp(number, "seen e=2047 ")
        s.expect_kpnp(number, "event sound entity=2047 ")
        s.expect_no_kpnp(number, "closed reason=2")
        s.expect_left(number)
        s.expect_clean(number)
        s.expect(number, "spawned", 4500)
        s.expect_gaps(number)
    return s


# ---- the files of a level over KPNP (KP-RFC 0003 12): kpnp_files_*, and protocol 32's downloads of models ----

FILE_MAP = f"maps/{svfiles.MAP}.bsp"
FETCH_MAP = f"fetch={svfiles.MAP}.bsp"
FILE_SOUNDS = (svfiles.SOUND_TICK, svfiles.SOUND_SPACE, svfiles.SOUND_LONG, svfiles.SOUND_EMPTY)
BESIDE = ("glb", "md3", "frames", "eject")  # the files of other formats beside the original model, never listed
SOLO = tuple(f"{svfiles.SOLO}.{ext}" for ext in ("glb", "frames", "eject"))  # a model that is only a glb, listed whole
WANT = "file want path="  # a kpnp line of a client that logs its manifest (files, fetch, skip, alter, stop or damage)
DONE = "file done path="


def files_level(s: Scenario, *, big: bool = False) -> None:
    """a level of the QBSP layout whose game names a model with files of the other formats and their sidecars beside
    it, a model that is only a glb (its .frames and .eject beside it), a player model, a picture in a pak, and sounds:
    one with a space in its path, one with a 64-byte path, an empty one (and a large one with big); the files are loose
    files of the server's own game folder (svfiles.py)"""
    s.map = svfiles.MAP
    s.set("sv_kpnp", "1")
    s.set("allow_download", "1")
    names = [*FILE_SOUNDS, *([svfiles.SOUND_BIG] if big else [])]
    s.content = {
        k: v
        for k, v in svfiles.content().items()
        if k.startswith((svfiles.MODEL, svfiles.SOLO, "players/")) or k in names
    }
    s.sv(0, "model", f"{svfiles.MODEL}.mdx")
    s.sv(0, "model", f"{svfiles.SOLO}.glb")
    s.sv(0, "model", svfiles.PLAYER)
    s.sv(0, "image", "/pics/gen_dlpak.tga")
    for i, path in enumerate(names, 1):
        s.sv(0, "cs", "sound", i, f'"{svfiles.sound_name(path)}"')


def files_left(s: Scenario, number: int, *, levels: bool = False) -> None:
    """the KPNP client number entered, left with its own CLOSE and neither it nor the server saw a fault"""
    s.expect_left(number, levels=levels)
    s.expect_clean(number)
    s.expect_no_kpnp(number, "file failed")


@scenario
def kpnp_files_manifest() -> Scenario:
    """On a level of the QBSP layout the game names a model with files of the other formats beside it, a model that is
    only a glb, a player model, a picture in a pak and four sounds. The server's file list holds the map first, needed
    and in-band, then the model and its skin, the glb with its .frames and .eject, and the sounds, every entry but the
    map in-band only, each with its length and hash; no file beside the original model (a server never offers a
    replacement of a model), no file out of a pak, no player model and no empty file. The list the log writes is the
    server's own, before the protocol's path rules: it holds the sound with a space in its path, which is not sent and
    is counted in left_out_path; the one with a 64-byte path is left out and counted in left_out. The KPNP client is
    sent each entry (its length, hash and flags), holds every one, enters and leaves."""
    s = new(kpnp_files_manifest, 6000)
    files_level(s)
    s.client(500, 5000, options=("kpnp", "files")).move(MOVE_MSEC)
    s.expect_file_order(
        f"path={FILE_MAP} ", f"path={svfiles.MODEL}.mdx ", f"path={svfiles.SOLO}.glb ", f"path={svfiles.SOUND_TICK} "
    )
    s.expect_file(f"path={FILE_MAP} ", "flags=3")
    s.expect_file_count(1, "flags=3")
    s.expect_file_count(0, "flags=1")
    s.expect_file_count(0, "flags=0")
    for path in (f"{svfiles.MODEL}.mdx", f"{svfiles.MODEL}.tga", *SOLO, svfiles.SOUND_TICK, svfiles.SOUND_SPACE):
        s.expect_file(svfiles.entry(path), "flags=2")
    for ext in BESIDE:
        s.expect_no_file(f"path={svfiles.MODEL}.{ext} ")
    s.expect_no_file(f"path={svfiles.SOUND_EMPTY} ")
    s.expect_no_file("path=players/")
    s.expect_no_file("gen_dlpak")
    s.expect_no_file("path=sound/kpf/ww")
    s.expect_log("kpnp.manifest", "left_out_path=1", "left_out=1")
    s.expect_kpnp(1, f"{WANT}{FILE_MAP} serial=1 entry=0 ")
    for path in SOLO:
        s.expect_kpnp(1, f"{WANT}{path} serial=1 ")
    for ext in BESIDE:
        s.expect_no_kpnp(1, f"{WANT}{svfiles.MODEL}.{ext} ")
    s.expect_no_kpnp(1, f"{WANT}{svfiles.PLAYER} ")
    s.expect_no_kpnp(1, f"{WANT}{svfiles.SOUND_SPACE} ")
    s.expect_kpnp(1, f"file answer path={FILE_MAP} serial=1 entry=0 have")
    s.expect_kpnp_order(1, "ready serial=1", "entered serial=1")
    files_left(s, 1)
    s.expect(1, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_files_fetch() -> Scenario:
    """The KPNP client fetches the map of the level, the model's original and the model that is only a glb with its
    .frames and .eject, and holds the rest: each fetch ends with the library's DONE, in the server's order, the whole
    of it before the client enters. A second client, later, finds all of them in what the first fetched and fetches
    none."""
    s = new(kpnp_files_fetch, 10000)
    files_level(s)
    fetch = (FETCH_MAP, f"fetch={svfiles.MODEL}.mdx", f"fetch={svfiles.SOLO}.")
    s.client(500, 4500, options=("kpnp", *fetch)).move(MOVE_MSEC)
    s.client(5500, 8500, options=("kpnp", *fetch)).move(MOVE_MSEC)
    content = svfiles.content()
    dones = [
        f"{DONE}{FILE_MAP} bytes=",
        f"{DONE}{svfiles.MODEL}.mdx bytes={len(content[f'{svfiles.MODEL}.mdx'])} ",
        *(f"{DONE}{path} bytes={len(content[path])} " for path in SOLO),
    ]
    s.expect_kpnp_order(1, *dones)
    for done in dones:
        s.expect_kpnp_order(1, done, "entered serial=1")
    s.expect_no_kpnp(1, f"{DONE}{svfiles.SOUND_TICK} ")
    s.expect_kpnp(2, f"file answer path={FILE_MAP} serial=1 entry=0 have")
    s.expect_no_kpnp(2, DONE)
    s.expect_kpnp(2, "entered serial=1")
    for number in (1, 2):
        files_left(s, number)
        s.expect_gaps(number)
    s.expect(1, "spawned", 4000)
    s.expect(2, "spawned", 8000)
    return s


@scenario
def kpnp_files_resume() -> Scenario:
    """The first KPNP client fetches the map and leaves with its own CLOSE once 6,000 bytes of it are held, before it
    enters. The second asks for the map again with the bytes the first held, is asked for them by the library
    (FILE_RESUME), gives them back and is sent the rest: the library's DONE checks the hash of the whole, and the
    client enters."""
    s = new(kpnp_files_resume, 11000)
    files_level(s)
    s.client(500, options=("kpnp", FETCH_MAP, "stop=6000")).move(MOVE_MSEC)
    s.client(4000, 9000, options=("kpnp", FETCH_MAP)).move(MOVE_MSEC)
    s.expect_kpnp(1, f"file stop path={FILE_MAP} held=")
    s.expect_kpnp(1, "closed reason=0 cause=2")
    s.expect_no_kpnp(1, "entered")
    s.expect_no_kpnp(1, "fault")
    s.expect_log("kpnp.closed", "client=bot01", "reason=finished", "by_peer=1")
    s.expect_kpnp(2, f"file answer path={FILE_MAP} serial=1 entry=0 fetch from=")
    s.expect_no_kpnp(2, f"file answer path={FILE_MAP} serial=1 entry=0 fetch from=0")
    s.expect_kpnp_order(
        2, f"file resume path={FILE_MAP} serial=1 entry=0 from=", f"{DONE}{FILE_MAP} bytes=", "entered serial=1"
    )
    files_left(s, 2)
    s.expect_gaps(1)
    s.expect_gaps(2)
    s.expect(2, "spawned", 8000)
    return s


@scenario
def kpnp_files_resume_damaged() -> Scenario:
    """The first KPNP client leaves once 6,000 bytes of the map are held. The second resumes the fetch but damages the
    bytes it holds before it gives them back: the library's check of the whole fails the entry, and as the level
    cannot be played without its map the connection is closed with reason 5, before it enters. The third, with
    nothing held any more, fetches the map from its first byte and enters."""
    s = new(kpnp_files_resume_damaged, 12000)
    files_level(s)
    s.client(500, options=("kpnp", FETCH_MAP, "stop=6000")).move(MOVE_MSEC)
    s.client(4000, options=("kpnp", FETCH_MAP, "damage")).move(MOVE_MSEC)
    s.client(6000, 10500, options=("kpnp", FETCH_MAP)).move(MOVE_MSEC)
    s.expect_kpnp_order(
        2,
        f"file resume path={FILE_MAP} serial=1 entry=0 from=",
        f"file damaged path={FILE_MAP}",
        f"file failed path={FILE_MAP} ",
        "closed reason=5 cause=",
    )
    s.expect_no_kpnp(2, "entered")
    s.expect_no_kpnp(2, "fault")
    s.expect_no_kpnp(2, f"{DONE}{FILE_MAP} ")
    s.expect_kpnp(3, f"file answer path={FILE_MAP} serial=1 entry=0 fetch from=0")
    s.expect_kpnp_order(3, f"{DONE}{FILE_MAP} bytes=", "entered serial=1")
    files_left(s, 3)
    s.expect(3, "spawned", 10000)
    s.expect_gaps(3)
    s.expect_server_no_fault()
    return s


@scenario
def kpnp_files_offer() -> Scenario:
    """With allow_download_maps 0 the map is in the file list but not in-band (needed only): a client that asks for it
    is told at once that the server has no way to send it, and as the level cannot be played without it the library
    closes the connection with reason 5, before it enters."""
    s = new(kpnp_files_offer, 6000)
    files_level(s)
    s.set("allow_download_maps", "0")
    s.client(500, options=("kpnp", FETCH_MAP)).move(MOVE_MSEC)
    s.expect_file(f"path={FILE_MAP} ", "flags=1")
    s.expect_file_count(0, "flags=3")
    s.expect_kpnp(1, f"file failed path={FILE_MAP} ")
    s.expect_kpnp(1, "closed reason=5 cause=")
    s.expect_no_kpnp(1, "entered")
    s.expect_no_kpnp(1, "fault")
    s.expect_log("kpnp.closed", "client=bot01", "reason=file", "by_peer=1")
    s.expect_server_no_fault()
    return s


@scenario
def kpnp_files_offer_models() -> Scenario:
    """With allow_download_models 0 no model is in the file list, the glb-only model and its sidecars neither, and nor
    is the model's skin; the sounds and the map are. The client holds each entry, enters and leaves."""
    s = new(kpnp_files_offer_models, 6000)
    files_level(s)
    s.set("allow_download_models", "0")
    s.client(500, 5000, options=("kpnp", "files")).move(MOVE_MSEC)
    s.expect_no_file("path=models/")
    s.expect_no_file("path=players/")
    s.expect_file(f"path={FILE_MAP} ", "flags=3")
    s.expect_file(svfiles.entry(svfiles.SOUND_TICK), "flags=2")
    s.expect_no_kpnp(1, f"{WANT}models/")
    s.expect_kpnp(1, "entered serial=1")
    files_left(s, 1)
    s.expect(1, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_files_withdrawn() -> Scenario:
    """The operator sets allow_download_sounds 0 after the level's file list was made: the list still offers the sound
    (it is the level's), but when the client asks for its bytes the server no longer sends it and fails the entry. The
    sound is not needed, so the client enters and plays on; the connection is not closed."""
    s = new(kpnp_files_withdrawn, 6000)
    files_level(s)
    s.op(300, "set allow_download_sounds 0")
    s.client(500, 5000, options=("kpnp", f"fetch={svfiles.SOUND_TICK}")).move(MOVE_MSEC)
    s.expect_file(svfiles.entry(svfiles.SOUND_TICK), "flags=2")
    s.expect_kpnp(1, f"file failed path={svfiles.SOUND_TICK} ")
    s.expect_no_kpnp(1, f"{DONE}{svfiles.SOUND_TICK} ")
    s.expect_kpnp(1, "entered serial=1")
    s.expect_no_kpnp(1, "closed reason=5")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_files_altered() -> Scenario:
    """A file on the server's disk changes after the level's file list was made (the client, which shares the folder,
    adds a byte to the glb-only model when it reads the list): the client's fetch of it fails at the server, as the
    length is no longer the list's. The file is not needed, so the client enters and plays on; the connection is not
    closed."""
    s = new(kpnp_files_altered, 6000)
    files_level(s)
    glb = f"{svfiles.SOLO}.glb"
    s.client(500, 5000, options=("kpnp", f"fetch={glb}", f"alter={glb}")).move(MOVE_MSEC)
    s.expect_kpnp(1, f"file altered path={glb}")
    s.expect_kpnp(1, f"file failed path={glb} why=")
    s.expect_no_kpnp(1, f"{DONE}{glb} ")
    s.expect_kpnp(1, "entered serial=1")
    s.expect_no_kpnp(1, "closed reason=5")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 3500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_files_level_change() -> Scenario:
    """The client fetches a sound that takes about twelve seconds at the connection's rate. Four seconds in the
    operator changes the map (gamemap): the fetch ends with the level, the client is sent the next level's file list
    (the map first, as the one in which the client holds it), holds what it lists, enters that level and plays on. It
    never finishes the sound or enters the first level."""
    s = new(kpnp_files_level_change, 11000)
    files_level(s, big=True)
    s.client(500, 9000, options=("kpnp", "fetch=big.wav")).move(MOVE_MSEC)
    s.op(4000, "gamemap gen_rooms2")
    s.expect_file(f"path={svfiles.SOUND_BIG} ")
    s.expect_file("path=maps/gen_rooms2.bsp ", "flags=3")
    s.expect_kpnp_order(
        1,
        f"{WANT}{svfiles.SOUND_BIG} serial=1 ",
        "level serial=2 map=gen_rooms2 open=1",
        f"{WANT}maps/gen_rooms2.bsp serial=2 entry=0 ",
        "entered serial=2",
    )
    s.expect_no_kpnp(1, f"{DONE}{svfiles.SOUND_BIG} ")
    s.expect_no_kpnp(1, "entered serial=1")
    s.expect_no_kpnp(1, "fault")
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_files_ready_window() -> Scenario:
    """The client fetches a sound that takes about twelve seconds at the connection's rate. While it does, the game
    changes a general configuration string, registers a sound and plays it on a reliable channel: what the server
    sends the client between its READY and its ENTER (table entries, a reliable event) reaches it, the table entry
    before the sound that uses it (the client's own check), and the client, which holds its READY until the fetch is
    over, enters and leaves with no close or fault. A line the game prints to everyone is not sent to a client that has
    not entered the game (the engine's rule for a print to everyone)."""
    s = new(kpnp_files_ready_window, 17000)
    files_level(s, big=True)
    s.client(500, 15500, options=("kpnp", "fetch=big.wav")).move(MOVE_MSEC)
    s.sv(30, "print", 1, '"a print in the window"')
    s.sv(32, "cs", "general", 3, '"in the window"')
    s.sv(35, "cs", "sound", 9, '"kpf/window.wav"')
    s.sv(40, "psound", 160, 64, 24, 16, "kpf/window.wav", 1, 1)
    s.expect_kpnp_order(1, "ready serial=1", "tableset kp.general 3 ", "entered serial=1")
    s.expect_kpnp_order(1, "ready serial=1", "tableset kp.sounds 9 ", "event sound ", "entered serial=1")
    s.expect_no_kpnp(1, "a print in the window")
    s.expect_kpnp(1, f"{DONE}{svfiles.SOUND_BIG} bytes={svfiles.BIG} ")
    s.expect_no_kpnp(1, "closed reason=5")
    files_left(s, 1)
    s.expect(1, "spawned", 15000)
    s.expect_gaps(1)
    return s


@scenario
def p32_download_models() -> Scenario:
    """The server's side of protocol 32's model downloads (the client's side is the two-engine fetch test's): a
    protocol 32 client asks, with download, for the glb, md3, frames and eject files of a model, the types a server
    sends for models since they are the renderer's: each is sent, its bytes in the datagrams. Then the operator sets
    allow_download_models 0: the same asks of other files are refused (nothing of them is sent). A second client says
    it is Kingpin 1.21 (userinfo ver 121), which stores a file of these types and cannot load it: it asks for the same
    four files after the first and is answered as for a file the server does not have (none of their bytes is sent)."""
    s = new(p32_download_models, 8000)
    s.set("allow_download", "1")
    s.set("allow_download_models", "1")
    s.content = {k: v for k, v in svfiles.content().items() if "/p32" in k}
    c = s.client(500)
    c.move(1000)
    for ext in ("glb", "md3", "frames", "eject"):
        c.move(100)
        c.cmd(f"download {svfiles.P32}.{ext}")
    old = s.client(600, ver=121)
    old.move(1900)
    for ext in ("glb", "md3", "frames", "eject"):
        old.move(100)
        old.cmd(f"download {svfiles.P32}.{ext}")
    old.move(3000)
    s.op(3500, "set allow_download_models 0")
    c.move(2500)
    for ext in ("glb", "md3", "frames", "eject"):
        c.move(100)
        c.cmd(f"download {svfiles.P32}b.{ext}")
    c.move(1000)
    for ext in ("glb", "md3", "frames", "eject"):
        s.expect_got(1, svfiles.marker("p32", ext))
        s.expect_no_got(1, svfiles.marker("p32b", ext))
        s.expect_no_got(2, svfiles.marker("p32", ext))
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    return s


# ---- a movement module over KPNP (the extension of qcommon/net_kpnp.h's NETKPNP_EXT_MOVECODE) ----

MOVE_PATH = "movecode/move.wasm"  # the server's module (sv_movement), a file of the play's home folder
# what a client that cannot run the game's movement module is refused with, and the operator's console line
MODULE_REFUSED = (
    "This level needs movement-module support: use a Community Kingpin client over KPNP with cl_movecode 1."
)
MODULE_CONSOLE = (
    "The game runs a movement module: a KPNP client can join only with movement modules on (cl_movecode 1)."
)


@scenario
def kpnp_movecode() -> Scenario:
    """The server runs the test movement module (sv_movement): its console and its log say it loaded it, with its
    SHA-256, and that a KPNP client joins only with movement modules on. A KPNP client that offers the movement
    modules' extension has it active on its connection, is sent the level (not open to protocol 32 clients) with the
    movement kp.movecode and the module's SHA-256, and one entry of the level's file list whose hash is that identity:
    under the path the hash names, the module's length and hash, in-band and not needed. It fetches the module (the
    library checks the bytes against the hash) and enters; it states the lab clients' rate, since at the engine's
    25,000 bytes a second the module's fetch costs a snapshot. A KPNP client that does not offer the extension is closed
    at its HELLO with reason 3 and the sentence that says what to use, is sent no level and has no slot after. A
    protocol 32 client is refused after its challenge with the same sentence and KPNP's ending, and is sent nothing of
    the module."""
    s = new(kpnp_movecode, 7000)
    module = modfile.module_bytes()
    sha = hashlib.sha256(module).hexdigest()
    store = modfile.store_path(module)
    s.set("sv_kpnp", "1")
    s.set("sv_movement", MOVE_PATH)
    s.content = {MOVE_PATH: module}
    s.client(500, 5500, options=("kpnp", "movecode", "lab", "files", "fetch=kpmove/")).move(MOVE_MSEC)
    s.client(700, 5500, options=("kpnp", "files")).move(MOVE_MSEC)
    s.client(900).move(MOVE_MSEC)
    s.expect_con(f"Movement module {MOVE_PATH} loaded ({len(module)} bytes, SHA-256 {sha})")
    s.expect_con(MODULE_CONSOLE)
    s.expect_log_count(1, "move.module", "side=server", f"sha256={sha}", "result=loaded")
    movement = f"movement name=kp.movecode id={sha}"
    s.expect_kpnp_order(1, "connected", f"ext name={modfile.extension()}", "level serial=1", movement)
    s.expect_kpnp(1, f"level serial=1 map={MAP} open=0")
    s.expect_kpnp(1, "ext name=KP_DRAFT_MOVE_WIDE_1")  # (the engine's client offers wide movement too)
    s.expect_kpnp_count(1, "ext name=", 2)
    s.expect_kpnp_count(1, "file marked ", 1)
    s.expect_kpnp(1, f"file marked path={store} size={len(module)} hash={sha} needed=0 in_band=1 ")
    s.expect_kpnp_order(
        1, f"file answer path={store} serial=1 entry=", f"{DONE}{store} bytes={len(module)} ", "entered serial=1"
    )
    files_left(s, 1)
    s.expect_gaps(1)
    s.expect(1, "spawned", 5000)
    s.expect_kpnp(2, f"closed reason=3 cause=1 by_peer=1 text={MODULE_REFUSED} (extension {modfile.extension()})")
    s.expect_no_kpnp(2, "level serial=")
    s.expect_no_kpnp(2, "entered serial=")
    s.expect(2, "free", 3000)
    s.expect_sent(3, "print\\x0a" + MODULE_REFUSED[:40])
    s.expect_sent_ends(3, KPNP_END)
    s.expect(3, "free", 3000)
    for text in ("kpmove/", MOVE_PATH, "kp.movecode"):
        s.expect_no_got(3, text)
    return s


VEHICLE_PATH = "movecode/vehicle.wasm"  # the example vehicle module (sv_movement), a file of the play's home folder
MODES_EXT = "KP_DRAFT_MOVE_MODES_1"  # the extension of a client that runs modules which declare their movement types
ORIENTED_EXT = "KP_DRAFT_MOVE_ORIENTED_1"  # the extension of a client whose engine answers kp_trace_oriented
SPHERE_EXT = "KP_DRAFT_MOVE_SPHERE_1"  # the extension of a client whose engine answers kp_trace_sphere
MODES_REFUSED = "This server's movement module needs a newer Community Kingpin client."


@scenario
def kpnp_module_door() -> Scenario:
    """The server runs the example vehicle module (sv_movement), which declares its movement types and a state record
    and imports the oriented trace and the sphere trace. A KPNP client that offers the movement modules', the declaring
    modules', the oriented trace's and the sphere trace's extensions has five extensions active, is sent the level with
    the movement kp.movecode and the module's SHA-256, fetches the module, enters and is in the game. A client that
    lacks the sphere trace's alone is closed at its HELLO with reason 3 and the sentence that says it needs a newer
    client, naming that extension. A client that lacks more is told of each, in the order of the gates, and one that
    offers none of the four is told of all of them, with the sentence of the first. Each is sent no level, answers no
    file, does not enter and has no slot after."""
    s = new(kpnp_module_door, 7000)
    module = modfile.vehicle_bytes()
    sha = hashlib.sha256(module).hexdigest()
    store = modfile.store_path(module)
    s.set("sv_kpnp", "1")
    s.set("sv_movement", VEHICLE_PATH)
    s.content = {VEHICLE_PATH: module}
    s.client(
        500, 5500, options=("kpnp", "movecode", "modes", "oriented", "sphere", "lab", "files", "fetch=kpmove/")
    ).move(MOVE_MSEC)
    s.client(700, 5500, options=("kpnp", "movecode", "modes", "oriented", "files")).move(MOVE_MSEC)
    s.client(900, 5500, options=("kpnp", "movecode", "modes", "files")).move(MOVE_MSEC)
    s.client(1100, 5500, options=("kpnp", "movecode", "files")).move(MOVE_MSEC)
    s.client(1300, 5500, options=("kpnp", "files")).move(MOVE_MSEC)
    s.expect_con(f"Movement module {VEHICLE_PATH} loaded ({len(module)} bytes, SHA-256 {sha})")
    movement = f"movement name=kp.movecode id={sha}"
    s.expect_kpnp_order(
        1,
        "connected",
        f"ext name={MODES_EXT}",
        f"ext name={ORIENTED_EXT}",
        f"ext name={SPHERE_EXT}",
        "level serial=1",
        movement,
    )
    s.expect_kpnp(1, f"ext name={modfile.extension()}")
    s.expect_kpnp_count(1, "ext name=", 5)
    s.expect_kpnp_order(
        1, f"file answer path={store} serial=1 entry=", f"{DONE}{store} bytes={len(module)} ", "entered serial=1"
    )
    files_left(s, 1)
    s.expect_gaps(1)
    s.expect(1, "spawned", 5000)
    closed = "closed reason=3 cause=1 by_peer=1 text="
    s.expect_kpnp(2, f"{closed}{MODES_REFUSED} (extension {SPHERE_EXT})")
    s.expect_kpnp(3, f"{closed}{MODES_REFUSED} (extensions {ORIENTED_EXT}, {SPHERE_EXT})")
    s.expect_kpnp(4, f"{closed}{MODES_REFUSED} (extensions {MODES_EXT}, {ORIENTED_EXT}, {SPHERE_EXT})")
    s.expect_kpnp(
        5, f"{closed}{MODULE_REFUSED} (extensions {modfile.extension()}, {MODES_EXT}, {ORIENTED_EXT}, {SPHERE_EXT})"
    )
    for number in (2, 3, 4, 5):
        s.expect_no_kpnp(number, "level serial=")
        s.expect_no_kpnp(number, "file answer")
        s.expect_no_kpnp(number, "entered serial=")
        s.expect(number, "free", 3000)
    return s


# what the stub game prints for `moverun` (tests/game/game.c) while the server runs the example vehicle module, which
# declares 16 and 17: 1 for the types the module runs, 0 for the engine's, !2 (BAD_VALUE) for -1 and 256
VEHICLE_RUNS = "-1=!2 0=0 9=0 10=0 15=0 16=1 17=1 18=0 255=0 256=!2"
# what it prints for ModuleDeclares after that: BAD_VALUE (!2) with a NULL count, then the example module's 3 values,
# 15 float words and 2 integer words
VEHICLE_DECLARES = "null=!2 values=3 floats=15 ints=2"


@scenario
def kpnp_move_module() -> Scenario:
    """A game asks which movement types the server's movement module runs and what it declares (KP_DRAFT_MOVE_1's
    ModuleRuns and ModuleDeclares). The server runs the example vehicle module (sv_movement), which declares types 16
    and 17, 3 values and a record of 15 float and 2 integer words. Inside SpawnEntities, before any player has joined,
    the stub game's answers are: 16 and 17 run in the module, every other type from 0 to 255 is the engine's own
    movement, -1 and 256 are refused, and the counts are those three. A KPNP client that offers the extensions the
    module needs (the movement modules', the declaring modules', the oriented trace's and the sphere trace's) joins,
    enters and moves; at frame 60 the answers are the same."""
    s = new(kpnp_move_module, 7000)
    module = modfile.vehicle_bytes()
    s.set("sv_kpnp", "1")
    s.set("sv_movement", VEHICLE_PATH)
    s.content = {VEHICLE_PATH: module}
    s.sv(0, "moverun")
    s.client(
        500, 6500, options=("kpnp", "movecode", "modes", "oriented", "sphere", "lab", "files", "fetch=kpmove/")
    ).move(MOVE_MSEC)
    s.sv(60, "moverun")
    s.expect_con(f"moverun frame=0 {VEHICLE_RUNS}")
    s.expect_con(f"moverun frame=60 {VEHICLE_RUNS}")
    s.expect_con(f"movedeclares frame=0 {VEHICLE_DECLARES}")
    s.expect_con(f"movedeclares frame=60 {VEHICLE_DECLARES}")
    s.expect_no_con("moverun", "no table")
    s.expect_no_con("movedeclares", "no call")
    files_left(s, 1)
    s.expect_gaps(1)
    s.expect(1, "spawned", 5000)
    return s


@scenario
def wide_movecode() -> Scenario:
    """A movement module runs on a wide level: the server runs the test movement module (sv_movement) and the stub game
    declares its level wide, which is accepted. The level's LEVEL names the module on a wide level, kp.movecode.wide,
    with its SHA-256, and the level's file list marks the module's entry by that SHA-256. A KPNP client with movement
    modules on fetches the module, enters and moves."""
    s = new(wide_movecode, 5000)
    module = modfile.module_bytes()
    sha = hashlib.sha256(module).hexdigest()
    store = modfile.store_path(module)
    wide(s)
    s.set("sv_movement", MOVE_PATH)
    s.content = {MOVE_PATH: module}
    s.client(500, 4500, options=("kpnp", "movecode", "lab", "files", "fetch=kpmove/")).move(MOVE_MSEC)
    s.expect_con(WIDE_DECLARED)
    s.expect_con(WIDE_CONSOLE.format(MAP))
    movement = f"movement name=kp.movecode.wide id={sha}"
    s.expect_kpnp_order(1, "level serial=1", movement, "entered serial=1")
    s.expect_kpnp(1, f"file marked path={store} size={len(module)} hash={sha} needed=0 in_band=1 ")
    s.expect_no_kpnp(1, "movement name=kp.pmove.wide")
    s.expect_gaps(1)
    s.expect(1, "spawned", 4000)
    return s


# ---- wide movement (game/kp_move.h): a level the stub game declares wide, played over KPNP only ----

WIDE_MAP = "gen_wide"  # the corridor along x, from -40,000 to 40,000 (tests/replay/gen/bsp.py)
WIDE_BOUNDS = (-40000, 0, 0, 40000, 256, 256)  # the region the stub game declares: the corridor
WIDE_DECLARED = "wide declare 2 2 0"  # the stub game's two refused declarations (BAD_VALUE), then its own (OK)
WIDE_CONSOLE = "The map {} uses wide movement: only KPNP clients can join."  # a dedicated server's line
WIDE_LOCAL = "print\\x0aThis level needs KPNP: set cl_kpnp 1 and connect again."  # the local protocol 32 refusal
WIDE_MOVEMENT = f"movement name=kp.pmove.wide id={b'KP_DRAFT_MOVE_WIDE_1'.hex()}"  # the scripted client's line for it
SVC_TEMP_ENTITY, TE_EXPLOSION1 = 4, 6  # the stub game's explosion: its message and its type (the first two items)


def wide(s: Scenario, frame: int = 0) -> None:
    """the stub game declares a level wide: the map's own at frame 0 (while it loads), the next map's later; the server
    serves it with sv_kpnp 1, the dedicated server's condition"""
    s.set("sv_kpnp", "1")
    s.sv(frame, "wide", *WIDE_BOUNDS)


@scenario
def wide_declared() -> Scenario:
    """The stub game declares gen_wide wide while it spawns its entities on a dedicated server with sv_kpnp 1: its
    declarations with equal bounds and with a bound out of range are refused (BAD_VALUE), its own is accepted (OK), and
    the console's line names wide movement, which only KPNP clients can play."""
    s = new(wide_declared, 3000)
    s.map = WIDE_MAP
    wide(s)
    s.expect_con(WIDE_DECLARED)
    s.expect_con(WIDE_CONSOLE.format(WIDE_MAP))
    return s


@scenario
def wide_unavailable() -> Scenario:
    """A dedicated server with sv_kpnp 0 cannot serve a wide level (no client could join it): the stub game's
    declaration of gen_rooms is answered UNAVAILABLE, the level stays open, and a protocol 32 client joins and walks."""
    s = new(wide_unavailable, 4000)
    s.set("sv_kpnp", "0")
    s.sv(0, "wide", *WIDE_BOUNDS)
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3500)
    s.expect_con("wide declare 2 2 4")
    s.expect_no_con("wide movement")
    s.expect(1, "spawned", 3000)
    return s


@scenario
def wide_p32_remote() -> Scenario:
    """On a wide level a protocol 32 client from another machine is refused after its challenge with the sentence and
    KPNP's ending, has no slot, and the game hears of no connection."""
    s = new(wide_p32_remote, 4000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500).move(MOVE_MSEC)
    s.expect_sent(1, REFUSED.format(WIDE_MAP) + KPNP_END)
    s.expect_ge_count(0, "ClientConnect")
    s.expect(1, "free", 3000)
    return s


@scenario
def wide_local_p32() -> Scenario:
    """On a wide level the server's local client asks to join over protocol 32: it is refused with the print that says
    how it gets in (set cl_kpnp 1 and connect again), and has no slot."""
    s = new(wide_local_p32, 4000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500, local=True).move(MOVE_MSEC)
    s.expect_sent(1, WIDE_LOCAL)
    s.expect_ge_count(0, "ClientConnect")
    s.expect(1, "free", 3000)
    return s


@scenario
def wide_change_local() -> Scenario:
    """The server's local client plays an open level over protocol 32 when the operator changes to a wide one
    (gamemap): the game hears ClientDisconnect for it, the client is sent the print and svc_reconnect, connects again
    with its KPNP connect word, offering wide movement, and the game hears ClientConnect; it is sent the wide level,
    enters it and is spawned."""
    s = new(wide_change_local, 9000)
    c = s.client(500, local=True, options=("kpnp", "later", "wide"))
    walk(c, [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 8000)
    wide(s, 20)
    s.op(4000, f"gamemap {WIDE_MAP}")
    s.expect(1, "spawned", 3500)
    s.expect_con(WIDE_DECLARED)
    s.expect_ge_levels(1, 2, 2, "ClientDisconnect")
    s.expect_ge_levels(1, 2, 2, "ClientConnect ent=1")  # (the trace's line for the call; its answer is another)
    s.expect_con(WIDE_CONSOLE.format(WIDE_MAP))
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={WIDE_MAP} open=0", WIDE_MOVEMENT, "entered serial=1")
    s.expect(1, "spawned", 8500)
    s.expect_gaps(1)
    return s


@scenario
def wide_serverrecord() -> Scenario:
    """On a wide level the operator asks for a server demo: serverrecord refuses with a line (the demo is written in
    protocol 32, which cannot hold the level) and writes no file."""
    s = new(wide_serverrecord, 3000)
    s.map = WIDE_MAP
    wide(s)
    s.op(1000, "serverrecord widedemo")
    s.expect_con("This level uses wide movement: a server demo")
    s.expect_no_con("recording to")
    return s


@scenario
def wide_probe() -> Scenario:
    """A KPNP client that offers wide movement is in the game on a wide level when the stub game runs the extension's
    probe checklist (wideprobe): every check answers as the extension's rules say."""
    s = new(wide_probe, 5000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500, options=("kpnp", "wide")).move(MOVE_MSEC)
    s.sv(30, "wideprobe")
    s.expect_con("wideprobe pmove_slot ")
    s.expect_no_con("wideprobe", "FAIL")
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_wide_level() -> Scenario:
    """A KPNP client that offers wide movement joins a wide level: its LEVEL has the open bit clear and names the
    movement kp.pmove.wide with the identity KP_DRAFT_MOVE_WIDE_1; it enters, walks along the corridor and leaves with
    its CLOSE, with nothing its library could not hold."""
    s = new(kpnp_wide_level, 6000)
    s.map = WIDE_MAP
    wide(s)
    walk(s.client(500, 5000, options=("kpnp", "wide")), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 4000)
    s.expect_con(WIDE_DECLARED)
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={WIDE_MAP} open=0", WIDE_MOVEMENT, "entered serial=1")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_wide_noext() -> Scenario:
    """A KPNP client that does not offer wide movement asks to join a wide level: it is accepted and says hello, and the
    server closes its connection with reason 3 (a needed extension is not active) and a text that names the extension,
    before any LEVEL; its slot is free."""
    s = new(kpnp_wide_noext, 4000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp(1, "closed reason=3 ")
    s.expect_kpnp(1, "closed reason=3 cause=1 by_peer=1 text=this level needs KP_DRAFT_MOVE_WIDE_1")
    s.expect_no_kpnp(1, "level ")
    s.expect_log("kpnp.closed", "client=bot01", "reason=extension")
    s.expect(1, "free", 3500)
    return s


@scenario
def kpnp_wide_gamedata() -> Scenario:
    """A KPNP client that offers wide movement is in the game on a wide level when the stub game sends an explosion at
    x = 20,000, past protocol 32's 4,096: it arrives as GAMEDATA, its position whole (160,000 eighths)."""
    s = new(kpnp_wide_gamedata, 5000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500, options=("kpnp", "wide")).move(MOVE_MSEC)
    s.sv(30, "tent", "all", 20000, 128, 64)
    s.expect_con(WIDE_DECLARED)
    s.expect_kpnp_order(1, "entered serial=1", f"gamedata b{SVC_TEMP_ENTITY} b{TE_EXPLOSION1} p160000,1024,512 ")
    s.expect_no_kpnp(1, f"legacy msgs={SVC_TEMP_ENTITY}")
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_wide_walk() -> Scenario:
    """A KPNP client that offers wide movement walks along gen_wide's corridor from its start at x = 128 to past
    x = 12,000, three times protocol 32's reach: the server moves it with the stub game's wide moves and its
    snapshots show it there."""
    s = new(kpnp_wide_walk, 48000)
    s.map = WIDE_MAP
    wide(s)
    walk(s.client(500, options=("kpnp", "wide")), [(46000, 0, 400, 0, 0)], 47000)
    s.expect_kpnp_reach(1, 1, 12000)
    s.expect_clean(1)
    s.expect(1, "spawned", 47500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_wide_sound() -> Scenario:
    """A KPNP client that offers wide movement is in the game on a wide level when the stub game starts a sound at
    x = 20,000, past protocol 32's 4,096, with no attenuation (sent to everyone): its kp.sound event carries the origin
    whole, 20000,128,64."""
    s = new(kpnp_wide_sound, 5000)
    s.map = WIDE_MAP
    wide(s)
    s.client(500, options=("kpnp", "wide")).move(MOVE_MSEC)
    s.sv(30, "psound", 20000, 128, 64, 0, "gen/far.wav", 1, 0)
    s.expect_kpnp(1, "event sound entity=0 ")
    s.expect_kpnp_holds(1, " flags=1 ")
    s.expect_kpnp_holds(1, " origin=20000.000,128.000,64.000 ")
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


# ---- a game's own messages: units a game writes itself that KPNP's table of LEGACY messages does not list ----

SVC_NOP, SVC_SOUND, SVC_PRINT = 8, 11, 12  # the message numbers (qcommon/qcommon.h)
SVC_UNLISTED = 22  # a message number no table of KPNP's lists
SND_VOLUME, SND_ATTENUATION, SND_POS, SND_ENT = 1, 2, 4, 8  # a sound message's flags (qcommon/qcommon.h)
UNIT_SOUND = 9  # the sound the game's sound messages name: a configuration string the stub game sets on each map
UNIT_SOUND_NAME = "gen/beep.wav"


@dataclass(frozen=True)
class GameSound:
    """a sound message a game writes itself, field by field, through the stub game's msg verb to the scene's player:
    its target (unicast_r reliable, unicast not), its entity and channel (written as one short, entity * 8 + channel),
    the volume and attenuation bytes when they are written (-1: their flag is clear) and its position when it has one;
    and the values a client reads from those bytes"""

    target: str
    entity: int
    channel: int
    volume: int = -1
    attenuation: int = -1
    position: tuple[int, int, int] | None = None

    def line(self, layout: str = "", *values: object) -> list[object]:
        """the msg verb's words: the sound message, then the fields of layout with their values in the same unit"""
        flags = SND_ENT | (SND_POS if self.position else 0)
        bytes_ = []
        for flag, byte in ((SND_VOLUME, self.volume), (SND_ATTENUATION, self.attenuation)):
            if byte >= 0:
                flags |= flag
                bytes_.append(byte)
        sound = "bbb" + "b" * len(bytes_) + "s" + ("p" if self.position else "")
        fields = [SVC_SOUND, flags, UNIT_SOUND, *bytes_, self.entity * 8 + self.channel, *(self.position or ())]
        return ["msg", self.target, sound + layout, *fields, *values]

    def event(self) -> str:
        """the start of a KPNP client's line for the kp.sound event of this sound"""
        positioned = 1 if self.position else 0  # MSGK_SOUND_POSITIONED
        return f"event sound entity={self.entity} index={UNIT_SOUND} channel={self.channel} flags={positioned} "

    def values(self) -> str:
        """the rest of that line: the position, and the volume and attenuation as protocol 32's client reads their
        bytes (volume in 255ths, attenuation in 64ths; 1 when not written)"""
        x, y, z = self.position or (0, 0, 0)
        volume = self.volume / 255 if self.volume >= 0 else 1
        attenuation = self.attenuation / 64 if self.attenuation >= 0 else 1
        return f" origin={x:.3f},{y:.3f},{z:.3f} volume={volume:.3f} attenuation={attenuation:.3f} offset=0.000"


# the sounds a client is sent: reliable, unreliable, and with the volume and attenuation
GAME_SOUNDS = (GameSound("unicast_r", 1, 2), GameSound("unicast", 1, 3), GameSound("unicast_r", 1, 4, 128, 192))
GAME_NEGATIVE = GameSound("unicast_r", -1, 0)  # a channel short of -8 (0xFFF8): entity -1, which KPNP does not send
GAME_WIDE_SOUND = GameSound("unicast_r", 1, 5, position=(20000, 128, 64))  # past protocol 32's 4,096


def game_units_play(s: Scenario) -> None:
    """the game's lines on the first map of game_units and kpnp_game_units: to client 1, the three sounds of
    GAME_SOUNDS, the sound of a negative entity, svc_nop, message 22, and a sound followed by a print in one unit"""
    s.sv(0, "cs", "sound", UNIT_SOUND, UNIT_SOUND_NAME)
    s.sv(30, "player", 1)
    for frame, sound in enumerate(GAME_SOUNDS, 30):
        s.sv(frame, *sound.line())
    s.sv(33, *GAME_NEGATIVE.line())
    s.sv(34, "msg", "unicast_r", "b", SVC_NOP)
    s.sv(35, "msg", "unicast_r", "b", SVC_UNLISTED)
    s.sv(36, *GAME_SOUNDS[0].line("bbz", SVC_PRINT, 2, "after"))  # a print at PRINT_HIGH


@scenario
def kpnp_game_units() -> Scenario:
    """A game writes messages itself to one KPNP client, field by field (game_units_play's lines): its sound messages,
    one in a unit, reach that client as kp.sound events with the values protocol 32's client reads from the bytes,
    reliable or not; a sound of a negative entity (a channel short of 0xFFF8) and a sound followed by a print in one
    unit are not sent, and the server's close line counts them (game_sounds_unsent=2) beside the sounds (game_sounds);
    svc_nop and message 22 go to the library, which refuses them (UNIT_REFUSED=2). Then the operator changes to a wide
    level (gamemap), and a sound at x = 20,000, past protocol 32's 4,096, written as GAMEDATA, reaches the client with
    its position whole. The second KPNP client is sent none of them. Both leave with their CLOSE."""
    s = new(kpnp_game_units, 13000)
    for _ in range(2):
        s.client(500, 12000, options=("kpnp", "wide")).move(MOVE_MSEC)
    game_units_play(s)
    wide(s, 40)  # the next level is wide
    s.op(4500, f"gamemap {WIDE_MAP}")
    s.sv(60, "cs", "sound", UNIT_SOUND, UNIT_SOUND_NAME)  # (frames 60 and later run on the wide level)
    s.sv(65, "player", 1)
    s.sv(65, *GAME_WIDE_SOUND.line())
    for sound in (*GAME_SOUNDS, GAME_WIDE_SOUND):
        s.expect_kpnp(1, sound.event())
        s.expect_kpnp_holds(1, sound.values())
    s.expect_kpnp_count(1, "event sound ", len(GAME_SOUNDS) + 1)
    s.expect_kpnp_order(1, f"level serial=2 map={WIDE_MAP} open=0", GAME_WIDE_SOUND.event())
    s.expect_no_kpnp(1, "legacy msgs=12 print=after")
    s.expect_no_kpnp(2, "event sound ")
    s.expect_log("kpnp.closed", "client=bot01", "game_sounds=4 game_sounds_unsent=2", "UNIT_REFUSED=2")
    s.expect_log("kpnp.closed", "client=bot02", "game_sounds=0 game_sounds_unsent=0")
    s.expect_no_log("kpnp.closed", "client=bot02", "UNIT_REFUSED")
    for number in (1, 2):
        s.expect(number, "spawned", 4000)
        s.expect(number, "spawned", 11500)
        s.expect_left(number, levels=True)
        s.expect_clean(number)
        s.expect_gaps(number)
    return s


@scenario
def game_units() -> Scenario:
    """kpnp_game_units' first map over protocol 32: the game writes the same messages itself to the first of two
    protocol 32 clients (game_units_play); the hash pins the bytes each client is sent."""
    s = new(game_units, 6000)
    s.client(500).move(MOVE_MSEC)
    s.client(500).move(MOVE_MSEC)
    game_units_play(s)
    s.expect(1, "spawned", 5500)
    s.expect(2, "spawned", 5500)
    return s


# ---- a game's sounds through KP_DRAFT_SOUND_1 (game/kp_sound.h) ----

SOUND_RECORD = 60  # sizeof (kp_sound_t) as the stub game is built
SOUND_SKIP_SILENCE = 4  # KP_SOUND_SKIP_SILENCE
SOUND_OK, SOUND_BAD_ENTITY, SOUND_BAD_VALUE = 0, 1, 2  # Start's statuses
SOUND_CLASS = "class id=4 name=kp.sound kind=3 fields="  # the KPNP client's line for kp.sound's declaration


@dataclass(frozen=True)
class SoundProbe:
    """a soundprobe line of the stub game: KP_DRAFT_SOUND_1's Start with this record (entity None: the scenario's first
    entity; sound a name, or a number for that index), and the status Start must answer"""

    label: str
    status: int
    size: int = SOUND_RECORD
    entity: int | None = None
    channel: int = 3
    sound: str = UNIT_SOUND_NAME
    volume: float = 1
    attenuation: float = 0  # heard everywhere, so that both clients are sent it
    timeofs: float = 0
    positioned: int = 0
    origin: tuple[object, object, object] = (0, 0, 0)
    flags: int = 0
    start: int = 0
    lowpass: int = 0
    dry: int = 0

    def line(self, s: Scenario) -> list[object]:
        entity = s.first if self.entity is None else self.entity
        return [
            "soundprobe",
            self.label,
            self.size,
            entity,
            self.channel,
            self.sound,
            self.volume,
            self.attenuation,
            self.timeofs,
            self.positioned,
            *self.origin,
            self.flags,
            self.start,
            self.lowpass,
            self.dry,
        ]


# Start's refusals, in the header's order of its checks: a record shorter than the first size before a bad entity,
# a bad entity before a bad value, then each value out of its range
SOUND_REFUSALS = (
    SoundProbe("size_short", SOUND_BAD_VALUE, size=SOUND_RECORD - 4),
    SoundProbe("size_before_entity", SOUND_BAD_VALUE, size=SOUND_RECORD - 4, entity=1000),
    SoundProbe("entity", SOUND_BAD_ENTITY, entity=1000),
    SoundProbe("entity_negative", SOUND_BAD_ENTITY, entity=-1),
    SoundProbe("entity_before_value", SOUND_BAD_ENTITY, entity=1000, volume=2),
    SoundProbe("sound", SOUND_BAD_VALUE, sound="0"),
    SoundProbe("channel", SOUND_BAD_VALUE, channel=32),
    SoundProbe("volume", SOUND_BAD_VALUE, volume=1.5),
    SoundProbe("attenuation", SOUND_BAD_VALUE, attenuation=4.5),
    SoundProbe("timeofs_late", SOUND_BAD_VALUE, timeofs=0.3),
    SoundProbe("timeofs_pitch", SOUND_BAD_VALUE, timeofs=-3.6),
    SoundProbe("positioned", SOUND_BAD_VALUE, positioned=2),
    SoundProbe("origin_nan", SOUND_BAD_VALUE, positioned=1, origin=("nan", 64, 24)),
    SoundProbe("origin_far", SOUND_BAD_VALUE, positioned=1, origin=(300000000, 64, 24)),
    SoundProbe("start", SOUND_BAD_VALUE, start=600001),
    SoundProbe("start_negative", SOUND_BAD_VALUE, start=-1),
    SoundProbe("lowpass_low", SOUND_BAD_VALUE, lowpass=49),
    SoundProbe("lowpass_high", SOUND_BAD_VALUE, lowpass=20001),
    SoundProbe("dry", SOUND_BAD_VALUE, dry=256),
    SoundProbe("dry_negative", SOUND_BAD_VALUE, dry=-1),
)


def sound_added(label: str, channel: int, size: int = SOUND_RECORD) -> SoundProbe:
    """a sound Start starts with every addition: 300 ms in, a low-pass at 2000 Hz, a dry share of 128, skip silence"""
    return SoundProbe(
        label, SOUND_OK, size=size, channel=channel, start=300, lowpass=2000, dry=128, flags=SOUND_SKIP_SILENCE
    )


# the sounds started: twice on the first level (the second with a record 4 bytes longer, whose tail the server
# ignores), then again on the second level, which declares the fields
SOUND_FIRST = (sound_added("added", 4), sound_added("longer", 4, SOUND_RECORD + 4))
SOUND_SECOND = sound_added("declared", 5)


@scenario
def kpnp_sound_start() -> Scenario:
    """A game's sounds through KP_DRAFT_SOUND_1 (the stub game's soundext and soundprobe lines), with a KPNP client and
    a protocol 32 client in the game. The first level declares its classes before the game has looked the extension up,
    so kp.sound is declared without its KP_sound fields (10 fields). The game then looks it up (soundext): Start answers
    each refusal in the header's order, and starts two sounds with every addition, which reach the KPNP client without
    them. The operator changes the level (gamemap): it declares kp.sound with the four fields (14), and a third such
    sound reaches the KPNP client with start 300, lowpass 2000, dry 128 and play_flags 4 (skip silence). The protocol 32
    client is sent each sound as gi.sound would send it (the hash file pins the bytes)."""
    s = new(kpnp_sound_start, 12000)
    s.set("sv_kpnp", "1")
    s.client(500, 11500, options=("kpnp",)).move(MOVE_MSEC)
    s.client(700).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.sv(24, "soundext")
    for frame, probe in enumerate((*SOUND_REFUSALS, *SOUND_FIRST), 25):
        s.sv(frame, *probe.line(s))
    s.op(5000, f"gamemap {MAP}")
    s.sv(60, "spawn", s.first, BOX, 160, 64, 0)  # (frames 60 and later run on the second level)
    s.sv(63, *SOUND_SECOND.line(s))
    s.expect_con("soundext table=1 start=1")
    for probe in (*SOUND_REFUSALS, *SOUND_FIRST, SOUND_SECOND):
        s.expect_con(f"soundprobe {probe.label} status={probe.status}")
    s.expect_kpnp_order(1, SOUND_CLASS + "10 ", "level serial=2 ", SOUND_CLASS + "14 ")
    s.expect_kpnp_count(1, f"event sound entity={s.first} ", len(SOUND_FIRST) + 1)
    s.expect_kpnp_holds(1, " channel=5 ")
    s.expect_kpnp_holds(1, " offset=0.000 start=300 lowpass=2000 dry=128 play_flags=4")
    s.expect(1, "spawned", 4500)
    s.expect(2, "spawned", 4500)
    s.expect(1, "spawned", 11000)
    s.expect(2, "spawned", 11000)
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)
    return s


@scenario
def wide_serverrecord_change() -> Scenario:
    """The operator starts a server demo with a client in the game on an open level, then changes to a wide one
    (gamemap): the recording ends at the change, with a line, and the demo holds the open level only, the same bytes in
    every play."""
    s = new(wide_serverrecord_change, 6000)
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 5500)
    wide(s, 20)
    s.op(1000, "serverrecord widechange")
    s.op(3000, f"gamemap {WIDE_MAP}")
    s.file("demos/widechange.dm2")
    s.expect_con("recording to")
    s.expect_con("This level uses wide movement: the server demo, written in the original network protocol, ends here.")
    s.expect_con(WIDE_DECLARED)
    return s


@scenario
def kpnp_wide_change_noext() -> Scenario:
    """A KPNP client that does not offer wide movement plays an open level when the operator changes to a wide one
    (gamemap): the server closes its connection with reason 3 before it sends the new level, and its slot is free; a
    KPNP client that offers it is sent the wide level on its connection and plays on."""
    s = new(kpnp_wide_change_noext, 8000)
    walk(s.client(500, options=("kpnp",)), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 7000)
    walk(s.client(700, options=("kpnp", "wide")), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 7000)
    wide(s, 20)
    s.op(3000, f"gamemap {WIDE_MAP}")
    s.expect_kpnp(1, "level serial=1 map=gen_rooms open=1")
    s.expect_kpnp(1, "closed reason=3 cause=1 by_peer=1 text=this level needs KP_DRAFT_MOVE_WIDE_1")
    s.expect_no_kpnp(1, "level serial=2")
    s.expect(1, "free", 4000)
    second = f"level serial=2 map={WIDE_MAP} open=0"
    s.expect_kpnp_order(2, "level serial=1 map=gen_rooms open=1", second, WIDE_MOVEMENT, "entered serial=2")
    s.expect(2, "spawned", 7500)
    s.expect_gaps(1)
    s.expect_gaps(2)
    return s


@scenario
def wide_to_classic_local() -> Scenario:
    """The server's local client plays a wide level over KPNP when the operator changes to an open level (gamemap): it
    is not reconnected; the game hears no ClientDisconnect; the client is sent the open level on its connection, with
    the classic movement (no movement line), enters it and plays on."""
    s = new(wide_to_classic_local, 8000)
    s.map = WIDE_MAP
    wide(s)
    walk(s.client(500, local=True, options=("kpnp", "wide")), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 7000)
    s.op(3000, "gamemap gen_rooms")
    first = f"level serial=1 map={WIDE_MAP} open=0"
    s.expect_kpnp_order(1, first, WIDE_MOVEMENT, "level serial=2 map=gen_rooms open=1", "entered serial=2")
    s.expect_kpnp_count(1, "movement ", 1)
    s.expect_kpnp_count(1, "accepted", 1)
    s.expect_ge_count(0, "ClientDisconnect")
    s.expect(1, "spawned", 7500)
    s.expect_gaps(1)
    return s


INT_MAX = 2**31 - 1
MARK_TEXT_MAX = 120  # a mark's text, at most (qcommon.h)
LONG_MARK = "abcdefghi " * 19  # 190 characters of text: an input file holds no command of 200
CUT_MARK = ("abcdefghi " * 12)[:MARK_TEXT_MAX]  # the text the server keeps of a longer one

# the marks of mark_forms: what the client sends, and the number, the text and the cut key of the server's form
MARK_FORMS = (
    ("mark 5 hello world", 5, "hello world", 0),
    ('mark 7 "quoted text"', 7, "quoted text", 0),  # the engine's client's form
    ("mark hello world", 0, "hello world", 0),
    (f"mark {INT_MAX + 1} big", 0, f"{INT_MAX + 1} big", 0),
    (f"mark {INT_MAX} max", INT_MAX, "max", 0),
    ('mark 12 a"b"c', 12, "abc", 1),
    ("mark 13", 13, "", 0),
    ("mark", 0, "", 0),
    (f"mark 15 {LONG_MARK}", 15, CUT_MARK, 1),
)


def mark_seen(n: int, text: str, lev: int = 1) -> str:
    """the stub game's line for a mark it was given (tests/game/game.c: the quotes of its arguments shown as ')"""
    return f"mark argc=3 n=[{n}] text=[{text}] args=[{n} '{text}'] lev={lev}"


@scenario
def mark_forms() -> Scenario:
    """A client sends a mark in each form, a third of a second apart: a number and text, the text quoted as the engine's
    client sends it, no number (the text starts at the first argument), a number past the largest int (no number: it
    is text), the largest int, quotes inside a word, a number and no text, nothing, and 190
    characters of text. The game is given each as mark, the number and the text, its arguments in one form (<n>
    "<text>"): the quotes inside the word left out, the long text cut to 120 characters. The server's mark event of
    each names the player and the level, with the same number and text, and says when a character was left out."""
    s = new(mark_forms, 7000)
    c = s.client(500)
    c.move(500)
    for command, n, text, cut in MARK_FORMS:
        c.cmd(command)
        c.move(300)
        s.expect_con(mark_seen(n, text))
        s.expect_log("mark slot=0 client=bot01 lev=1 sv_frame=", f" n={n} ", f"cut={cut} ", "skipped=0")
    s.expect_ge_count(len(MARK_FORMS), "ClientCommand", "ent=1")
    s.expect_log("hello world", "n=5 ")
    s.expect(1, "spawned", 6500)
    return s


@scenario
def mark_flood() -> Scenario:
    """A client sends six marks in one datagram and six in the next, then one more a second later. The game is given
    all thirteen; the server's mark event is written for the first, not for the eleven after it in the same quarter of
    a second, and the one a second later says how many were not (skipped=11)."""
    s = new(mark_flood, 5000)
    c = s.client(500)
    c.move(500)
    for first in (1, 7):
        for n in range(first, first + 6):
            c.cmd(f"mark {n} flood")
        c.move(MOVE_MSEC)
    c.move(1000)
    c.cmd("mark 13 after")
    c.move(1000)
    s.expect_ge_count(13, "ClientCommand", "ent=1")
    s.expect_con(mark_seen(12, "flood"))
    s.expect_con(mark_seen(13, "after"))
    s.expect_log_count(2, "mark slot=0 ")
    s.expect_log("mark slot=0 ", " n=1 ", "skipped=0")
    s.expect_log("mark slot=0 ", " n=13 ", "skipped=11")
    s.expect(1, "spawned", 4500)
    return s


@scenario
def mark_levels() -> Scenario:
    """The server's levels are numbered from 1 for the process, one more at each map load: sv_lev, which the game reads,
    and the move.level event of each level (the engine's movement, the game's frames before the server's first: its two
    settling frames). A client marks on the first level, the operator types map (a new game: the number goes on), and
    the client marks on the second: the game reads 1, then 2, as the server's mark events say."""
    s = new(mark_levels, 14000)
    c = s.client(500)
    c.move(1000)
    c.cmd("mark 1 first level")
    c.move(7000)
    c.cmd("mark 2 second level")
    c.move(2000)
    s.op(3000, f"map {MAP}")
    for lev in (1, 2):
        s.expect_log("move.level", f"lev={lev} map={MAP} ", f"game_frame_offset={SETTLE} ", "movement=kp.pmove ")
        s.expect_log("mark slot=0 ", f"lev={lev} ", f" n={lev} ")
    s.expect_log_count(2, "move.level")
    s.expect_con(mark_seen(1, "first level", 1))
    s.expect_con(mark_seen(2, "second level", 2))
    s.expect(1, "spawned", 2000)
    s.expect(1, "spawned", 13000)
    return s


@scenario
def kpnp_mark_trail() -> Scenario:
    """The server runs the test movement module with the move area's log at debug. A KPNP client with movement modules
    on enters, walks forward and to the left with heading 90 and the attack button down, and marks: the server's mark
    event is followed by the player's move.trail (why=mark), whose entries carry the command's heading (90), keys (FL)
    and buttons (1)."""
    s = new(kpnp_mark_trail, 5000)
    module = modfile.module_bytes()
    s.set("sv_kpnp", "1")
    s.set("sv_movement", MOVE_PATH)
    s.set("log_level", "info,move=debug")
    s.content = {MOVE_PATH: module}
    c = s.client(500, options=("kpnp", "movecode", "lab", "files", "fetch=kpmove/"))
    c.move(2000)
    c.move(1000, yaw=90, fwd=200, side=-200, buttons=1)
    c.cmd("mark 1 trail")
    c.move(500, yaw=90, fwd=200, side=-200, buttons=1)
    s.expect_log("mark slot=0 ", " n=1 ")
    s.expect_log("move.trail slot=0 ", " why=mark ", ",90,FL,1")
    s.expect(1, "spawned", 4500)
    return s


@scenario
def kpnp_mark_bytes() -> Scenario:
    """A KPNP client sends marks no input file holds (the option marks): one with control and 8-bit bytes in its text,
    one with a lone quote inside a word, one with 1,000 characters of text, and one with the command in capitals. The
    game is given each as mark in the one form, the text of printable characters only (the control bytes end words,
    the others are left out) and cut to 120; the server writes the first one's event, which says a character was left
    out."""
    s = new(kpnp_mark_bytes, 5000)
    s.set("sv_kpnp", "1")
    k = s.client(500, 4500, options=("kpnp", "marks"))
    k.move(1000)
    k.cmd("say marks")
    k.move(2000)
    s.expect_kpnp_count(1, "marks sent=4", 1)
    s.expect_con(mark_seen(21, "a b cdefg"))
    s.expect_con(mark_seen(22, "abcd"))
    s.expect_con(mark_seen(23, CUT_MARK))
    s.expect_con(mark_seen(24, "capitals"))
    s.expect_log("mark slot=0 ", " n=21 ", "cut=1 ", "skipped=0")
    s.expect_ge_count(4, "ClientCommand", "ent=1")
    s.expect_left(1)
    s.expect_clean(1)
    s.expect(1, "spawned", 4000)
    s.expect(1, "free", 4900)
    s.expect_gaps(1)
    return s


# ---- wide tables (game/kp_tables.h): a level whose game declares tables past protocol 32's, KPNP only ----

TABLES = (1000, 600, 400)  # the models, sounds and images the stub game declares in most scenarios
TABLES_MAP = "gen_models300"  # the world, 299 empty inline models and the door as *300 (tests/replay/gen/bsp.py)
TABLES_CONSOLE = "The map {} uses wide tables: only KPNP clients can join."  # a dedicated server's line
TABLES_DECLARED = "tables declare 0 1000 600 400"  # the stub game's own declaration (OK) after its refused ones
TABLES_REFUSED = ("declare_low 1 ok", "declare_brush 1 ok", "declare_big 1 ok", "declare_shrink 1 ok")  # BAD_VALUE
MANY_MODEL = "models/gen/many/c{:03d}.md2"  # the generated names `register models` uses


def tables(s: Scenario, sizes: tuple[int, int, int] = TABLES) -> None:
    """the stub game declares tables for the map that spawns first (frame 0, while it loads); the server serves it with
    sv_kpnp 1, the dedicated server's condition"""
    s.set("sv_kpnp", "1")
    s.sv(0, "tables", *sizes)


def next_map(s: Scenario, *words: object, frame: int = 0) -> None:
    """a line for a map after the first, at its frame of that map (0: as the map spawns). These lines are written
    after the first map's, in the order given: give them in the order the game reads them, map by map and by frame"""
    s.sv_lines.append((10**6 + len(s.sv_lines), " ".join(["sv", str(frame), *(str(w) for w in words)])))


def registered(s: Scenario) -> None:
    """the stub game registers names in all four tables' wide ranges, as it spawns"""
    s.sv(0, "register", "models", 300)
    s.sv(0, "register", "sounds", 500)
    s.sv(0, "register", "images", 300)


@scenario
def tables_declared() -> Scenario:
    """The stub game declares wide tables (1,000 models, 600 sounds, 400 images) while it spawns its entities on a
    dedicated server with sv_kpnp 1: its declarations of a sound table below its classic size, of models below what the
    map's brush models take and of a sum past the bound, and its shrinking second one, are refused (BAD_VALUE), its own
    is accepted (OK), the names it registers fill every table past its classic size, and the console's line names wide
    tables, which only KPNP clients can play."""
    s = new(tables_declared, 3000)
    tables(s)
    registered(s)
    s.expect_con(TABLES_DECLARED)
    for refused in TABLES_REFUSED:
        s.expect_con("tablesprobe", refused)
    s.expect_con("register sounds first=1 last=500")
    s.expect_con("register images first=2 last=301")  # the game's own icon is image 1
    s.expect_con(TABLES_CONSOLE.format(MAP))
    return s


@scenario
def tables_unavailable() -> Scenario:
    """A dedicated server with sv_kpnp 0 cannot serve wide tables (no client could join): the operator changes from
    gen_rooms to a map of 301 models whose game declares wide tables, which is answered UNAVAILABLE, and the level ends
    with an error that says the server cannot serve wide tables, as the game's first model is registered; a client that
    joins when the operator starts the first map again is let in."""
    s = new(tables_unavailable, 9000)
    s.set("sv_kpnp", "0")
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3900)
    s.client(7000).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.op(6000, "map gen_rooms")
    s.sv(40, "changemap", TABLES_MAP)
    next_map(s, "tables", *TABLES)
    next_map(s, "register", "models", 1)
    s.expect(1, "spawned", 3000)
    s.expect_con("tables declare 3 1000 600 400")
    s.expect_con("this server cannot serve wide tables")
    s.expect_no_con("Index: overflow")
    s.expect_no_con("tablesprobe", "FAIL")
    s.expect(2, "spawned", 8500)
    return s


@scenario
def tables_unavailable_classic() -> Scenario:
    """A dedicated server with sv_kpnp 0 on a map that fits protocol 32's tables, whose game declares wide tables: the
    declaration is answered UNAVAILABLE, and the level is played as one without them, by a protocol 32 client."""
    s = new(tables_unavailable_classic, 4000)
    s.set("sv_kpnp", "0")
    s.sv(0, "tables", *TABLES)
    s.client(500).move(MOVE_MSEC)
    s.expect_con("tables declare 3 1000 600 400")
    s.expect_no_con("tablesprobe", "FAIL")
    s.expect_no_con("uses wide tables")
    s.expect(1, "spawned", 3500)
    return s


@scenario
def tables_undeclared() -> Scenario:
    """The game changes from gen_rooms to a map of 301 models, where it registers a model and declares no wide tables:
    the level ends with an error that says the game does not declare wide tables, as that model is registered (not the
    index overflow error); a client that joins when the operator starts the first map again is let in."""
    s = new(tables_undeclared, 9000)
    walk(s.client(500), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 3900)
    s.client(7000).move(MOVE_MSEC)
    s.sv(0, "spawn", s.first, BOX, 160, 64, 0)
    s.sv(40, "changemap", TABLES_MAP)
    next_map(s, "register", "models", 1)
    s.op(6000, "map gen_rooms")
    s.expect(1, "spawned", 3000)
    s.expect_con("for a game that does not declare wide tables")
    s.expect_no_con("Index: overflow")
    s.expect(2, "spawned", 8500)
    return s


@scenario
def tables_reserved() -> Scenario:
    """The stub game declares 600 models and registers 260 names: the name that would have taken index 255, protocol
    32's player-model marker, gets 256, and no name gets 255."""
    s = new(tables_reserved, 3000)
    tables(s, (600, 384, 256))
    s.sv(0, "register", "models", 260)
    s.expect_con("tables declare 0 600 384 256")
    s.expect_con("register models 256 ")
    s.expect_no_con("register models 255 ")
    return s


@scenario
def tables_max() -> Scenario:
    """The stub game declares tables whose entries in all, 65,536, are the most the extension takes (20,000 models,
    12,000 sounds, 11,584 images): the declaration is accepted, and a KPNP client that states the default limits is sent
    the level and enters it."""
    s = new(tables_max, 6000)
    tables(s, (20000, 12000, 11584))
    s.client(500, 5000, options=("kpnp",)).move(MOVE_MSEC)
    s.expect_con("tables declare 0 20000 12000 11584")
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={MAP} open=0", "ready serial=1", "entered serial=1")
    s.expect_no_kpnp(1, "closed reason=2")
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def tables_p32_remote() -> Scenario:
    """On a level with wide tables a protocol 32 client from another machine is refused after its challenge with the
    sentence and KPNP's ending, has no slot, and the game hears of no connection."""
    s = new(tables_p32_remote, 4000)
    tables(s)
    s.client(500).move(MOVE_MSEC)
    s.expect_sent(1, REFUSED.format(MAP) + KPNP_END)
    s.expect_ge_count(0, "ClientConnect")
    s.expect(1, "free", 3000)
    return s


@scenario
def tables_local_p32() -> Scenario:
    """On a level with wide tables the server's local client asks to join over protocol 32: it is refused with the print
    that says how it gets in (set cl_kpnp 1 and connect again), and has no slot."""
    s = new(tables_local_p32, 4000)
    tables(s)
    s.client(500, local=True).move(MOVE_MSEC)
    s.expect_sent(1, WIDE_LOCAL)
    s.expect_ge_count(0, "ClientConnect")
    s.expect(1, "free", 3000)
    return s


@scenario
def tables_change_local() -> Scenario:
    """The server's local client plays an open level over protocol 32 when the game changes to a level with wide tables:
    the game hears ClientDisconnect for it, the client is sent the print and svc_reconnect, connects again with its KPNP
    connect word and the game hears ClientConnect; it is sent the level, enters it and is spawned."""
    s = new(tables_change_local, 9000)
    s.set("sv_kpnp", "1")
    walk(s.client(500, local=True, options=("kpnp", "later")), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 8000)
    s.sv(40, "changemap", MAP)
    next_map(s, "tables", *TABLES)
    s.expect(1, "spawned", 3500)
    s.expect_con(TABLES_DECLARED)
    s.expect_ge_levels(1, 2, 2, "ClientDisconnect")
    s.expect_ge_levels(1, 2, 2, "ClientConnect ent=1")
    s.expect_con(TABLES_CONSOLE.format(MAP))
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={MAP} open=0", "entered serial=1")
    s.expect(1, "spawned", 8500)
    s.expect_gaps(1)
    return s


@scenario
def tables_serverrecord() -> Scenario:
    """On a level with wide tables the operator asks for a server demo: serverrecord refuses with a line (the demo is
    written in protocol 32, which cannot hold the level) and writes no file."""
    s = new(tables_serverrecord, 3000)
    tables(s)
    s.op(1000, "serverrecord tablesdemo")
    s.expect_con("This level uses wide tables: a server demo")
    s.expect_no_con("recording to")
    return s


@scenario
def tables_probe() -> Scenario:
    """A KPNP client is in the game on a level with wide tables when the stub game runs the extension's probe checklist
    (tablesprobe): every check answers as the extension's rules say."""
    s = new(tables_probe, 5000)
    tables(s)
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(30, "tablesprobe")
    s.expect_con("tablesprobe get_ok 0 ok")
    s.expect_con("tablesprobe set_wide 0 ok")
    s.expect_no_con("tablesprobe", "FAIL")
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_tables_level() -> Scenario:
    """A KPNP client joins a map of 301 models whose game declares 1,000 models, 600 sounds and 400 images and registers
    300, 500 and 300 names: its LEVEL has the open bit clear, kp.models has 1,000 entries, the entries of the door *300
    (302) and of the second brush entity's *254 (256) and those after are set, entry 255 never is, and the snapshot
    holds an entity whose model is 400 and a part whose model is 500."""
    s = new(kpnp_tables_level, 10000)
    s.map = TABLES_MAP
    tables(s)
    registered(s)
    s.sv(0, "spawn", s.first + 1, BOX, 160, 64, 0)
    s.sv(0, "set", s.first + 1, "model", MANY_MODEL.format(97))
    s.sv(0, "set", s.first + 1, "part", 0, MANY_MODEL.format(197), 0)
    # the level's 1,410 entries take about four seconds at the default rate, in which a snapshot gives way to the next
    s.client(500, 9000, options=("kpnp", "rate=200000")).move(MOVE_MSEC)
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={TABLES_MAP} open=0", "entered serial=1")
    s.expect_kpnp(1, "table id=")
    s.expect_kpnp_holds(1, "name=kp.models entries=1000")
    s.expect_kpnp(1, "tableset kp.models 302 ")
    s.expect_kpnp(1, "tableset kp.models 256 ")
    s.expect_no_kpnp(1, "tableset kp.models 255 ")
    s.expect_kpnp(1, f"wide model e={s.first + 1} m=400")
    s.expect_kpnp(1, f"wide part e={s.first + 1} part=0 m=500")
    s.expect_clean(1)
    s.expect_left(1)
    s.expect(1, "spawned", 8500)
    s.expect_gaps(1)
    return s


@scenario
def kpnp_tables_limits() -> Scenario:
    """A KPNP client that states it holds 4,000 table entries in all (more than a level without wide tables needs,
    3,104) joins a level whose tables need 4,952: the server closes its connection with reason 2 and the library's text
    before any LEVEL is sent."""
    s = new(kpnp_tables_limits, 4000)
    tables(s)
    s.client(500, options=("kpnp", "table_entries=4000")).move(MOVE_MSEC)
    s.expect_kpnp(1, "accepted")
    s.expect_kpnp(1, "closed reason=2 ")
    s.expect_kpnp_holds(1, "the level needs 4952 table entries; the client holds 4000")
    s.expect_no_kpnp(1, "level ")
    s.expect(1, "free", 3500)
    return s


@scenario
def kpnp_tables_gamedata() -> Scenario:
    """A KPNP client is in the game on a level with wide tables when the stub game sends an explosion: it arrives as
    GAMEDATA, as on every level beyond protocol 32."""
    s = new(kpnp_tables_gamedata, 5000)
    tables(s)
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(30, "tent", "all", 1000, 128, 64)
    s.expect_kpnp_order(1, "entered serial=1", f"gamedata b{SVC_TEMP_ENTITY} b{TE_EXPLOSION1} p8000,1024,512 ")
    s.expect_no_kpnp(1, f"legacy msgs={SVC_TEMP_ENTITY}")
    s.expect_clean(1)
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


# ---- an entity's direction (game/kp_entity.h): KPNP clients are sent it on a level whose game asked ----

# the stub game's dirprobe checklist: each check and the status it must answer (1 BAD_ENTITY, 2 BAD_VALUE, 0 OK)
DIR_PROBE = (
    "set_world 1",
    "set_negative 1",
    "set_past 1",
    "set_unused 1",
    "set_nan 2",
    "set_inf 2",
    "set_ok 0",
    "set_big 0",
    "clear_unused 1",
    "clear_ok 0",
)
# the entity class's fields under the project's prefix on a level whose game looked the entity extension up, in the
# server's order, each with its declaration
ENTITY_FIELD_DECLARATIONS = (
    ("KP_direction.y", "0.3.16"),
    ("KP_direction.x", "0.3.16"),
    ("KP_direction.set", "0.0.0"),
    ("KP_shape.kind", "0.0.0"),
    *((f"KP_shape.{part}.{axis}", "0.1.8") for part in ("mins", "maxs", "a", "b") for axis in "xyz"),
    ("KP_part_layout", "0.0.0"),
    ("KP_light", "0.0.0"),
)
# kp.entity ends with old_origin.x, .y and .z, its fresh fields, after the extension's fields
FRESH_FIELDS = 3
ENTITY_FIELDS = " ".join(
    f"end-{FRESH_FIELDS + len(ENTITY_FIELD_DECLARATIONS) - i}={name}:{declaration}"
    for i, (name, declaration) in enumerate(ENTITY_FIELD_DECLARATIONS)
)
DIR_STEP = 360 / 65536  # one step of a 16-bit angle, in degrees


def wire_angle(degrees: float) -> float:
    """an angle a library gives as KPNP sends it: kept by the server from -180 up to 180, sent in 16 bits (truncated
    toward zero) and read back from 0 up to 360, as a 32-bit float"""
    kept = math.fmod(degrees, 360)
    if kept >= 180:  # noqa: PLR2004
        kept -= 360
    elif kept < -180:  # noqa: PLR2004
        kept += 360
    turn = int(kept * 65536 / 360) % 65536
    return float(struct.unpack("<f", struct.pack("<f", turn * DIR_STEP))[0])


def dir_line(entity: int, yaw: float | None = None, pitch: float = 0) -> str:
    """the scripted KPNP client's line for an entity's direction (yaw None: none, all 0)"""
    if yaw is None:
        return f"dir e={entity} set=0 x=0 y=0"
    return f"dir e={entity} set=1 x={wire_angle(pitch):.9g} y={wire_angle(yaw):.9g}"


def entity_direction_play(s: Scenario, *, direction: bool) -> tuple[int, int, int]:
    """kpnp_entity_direction's play: a KPNP client and a protocol 32 client on three levels of gen_rooms with the same
    entities; with direction, the stub game's lines that look the extension up (on the second level), set and clear
    directions and run the probe. The three entities the game gives directions"""
    a, b, c = s.first, s.first + 1, s.first + 2
    s.set("sv_kpnp", "1")
    walk(s.client(500, 13000, options=("kpnp",)), [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)], 12400)
    walk(s.client(600, 13000), [(1000, 90, 30, 0, 0), (1000, 270, 30, 0, 0)], 12400)
    lines: list[tuple[int, list[object]]] = [
        (0, ["spawn", a, BOX, 160, 64, 0]),
        (0, ["spawn", b, BALL, 144, 132, 8]),
        (0, ["spawn", c, CUBE, 128, 200, 8]),
        (15, ["dir", b, 90, -45]),
        (20, ["dirprobe", a, b]),
        (30, ["dir", a, 45, -22.5]),
        (40, ["dir", a, "clear"]),
        (45, ["dir", c, 135, 0]),
        (50, ["remove", c]),
        (51, ["spawn", c, CUBE, 128, 200, 8]),
        (55, ["dir", b, 180, 22.5]),
        (60, ["changemap", MAP]),
        (0, ["spawn", a, BOX, 160, 64, 0]),
        (0, ["spawn", b, BALL, 144, 132, 8]),
        (20, ["dir", b, 10, 10]),
    ]
    s.sv(0, "spawn", a, BOX, 160, 64, 0)
    if direction:
        s.sv(25, "dir", a, 30, 10)
        s.sv(25, "dirprobe", a, b)
    s.sv(30, "changemap", MAP)
    if direction:
        next_map(s, "enttable")
    for frame, words in lines:
        if direction or words[0] not in ("dir", "dirprobe"):
            next_map(s, *words, frame=frame)
    s.expect(1, "spawned", 2500)
    s.expect(2, "spawned", 2500)
    for t in (6000, 12000):
        s.expect(1, "spawned", t)
        s.expect(2, "spawned", t)
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)
    return a, b, c


@scenario
def kpnp_entity_direction() -> Scenario:
    """A KPNP client and a protocol 32 client play three levels. On the first the stub game has not looked up the entity
    extension: the entity class has no field under the project's prefix, and its dir and dirprobe lines print that there
    is no table. The second level's game looks the table up as the map spawns: the entity class ends with the
    direction's fields, KP_direction.y, .x and .set, then the shape's and the part layout's; every check of the probe
    answers as the extension's rules say; the KPNP client is sent each direction the game sets (the probe's 725 reads 5
    within one 16-bit step), its change and its clear, and an entity the game frees and spawns again in the next frame
    has none. On the third level the fields are still declared and no entity keeps a direction. The protocol 32 client
    is sent what kpnp_entity_direction_none sends it (the same wire hash)."""
    s = new(kpnp_entity_direction, 14000)
    a, b, c = entity_direction_play(s, direction=True)
    s.expect_con("dir: no table")
    s.expect_con("dirprobe: no table")
    for check in DIR_PROBE:
        s.expect_con(f"dirprobe {check} ok")
    s.expect_no_con("dirprobe", "FAIL")
    level = "level serial={} map=" + MAP + " open=1"
    prefixed = f"class prefixed id=3 name=kp.entity {ENTITY_FIELDS}"
    s.expect_kpnp_order(1, level.format(1), level.format(2), prefixed, level.format(3), prefixed)
    s.expect_kpnp_count(1, "class prefixed ", 2)
    s.expect_kpnp_order(
        1,
        level.format(2),
        dir_line(b, 90, -45),
        dir_line(a, 725, -370),  # the probe's set_big: y=4.9987793, within one step of 5
        dir_line(b),
        dir_line(a, 45, -22.5),
        dir_line(a),
        dir_line(c, 135),
        f"gone e={c}",
        f"seen e={c} ",
        dir_line(c),
        dir_line(b, 180, 22.5),
        level.format(3),
        dir_line(b),
    )
    s.expect_kpnp_count(1, "dir e=", 9)
    return s


@scenario
def kpnp_entity_direction_none() -> Scenario:
    """kpnp_entity_direction's play without the stub game's direction lines (it never looks the extension up): the KPNP
    client is sent no field under the project's prefix and no direction, and the protocol 32 client is sent what it is
    sent there: the wire line's per=2: value is the same in both hash files (compare the two at every bless)."""
    s = new(kpnp_entity_direction_none, 14000)
    entity_direction_play(s, direction=False)
    s.expect_no_kpnp(1, "class prefixed ")
    s.expect_no_kpnp(1, "dir e=")
    return s


# ---- an entity's own shape (game/kp_entity.h): collision as the shape, and KPNP clients sent it ----

# the stub game's shapeprobe checklist: each check and the status it must answer (1 BAD_ENTITY, 2 BAD_VALUE,
# 3 BAD_SOLID, 0 OK)
SHAPE_PROBE = (
    "setbox_entity 1",
    "setbox_value 2",
    "setbox_thin 2",
    "setbox_ok 0",
    "setball_entity 1",
    "setball_value 2",
    "setball_ok 0",
    "clear_entity 1",
    "clear_ok 0",
    "touching_entity 1",
    "touching_value 2",
    "touching_solid 3",
    "touching_ok 0",
    "sweep_entity 1",
    "sweep_value 2",
    "sweep_solid 3",
    "sweep_ok 0",
)
# the entities of the shaped levels (with MAXCLIENTS 4: the door is 5): E_BAR, a box turned by yaw 45 and roll 30;
# E_BALL, a ball's entity; E_PLAIN, a box that never has a shape; E_NOTSOLID, a SOLID_NOT entity given a shape;
# E_INLINE, a trigger of the door's model, with the small box E_PROBE inside it; and three shaped triggers: E_TRIG1 the
# first level's, and on the second E_TRIG2, which a player touches, and E_TRIG3, whose turned bounds alone reach him
E_BAR, E_BALL, E_PLAIN, E_NOTSOLID, E_INLINE, E_PROBE, E_TRIG1, E_TRIG2, E_TRIG3 = range(6, 15)
BAR_BOX = (-48, -8, -8, 48, 8, 8)
TRIG_BOX = (-48, -4, -32, 48, 4, 32)  # a thin wall, turned by yaw 45 to run diagonally
# where the game puts the player: in E_TRIG2's turned bounds but clear of its shape, inside E_TRIG2 (and in E_TRIG3's
# turned bounds, clear of its shape), inside E_INLINE's model, and back where players start
SHAPE_SPOTS = ((112, 140, 40), (64, 192, 40), (320, 64, 40), (128, 128, 32))
# where a client stands to see the shaped entities in the second room (the first room does not see into it)
SHAPE_VIEW, SHAPE_VIEW2 = (470, 180, 32), (470, 230, 32)
# vertical shots through E_BAR: A crosses its upright box (mins..maxs) and misses the turned one; B the reverse
SHOT_A, SHOT_B = ("440 122 112", "440 122 20"), ("430 158 112", "430 158 20")
SHOT_BALL = ("300 58 64", "450 58 64")  # past E_BALL's upright box (y up to 56), through the ball about 400 48 64


def shape_world(add: Callable[..., None], frame: int, *, inline: bool) -> None:
    """the shaped levels' entities at frame: E_BAR at 400 128 64 (mins..maxs its box) turned by pitch 0, yaw 45, roll
    30; E_BALL at 400 40 64 turned by yaw 90 (mins..maxs 16 each way); E_PLAIN, E_NOTSOLID and, with inline, E_INLINE
    (the door's model 64 -64 0 away: x 312 to 328, y 32 to 96) and E_PROBE (inside it)"""
    add(frame, "shape", E_BAR, "bbox", 400, 128, 64, 45, *BAR_BOX)
    add(frame, "set", E_BAR, "angles", 0, 45, 30)
    add(frame, "set", E_BAR, "model", BOX)
    add(frame, "shape", E_BALL, "bbox", 400, 40, 64, 90, -16, -16, -16, 16, 16, 16)
    add(frame, "set", E_BALL, "model", BALL)
    add(frame, "shape", E_PLAIN, "bbox", 300, 200, 64, 0, -16, -16, -16, 16, 16, 16)
    add(frame, "set", E_PLAIN, "model", CUBE)
    add(frame, "spawn", E_NOTSOLID, BOX, 200, 40, 32)
    if inline:
        add(frame, "shape", E_INLINE, "trigger", 64, -64, 0, 0, "*1")
        add(frame, "shape", E_PROBE, "bbox", 320, 80, 48, 0, -4, -4, -4, 4, 4, 4)


def shape_queries(add: Callable[..., None], frame: int) -> None:
    """the shots through E_BAR and E_BALL with gi.trace and TraceEntity, Touching and Sweep, at frame"""
    for start, end in (SHOT_A, SHOT_B, SHOT_BALL):
        add(frame, "trace", MASK_ALL, start, end)
    for e, (start, end) in ((E_BAR, SHOT_A), (E_BAR, SHOT_B), (E_BALL, SHOT_BALL)):
        add(frame, "traceent", e, MASK_ALL, start, end)
    add(frame, "touching", E_PROBE, E_INLINE)
    add(frame, "touching", E_PLAIN, E_BAR)
    add(frame, "sweepent", E_BAR, 400, 128, -60, MASK_ALL)  # down onto the floor
    add(frame, "sweepent", E_PLAIN, 300, 200, -64, MASK_ALL)


def shape_trigger(add: Callable[..., None], frame: int, trigger: int, x: float, y: float) -> None:
    """a trigger at x y 40 turned by yaw 45 (its own box 8 each way), watched from frame on"""
    add(frame, "shape", trigger, "trigger", x, y, 40, 45, -8, -8, -8, 8, 8, 8)
    add(frame, "trigger", trigger)


def shape_spots(add: Callable[..., None], frame: int, spots: tuple[tuple[int, int, int], ...]) -> None:
    """the game puts player 1 at each spot in turn, 5 frames apart, from frame on"""
    add(frame, "player", 1)
    for k, spot in enumerate(spots):
        add(frame + 5 * k, "ps", "origin", *spot)


def entity_shape_play(s: Scenario) -> None:
    """entity_shape's three levels (its docstring)"""
    s.set("sv_kpnp", "1")
    s.client(500, 15500, options=("kpnp",)).move(15000)
    shape_world(s.sv, 3, inline=False)
    s.sv(5, "eshape", E_BAR, "box", *BAR_BOX)
    shape_trigger(s.sv, 5, E_TRIG1, 64, 192)
    s.sv(10, "shapeprobe", E_PLAIN, E_BAR, s.door)
    shape_queries(s.sv, 12)
    shape_spots(s.sv, 30, SHAPE_SPOTS[:2] + SHAPE_SPOTS[3:])
    s.sv(50, "changemap", MAP)

    def next_line(frame: int, *words: object) -> None:
        next_map(s, *words, frame=frame)

    next_line(0, "enttable")
    shape_world(next_line, 0, inline=True)
    next_line(5, "eshape", E_BAR, "box", *BAR_BOX)
    next_line(5, "eshape", E_BALL, "ball", 8, 0, 0, 16)  # the centre 8 forward of the origin: 400 48 64
    next_line(5, "eshape", E_NOTSOLID, "box", -8, -8, -8, 8, 8, 8)
    for trigger, x, y in ((E_TRIG2, 64, 192), (E_TRIG3, 16, 244)):
        shape_trigger(next_line, 5, trigger, x, y)
        next_line(5, "eshape", trigger, "box", *TRIG_BOX)
    next_line(5, "trigger", E_INLINE)
    next_line(10, "shapeprobe", E_PLAIN, E_PROBE, s.door)
    shape_queries(next_line, 12)
    shape_spots(next_line, 30, SHAPE_SPOTS)
    next_line(48, "ps", "origin", *SHAPE_VIEW)  # in sight of the shapes the game changes next
    next_line(50, "eshape", E_BAR, "box", -40, -8, -8, 40, 8, 8)
    next_line(55, "eshape", E_BAR, "clear")
    next_line(60, "remove", E_BALL)
    next_line(61, "shape", E_BALL, "bbox", 400, 40, 64, 90, -16, -16, -16, 16, 16, 16)
    next_line(61, "set", E_BALL, "model", BALL)
    next_line(65, "eshape", E_BALL, "ball", 0, 0, 0, 8)
    next_line(70, "changemap", MAP)
    next_line(0, "shape", E_BALL, "bbox", 400, 40, 64, 90, -16, -16, -16, 16, 16, 16)
    next_line(0, "set", E_BALL, "model", BALL)
    next_line(5, "eshape", E_BALL, "ball", 0, 0, 0, 8)
    next_line(10, "player", 1)
    next_line(10, "ps", "origin", *SHAPE_VIEW)
    for t in (4000, 10000, 15000):
        s.expect(1, "spawned", t)
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)


def shape_line(
    entity: int, kind: int = 0, box: tuple[float, ...] = (0, 0, 0, 0, 0, 0), ends: tuple[float, ...] = ()
) -> str:
    """the scripted KPNP client's line for an entity's shape members (kind 0: none, all 0); a capsule's line (kind 3)
    adds its two ends (ends: a, then b)"""
    v = [f"{b:g}" for b in box]
    line = f"shape e={entity} kind={kind} mins={','.join(v[:3])} maxs={','.join(v[3:])}"
    if kind == 3:  # noqa: PLR2004
        e = [f"{b:g}" for b in ends]
        line += f" a={','.join(e[:3])} b={','.join(e[3:])}"
    return line


def trace_line(end: str, said: str) -> str:
    """a trace line of the shaped levels (gi.trace of a point with MASK_ALL to end): what it says after its mask"""
    return f"trace mask={MASK_ALL} {said} end={_point(end)}"


@scenario
def entity_shape() -> Scenario:
    """A KPNP client plays three levels. On the first the stub game has not looked up the entity extension: the entity
    class has no field under the project's prefix, its eshape, shapeprobe, touching and sweepent lines print that there
    is no table, and the game's shots and its trigger test meet the entities' upright boxes. The second level's game
    looks the table up as the map spawns: the entity class ends with the direction's fields, then the shape's,
    KP_shape.kind, .mins, .maxs, .a and .b, then the part layout's; every check of the probe answers as the extension's
    rules say; a box turned by yaw 45 and roll 30 is hit by a shot that misses its upright box and missed by one that
    crosses it, through gi.trace and TraceEntity alike; a ball is hit off its upright box; ShapeTouching and ShapeSweep
    answer for shapes, boxes and a trigger of the map's model; gi.BoxEdicts finds a turned trigger by its turned bounds,
    and ShapeTouching decides whether the player is in it. The KPNP client is sent each shape the game sets on a solid
    box, its change and its clear, none for a SOLID_NOT entity or a trigger, and none for an entity the game frees and
    spawns again. On the third level the fields are still declared and no entity keeps a shape."""
    s = new(entity_shape, 16500)
    entity_shape_play(s)
    # the first level: no table, upright boxes
    for verb in ("eshape", "shapeprobe", "touching", "sweepent"):
        s.expect_con(f"{verb}: no table")
    s.expect_con(trace_line(SHOT_A[1], f"fraction=0.434 entity={E_BAR}"))
    s.expect_con(trace_line(SHOT_B[1], "fraction=1.000 entity=0"))
    s.expect_con(trace_line(SHOT_BALL[1], "fraction=1.000 entity=0"))
    s.expect_con(f"traceent {E_BAR} mask={MASK_ALL} " + _missed(0, 0, SHOT_B[1], -1))
    s.expect_con(f"touchbox {E_TRIG1} 1")  # its own box, at the second spot only
    s.expect_con(f"untouchbox {E_TRIG1} 1")
    s.expect_no_con(f"touch {E_TRIG1} 1")
    # the second level: shapes
    for check in SHAPE_PROBE:
        s.expect_con(f"shapeprobe {check} ok")
    s.expect_no_con("shapeprobe", "FAIL")
    for e in (E_BAR, E_BALL, E_NOTSOLID, E_TRIG2, E_TRIG3):
        s.expect_con(f"eshape {e} 0")
    s.expect_con(trace_line(SHOT_A[1], "fraction=1.000 entity=0"))
    s.expect_con(trace_line(SHOT_B[1], f"fraction=0.421 entity={E_BAR}"))
    s.expect_con(trace_line(SHOT_BALL[1], f"fraction=0.583 entity={E_BALL}"))
    s.expect_con(f"traceent {E_BAR} mask={MASK_ALL} " + _missed(0, 0, SHOT_A[1], -1))
    s.expect_con(
        f"traceent {E_BAR} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.421 endpos=430.00,158.00,",
        f"normal=-0.35,0.35,0.87 contents={CONTENTS_MONSTER} entity={E_BAR} surface=-/0/0",  # the turned up axis
    )
    s.expect_con(f"traceent {E_BALL} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.583 ")
    s.expect_con(f"touching {E_PROBE} {E_INLINE} 0 1")
    s.expect_con(f"touching {E_PLAIN} {E_BAR} 0 0")
    s.expect_con(f"sweepent {E_BAR} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.428 ", "entity=0 ")
    s.expect_con(f"sweepent {E_BAR} mask={MASK_ALL}", "normal=0.00,0.00,1.00")
    s.expect_con(
        f"sweepent {E_PLAIN} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.375 "
        "endpos=300.00,200.00,16.03 normal=0.00,0.00,1.00 ",
        "entity=0 ",
    )
    for verb in ("touchbox", "untouchbox", "touch", "untouch"):
        s.expect_con(f"{verb} {E_TRIG2} 1")
    s.expect_con(f"touchbox {E_TRIG3} 1")  # its turned bounds reach the second spot; the shape does not
    s.expect_no_con(f"touch {E_TRIG3} 1")
    s.expect_con(f"touch {E_INLINE} 1")
    s.expect_con(f"untouch {E_INLINE} 1")
    # what the KPNP client is sent
    level = "level serial={} map=" + MAP + " open=1"
    prefixed = f"class prefixed id=3 name=kp.entity {ENTITY_FIELDS}"
    s.expect_kpnp_order(1, level.format(1), level.format(2), prefixed, level.format(3), prefixed)
    s.expect_kpnp_count(1, "class prefixed ", 2)
    s.expect_kpnp_order(
        1,
        level.format(2),
        shape_line(E_BAR, 1, BAR_BOX),
        shape_line(E_BALL, 2, (-8, -16, -16, 24, 16, 16)),  # the cube about the ball, in the entity's frame
        shape_line(E_BAR, 1, (-40, -8, -8, 40, 8, 8)),
        shape_line(E_BAR),
        f"gone e={E_BALL}",
        f"seen e={E_BALL} ",
        shape_line(E_BALL),
        shape_line(E_BALL, 2, (-8, -8, -8, 8, 8, 8)),
        level.format(3),
        shape_line(E_BALL),
    )
    s.expect_kpnp_count(1, "shape e=", 7)
    for e in (E_NOTSOLID, E_TRIG2, E_TRIG3, E_INLINE):
        s.expect_no_kpnp(1, f"shape e={e} ")
    return s


def shape_p32_play(s: Scenario, *, kpnp: bool) -> None:
    """entity_shape_p32's play: client 1 (a KPNP client with kpnp, else a protocol 32 one) joins at half a second and
    the protocol 32 client 2 at three seconds, when client 1 is in the game; the game puts each in the second room, in
    sight of the shaped entities, where it stands; the stub game sets, changes and clears shapes as entity_shape's
    second level does"""
    s.set("sv_kpnp", "1" if kpnp else "0")
    s.client(500, options=("kpnp",) if kpnp else ()).move(MOVE_MSEC)
    s.client(3000).move(MOVE_MSEC)
    s.sv(0, "enttable")
    shape_world(s.sv, 0, inline=True)
    s.sv(20, "player", 1)
    s.sv(20, "ps", "origin", *SHAPE_VIEW)
    s.sv(40, "player", 2)
    s.sv(40, "ps", "origin", *SHAPE_VIEW2)
    s.sv(45, "eshape", E_BAR, "box", *BAR_BOX)
    s.sv(45, "eshape", E_BALL, "ball", 8, 0, 0, 16)
    s.sv(45, "eshape", E_NOTSOLID, "box", -8, -8, -8, 8, 8, 8)
    s.sv(50, "eshape", E_BAR, "box", -40, -8, -8, 40, 8, 8)
    s.sv(55, "eshape", E_BAR, "clear")
    s.sv(60, "remove", E_BALL)
    s.sv(61, "shape", E_BALL, "bbox", 400, 40, 64, 90, -16, -16, -16, 16, 16, 16)
    s.sv(61, "set", E_BALL, "model", BALL)
    s.sv(65, "eshape", E_BALL, "ball", 0, 0, 0, 8)
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    for e in (E_BAR, E_BALL, E_NOTSOLID):
        s.expect_con(f"eshape {e} 0")


@scenario
def entity_shape_p32() -> Scenario:
    """A protocol 32 client on a level whose game gives entities shapes, set, changed and cleared while it plays, with
    a KPNP client in the game too (sv_kpnp 1): it is sent what entity_shape_p32_off sends it, where the server has KPNP
    off. Compare the two plays' svrec.txt at every bless: client 2's datagrams out (the "out 2" lines) and its entity
    lines are the same in both. Their wire lines' per=2: values are not: the challenge client 2 is sent comes from the
    server's random sequence, which the KPNP client's connection advances otherwise than a protocol 32 client's, and
    the client's move checksums follow it. A shape moves an entity's bounds, and so what a client is sent, so this
    comparison is made with KPNP off, not with a level without shapes."""
    s = new(entity_shape_p32, 8000)
    shape_p32_play(s, kpnp=True)
    s.expect_kpnp_count(1, "shape e=", 6)
    s.expect_gaps(1)
    return s


@scenario
def entity_shape_p32_off() -> Scenario:
    """entity_shape_p32's play with KPNP off (sv_kpnp 0), client 1 a protocol 32 client standing where the KPNP client
    stood: client 2 is sent what it is sent there."""
    s = new(entity_shape_p32_off, 8000)
    shape_p32_play(s, kpnp=False)
    return s


SHAPE_ROLLED = (0, 90, 90)  # the target's angles: facing +y, rolled onto its right side (its up axis along -x)
# a capsule for the rolled target: its ends on its up axis at -16 and 40, radius 8, so lying on its side it runs along x
# from 40 behind its origin to 16 ahead, with a rounded end of radius 8 at each and 8 each way in y and z
ANTILAG_CAPSULE = ("capsule", 0, 0, -16, 0, 0, 40, 8)


def shape_lag_shot(
    f: Callable[[], Scenario],
    *,
    seen: tuple[int, int, int] = LAG_SEEN,
    now: tuple[int, int, int] = LAG_NOW,
    shooter: tuple[int, int, int] = LAG_SHOOTER,
    yaw: float = 90,
    shape: bool = True,
    call: tuple[object, ...] = ("box", -16, -16, -24, 16, 16, 48),
) -> Scenario:
    """kpnp_antilag_hit's shot on a level whose game looked the entity extension up; with shape, the target is turned by
    SHAPE_ROLLED and, from the frame the game freezes it, given the shape that call names (the words of an eshape line
    after the entity). The default is its own box (-16 -16 -24 to 16 16 48, its mins..maxs), which lying on its side
    covers x from 48 behind its origin to 24 ahead, z 16 each way"""
    s = lag_shot(f, 200, seen=seen, now=now, shooter=shooter, yaw=yaw, options=("kpnp",))
    s.set("sv_kpnp", "1")
    s.sv(0, "enttable")
    if shape:
        s.sv(20, "player", 2)
        s.sv(20, "pangles", *SHAPE_ROLLED)
        s.sv(20, "eshape", 2, *call)
        s.expect_con("eshape 2 0")
    s.expect_gaps(1)
    return s


@scenario
def entity_shape_antilag() -> Scenario:
    """Lag compensation with a shape: the shooter fires where he sees a target lying on its side, whose turned shape
    crosses the line of fire there and whose upright box would not; the server puts the target back with its angles
    and its shape, the shot hits the shape's face, and the hit is carried onto the body where it is now."""
    s = shape_lag_shot(entity_shape_antilag, seen=(104, 160, 32))
    s.expect_con("shot 1 2 152 144 32")  # the face at y 144, moved by the 88 units the target went
    return s


@scenario
def entity_shape_antilag_upright() -> Scenario:
    """Lag compensation with a shape: the shooter fires where he sees the target lying on its side, at a height where
    its upright box would cross the line of fire and its turned shape passes above it; the server puts the target back
    with its shape, and the shot misses."""
    s = shape_lag_shot(entity_shape_antilag_upright, seen=(64, 160, 52), now=(192, 160, 52))
    s.expect_con("shot 1 0 ")
    return s


@scenario
def entity_shape_antilag_inside() -> Scenario:
    """Lag compensation with a shape: the shooter stands inside the turned shape of the target as he sees it, but not
    inside its upright box there, and fires away from it: the server finds the shot's start inside the shape it would
    put back, leaves the target where it is now, and the shot misses."""
    s = shape_lag_shot(
        entity_shape_antilag_inside, seen=(100, 64, 32), now=(192, 192, 32), shooter=(64, 64, 32), yaw=180
    )
    s.expect_con("shot 1 0 ")
    return s


@scenario
def entity_shape_antilag_none() -> Scenario:
    """kpnp_antilag_hit's shot on a level whose game looked the entity extension up and gave the target no shape: the
    server puts the target back as it does without the table, and the shot hits as it does there."""
    s = shape_lag_shot(entity_shape_antilag_none, shape=False)
    s.expect_con("shot 1 2 ")
    return s


# ---- a capsule shape (game/kp_entity.h's ShapeSetCapsule) ----

# the stub game's capprobe checklist in the header's order, each check and the status it must answer (1 BAD_ENTITY,
# 2 BAD_VALUE, 0 OK)
CAPSULE_PROBE = ("setcapsule_entity 1", "setcapsule_value 2", "setcapsule_ok 0", "setcapsule_ball 0", "clear_ok 0")
# the entities of the capsule level (with MAXCLIENTS 4: the door is 5): CAP_TURNED, a capsule turned by pitch 30 and yaw
# 45; CAP_BALL, a capsule whose ends meet (held as a ball); CAP_BOX and CAP_NEAR, boxes beside its ends, the first
# touching the capsule and the second inside its bounds only; CAP_CROSS, a capsule across its lower end; CAP_FLAT, a
# capsule far from the others; CAP_SWEEP, a copy of CAP_TURNED with CAP_LOW, a plain box, under its lower end
CAP_TURNED, CAP_BALL, CAP_BOX, CAP_NEAR, CAP_CROSS, CAP_FLAT, CAP_SWEEP, CAP_LOW = range(6, 14)
CAP_ENDS = (-32, 0, 0, 32, 0, 0)  # CAP_TURNED's ends; the radius 8 makes its bounds -40 -8 -8 to 40 8 8
CAP_BOUNDS = (-40, -8, -8, 40, 8, 8)
# each shaped entity of the level: its number, its origin, its pitch and yaw, its solid box (mins..maxs) and the words
# of its eshape line after the number
CAP_SHAPES = (
    (CAP_TURNED, (400, 128, 64), (30, 45), CAP_BOUNDS, ("capsule", *CAP_ENDS, 8)),
    (CAP_BALL, (436, 156, 48), (0, 0), (-16, -16, -16, 16, 16, 16), ("capsule", 0, 0, 0, 0, 0, 0, 16)),
    (CAP_BOX, (372, 104, 72), (0, 0), (-8, -8, -8, 8, 8, 8), ("box", -8, -8, -8, 8, 8, 8)),
    (CAP_NEAR, (420, 108, 56), (0, 0), (-8, -8, -8, 8, 8, 8), ("box", -8, -8, -8, 8, 8, 8)),
    (CAP_CROSS, (420, 148, 48), (0, 135), (-32, -8, -8, 32, 8, 8), ("capsule", -24, 0, 0, 24, 0, 0, 8)),
    (CAP_FLAT, (300, 200, 64), (0, 0), (-32, -8, -8, 32, 8, 8), ("capsule", -24, 0, 0, 24, 0, 0, 8)),
    (CAP_SWEEP, (330, 60, 64), (30, 45), CAP_BOUNDS, ("capsule", *CAP_ENDS, 8)),
)
# CAP_TURNED's ends in the world: its origin plus the ends turned by pitch 30 and yaw 45, whose x axis points
# (0.612, 0.612, -0.5): the low end b at 400 + 19.6, 128 + 19.6, 64 - 16 = 419.6 147.6 48 and the high end a at
# 380.4 108.4 80, both of radius 8; its bounds are x 372.4 to 427.6, y 100.4 to 155.6, z 40 to 88
#
# the shots (gi.trace of a point with every contents, then TraceEntity), start and end, with what each does to
# CAP_TURNED: the first meets the rounded cap of the high end from nearly along the capsule's axis (fraction 0.881,
# hit 375.36 103.36 83.69, normal -0.63 -0.63 0.46), the second the same cap from above (0.371, 382 112 87, normal
# 0.20 0.45 0.87) at a point the cylinder does not cover, the third the cylinder from above (0.606, 420 148 56.94,
# normal 0.35 0.35 0.87, the up axis of the turned frame), the fourth passes inside the capsule's bounds, 33.9 from
# its axis, and misses
CAP_SHOT_END = ("341 69 111", "380 108 80")
CAP_SHOT_CAP = ("382 112 110", "382 112 48")
CAP_SHOT_SIDE = ("420 148 103", "420 148 27")
CAP_SHOT_MISS = ("376 152 100", "376 152 20")


def capsule_world(add: Callable[..., None], frame: int) -> None:
    """the capsule level's entities at frame: each of CAP_SHAPES as a solid box at its origin (its yaw as the shape
    line gives it, its pitch and yaw as the angles), and CAP_LOW at 350 80 16 (z 0 to 32)"""
    for e, origin, (pitch, yaw), box, _ in CAP_SHAPES:
        add(frame, "shape", e, "bbox", *origin, yaw, *box)
        add(frame, "set", e, "angles", pitch, yaw, 0)
        add(frame, "set", e, "model", BALL if e == CAP_BALL else BOX)
    add(frame, "shape", CAP_LOW, "bbox", 350, 80, 16, 0, -16, -16, -16, 16, 16, 16)
    add(frame, "set", CAP_LOW, "model", CUBE)


@scenario
def entity_shape_capsule() -> Scenario:
    """A KPNP client on a level whose game gives entities capsule shapes: capprobe answers every status of
    ShapeSetCapsule in the header's order (ends that meet once rounded are a ball); a capsule turned by pitch 30 and
    yaw 45 is hit by a shot along its axis and by one from above at its rounded end, and by a shot at its side, and
    missed by one that passes inside its bounds, through gi.trace and TraceEntity alike; a zero-length trace at a point
    inside its rounded end starts in it. ShapeTouching of the capsule answers 1 for a ball, a box and a capsule that
    reach it, and 0 for a box inside its bounds only and a capsule far away; a capsule 8 above a plain box does not
    touch it. ShapeSweep of a capsule stops on the world and on a box under its low end. The client is sent each shape:
    kind 3 with its bounds and ends, kind 2 for the capsule whose ends meet."""
    s = new(entity_shape_capsule, 8000)
    s.set("sv_kpnp", "1")
    s.client(500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "enttable")
    capsule_world(s.sv, 0)
    s.sv(10, "capprobe", CAP_LOW)  # before the client is in sight of the entity, which ends with no shape
    s.sv(20, "player", 1)
    s.sv(20, "ps", "origin", *SHAPE_VIEW)
    for e, *_, call in CAP_SHAPES:
        s.sv(45, "eshape", e, *call)
        s.expect_con(f"eshape {e} 0")
    for start, end in (CAP_SHOT_END, CAP_SHOT_CAP, CAP_SHOT_SIDE, CAP_SHOT_MISS):
        s.sv(50, "trace", MASK_ALL, start, end)
        s.sv(50, "traceent", CAP_TURNED, MASK_ALL, start, end)
    # inside the high end's cap, 4.1 from its centre
    s.sv(50, "traceent", CAP_TURNED, MASK_ALL, "381 109 84", "381 109 84")
    s.sv(50, "trace", MASK_ALL, "381 109 84", "381 109 84")
    for other in (CAP_BALL, CAP_BOX, CAP_CROSS, CAP_NEAR, CAP_FLAT):
        s.sv(50, "touching", CAP_TURNED, other)
    s.sv(50, "touching", CAP_SWEEP, CAP_LOW)
    s.sv(50, "sweepent", CAP_FLAT, 300, 200, -64, MASK_ALL)  # down onto the floor
    s.sv(50, "sweepent", CAP_SWEEP, 330, 60, -60, MASK_ALL)  # down onto CAP_LOW
    # the probe
    for check in CAPSULE_PROBE:
        s.expect_con(f"capprobe {check} ok")
    s.expect_no_con("capprobe", "FAIL")
    # the shots: a hit has the entity's number, a miss the world's
    hit = f"entity={CAP_TURNED}"
    for (_start, end), said in (
        (CAP_SHOT_END, f"fraction=0.881 {hit}"),
        (CAP_SHOT_CAP, f"fraction=0.371 {hit}"),
        (CAP_SHOT_SIDE, f"fraction=0.606 {hit}"),
        (CAP_SHOT_MISS, "fraction=1.000 entity=0"),
    ):
        s.expect_con(trace_line(end, said))
    cap_hit = f"contents={CONTENTS_MONSTER} {hit} surface=-/0/0"
    s.expect_con(
        f"traceent {CAP_TURNED} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.881 "
        f"endpos=375.36,103.36,83.69 normal=-0.63,-0.63,0.46 {cap_hit}"
    )
    s.expect_con(
        f"traceent {CAP_TURNED} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.371 "
        f"endpos=382.00,112.00,87.00 normal=0.20,0.45,0.87 {cap_hit}"
    )
    s.expect_con(
        f"traceent {CAP_TURNED} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.606 "
        f"endpos=420.00,148.00,56.94 normal=0.35,0.35,0.87 {cap_hit}"
    )
    s.expect_con(f"traceent {CAP_TURNED} mask={MASK_ALL} " + _missed(0, 0, CAP_SHOT_MISS[1], -1))
    s.expect_con(
        f"traceent {CAP_TURNED} mask={MASK_ALL} status=0 allsolid=1 startsolid=1 fraction=0.000 "
        "endpos=381.00,109.00,84.00 normal=0.00,0.00,0.00 "
    )
    s.expect_con(trace_line("381 109 84", f"fraction=0.000 {hit}"))
    # the touches: the ball, the box and the capsule reach CAP_TURNED's ends; the box inside its bounds is 9 clear of
    # it and the far capsule does not reach it; CAP_LOW, a plain box, is 8 under CAP_SWEEP's low end
    for other, touching in (
        (CAP_BALL, 1),
        (CAP_BOX, 1),
        (CAP_CROSS, 1),
        (CAP_NEAR, 0),
        (CAP_FLAT, 0),
    ):
        s.expect_con(f"touching {CAP_TURNED} {other} 0 {touching}")
    s.expect_con(f"touching {CAP_SWEEP} {CAP_LOW} 0 0")
    # the sweeps: CAP_FLAT lies along x with its axis 64 up, so its lowest points are 56 up and it stops 56 down on
    # the floor; CAP_SWEEP's low end is 40 up, and the top of CAP_LOW is 8 below that
    s.expect_con(
        f"sweepent {CAP_FLAT} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.437 "
        "endpos=300.00,200.00,8.03 normal=0.00,0.00,1.00 ",
        "entity=0 ",
    )
    s.expect_con(
        f"sweepent {CAP_SWEEP} mask={MASK_ALL} status=0 allsolid=0 startsolid=0 fraction=0.064 "
        f"endpos=330.00,60.00,56.03 normal=0.00,0.00,1.00 ",
        f"entity={CAP_LOW} ",
    )
    # what the client is sent
    s.expect_kpnp(1, shape_line(CAP_TURNED, 3, CAP_BOUNDS, CAP_ENDS))
    s.expect_kpnp(1, shape_line(CAP_BALL, 2, (-16, -16, -16, 16, 16, 16)))  # ends that meet: sent as the ball
    s.expect_kpnp(1, shape_line(CAP_BOX, 1, (-8, -8, -8, 8, 8, 8)))
    s.expect_kpnp(1, shape_line(CAP_CROSS, 3, (-32, -8, -8, 32, 8, 8), (-24, 0, 0, 24, 0, 0)))
    s.expect_kpnp(1, shape_line(CAP_FLAT, 3, (-32, -8, -8, 32, 8, 8), (-24, 0, 0, 24, 0, 0)))
    s.expect_no_kpnp(1, f"shape e={CAP_LOW} ")
    s.expect_kpnp_count(1, "shape e=", 7)  # one line for each of entities 6 to 12
    s.expect(1, "spawned", 7500)
    s.expect_gaps(1)
    return s


@scenario
def entity_shape_antilag_capsule() -> Scenario:
    """Lag compensation with a capsule: the shooter fires where he sees a target lying on its side, one of whose rounded
    ends crosses the line of fire there and which has left it now; the server puts the target back with its angles and
    its shape, the shot hits the end's cap, and the hit is carried onto the body where it is now."""
    s = shape_lag_shot(entity_shape_antilag_capsule, seen=(104, 160, 32), call=ANTILAG_CAPSULE)
    s.expect_con("shot 1 2 152 152 32")  # the cap's point at y 152, moved by the 88 units the target went
    return s


@scenario
def entity_shape_antilag_capsule_bounds() -> Scenario:
    """Lag compensation with a capsule: the shooter fires where he sees the target lying on its side, at a point inside
    its bounds but 8.5 from the centre of its rounded end (6 aside and 6 above, the end's radius 8); the server puts
    the target back with its shape, and the shot misses."""
    s = shape_lag_shot(
        entity_shape_antilag_capsule_bounds, seen=(104, 160, 32), shooter=(58, 32, 38), call=ANTILAG_CAPSULE
    )
    s.expect_con("shot 1 0 ")
    return s


# ---- an entity's part layout (game/kp_entity.h): KPNP clients are sent the level's layouts and each number ----

# the stub game's layoutprobe checklist in the header's order, each check and the status it must answer on a level with
# room for layouts (1 BAD_ENTITY, 6 BAD_LAYOUT, 2 BAD_VALUE, 7 BAD_TIME, 0 OK); on a level whose tables are at the
# bound the room checks answer NO_ROOM (5) instead (LAYOUT_PROBE_FULL)
LAYOUT_PROBE = (
    *(f"{check} 6" for check in ("layout_zero", "layout_past", "layout_negative", "layout_first")),
    *(
        f"{check} 2"
        for check in (
            "count_past",
            "count_negative",
            "groups_null",
            "parts_shared",
            "parts_zero",
            "parts_past",
            "turn_past",
            "frame_rule_past",
            "frame_past",
            "factor_nan",
            "factor_past",
            "clamp_inf",
            "yaw_past",
            "pitch_past",
            "min_above_max",
            "pivot_past",
            "offset_nan",
        )
    ),
    "room 0",
    "empty 0",
    "set_ok 0",
    "clear_ok 0",
    *(f"{check} 1" for check in ("entity_world", "entity_negative", "entity_past", "entity_unused", "entity_first")),
    "entity_layout_past 6",
    "entity_layout_negative 6",
    "entity_not_set 0",
    "entity_none 0",
)
LAYOUT_PROBE_FULL = ("room 5", "set_ok 5")
LAYOUT_PROBE_LATE = ("late 7", "late_first 7", "entity_late 0")
LAYOUT_TABLE = "table id=12 name=KP_part_layouts entries="  # the scripted KPNP client's line of the table's declaration
TABLES_BOUND = (20000, 12000, 11584)  # wide table sizes that take the level's entries in all to the bound, 65,536
LA, LB, LC = range(MAXCLIENTS + 2, MAXCLIENTS + 5)  # the entities the part layout scenarios give numbers


@dataclass(frozen=True)
class PartGroup:
    """a group of a part layout (game/kp_entity.h), as a partlayout line gives it"""

    parts: int
    turn: int = 0
    factors: tuple[float, float] = (1, 1)
    yaw: tuple[float, float] = (-180, 180)
    pitch: tuple[float, float] = (-90, 90)
    pivot: tuple[float, float, float] = (0, 0, 0)
    offset: tuple[float, float, float] = (0, 0, 0)
    frame_rule: int = 0
    frame: int = 0

    def reals(self) -> tuple[float, ...]:
        """the factors, the clamps, the pivot and the offset, in the record's order"""
        return (*self.factors, *self.yaw, *self.pitch, *self.pivot, *self.offset)

    def words(self) -> list[object]:
        """the partlayout line's words after the layout number"""
        return [hex(self.parts), self.turn, *(f"{v:g}" for v in self.reals()), self.frame_rule, self.frame]

    def text(self) -> str:
        """the group's part of its layout's table entry: sixteen words of eight lowercase hexadecimal digits, most
        significant first, a real as its IEEE 754 binary32 bits"""
        bits = [struct.unpack("<I", struct.pack("<f", v))[0] for v in self.reals()]
        return "".join(f"{w:08x}" for w in (self.parts, self.turn, *bits, self.frame_rule, self.frame))


# layout 1: parts 2 and 7 at the entity's pose; parts 0, 1 and 3, the model and the attached models turned by the
# direction (the pitch by half) within clamps about a pivot, moved by an offset, at fixed frame 3. Layout 2: part 3
# lifted. Layout 3: the model with a negative factor, a pivot, an offset of -0 and the last fixed frame there is
LAYOUT_1 = (
    PartGroup(0x84),
    PartGroup(
        0x30B,
        turn=1,
        factors=(1, 0.5),
        yaw=(-60, 60),
        pitch=(-45, 45),
        pivot=(0, 0, 24),
        offset=(8, 0, 4),
        frame_rule=1,
        frame=3,
    ),
)
LAYOUT_2 = (PartGroup(0x8, offset=(0, 0, 12)),)
LAYOUT_3 = (
    PartGroup(
        0x100,
        turn=1,
        factors=(-1.5, 2),
        yaw=(-90, 90),
        pitch=(-30, 30),
        pivot=(4, -2, 0),
        offset=(-0.0, 0, 0),
        frame_rule=1,
        frame=65535,
    ),
)


def define_layout(add: Callable[..., None], frame: int, layout: int, groups: tuple[PartGroup, ...]) -> None:
    """the stub game's partlayout lines that give layout its groups, one a line, at frame"""
    for g in groups:
        add(frame, "partlayout", layout, *g.words())


def layouts_line(layout: int, groups: tuple[PartGroup, ...]) -> str:
    """the scripted KPNP client's line for layout's table entry"""
    return f"layouts {layout} " + "".join(g.text() for g in groups)


def layout_line(entity: int, layout: int) -> str:
    """the scripted KPNP client's line for an entity's layout number"""
    return f"layout e={entity} layout={layout}"


def layout_world(add: Callable[..., None], frame: int) -> None:
    """the part layout levels' entities at frame, near where players start: LA a box, LB a ball, LC a cube"""
    add(frame, "spawn", LA, BOX, 160, 64, 0)
    add(frame, "spawn", LB, BALL, 144, 132, 8)
    add(frame, "spawn", LC, CUBE, 128, 200, 8)


def part_layout_play(s: Scenario) -> None:
    """part_layout's five levels (its docstring)"""
    s.set("sv_kpnp", "1")
    s.client(500, 16000, options=("kpnp",)).move(15500)
    layout_world(s.sv, 0)
    s.sv(0, "layoutprobe", LA)
    define_layout(s.sv, 0, 1, LAYOUT_1[:1])
    s.sv(10, "elayout", LA, 1)
    s.sv(30, "changemap", MAP)

    def next_line(frame: int, *words: object) -> None:
        next_map(s, *words, frame=frame)

    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(0, "layoutprobe", LA)
    next_line(15, "layoutprobe", LA, "late")
    next_line(20, "elayout", LB, 4)
    next_line(30, "changemap", MAP)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    define_layout(next_line, 0, 1, LAYOUT_1)
    define_layout(next_line, 0, 3, LAYOUT_3)
    next_line(0, "elayout", LA, 1)
    next_line(0, "elayout", LB, 3)
    next_line(10, "elayout", LA, 3)
    next_line(15, "elayout", LB, 0)
    next_line(20, "elayout", LC, 2)  # within the table, an empty entry
    next_line(25, "remove", LA)
    next_line(26, "spawn", LA, BOX, 160, 64, 0)
    next_line(40, "changemap", MAP)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(10, "elayout", LB, 1)
    next_line(20, "changemap", MAP)
    next_line(0, "tables", *TABLES_BOUND)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(0, "layoutprobe", LA)
    define_layout(next_line, 0, 1, LAYOUT_1[:1])
    next_line(10, "elayout", LB, 1)
    for t in (2500, 8500, 15000):
        s.expect(1, "spawned", t)
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)


@scenario
def part_layout() -> Scenario:
    """A KPNP client plays five levels. On the first the stub game has not looked up the entity extension: the entity
    class has no field under the project's prefix, and its partlayout, elayout and layoutprobe lines print that there is
    no table. The second level's game looks the table up as the map spawns and defines no layout: the entity class ends
    with the extension's fields, KP_part_layout then KP_light, no KP_part_layouts table is declared, every check of the
    probe answers as the extension's rules say (BAD_TIME from a later frame), and the client is sent a number the game
    gives an entity though no layout is defined. On the third the game defines layouts 1 (two groups) and 3 as the map
    spawns: the client is sent the table with 4 entries and the two layouts' entries, bit for bit, and each number the
    game gives, changes and takes away, the number of a layout the table leaves empty, and none for an entity the game
    frees and spawns again. The fourth level defines no layout: no table, no entity keeps its number, and a number the
    game gives is sent. On the fifth the game declares wide tables at the bound: LayoutDefine answers NO_ROOM (the
    probe's room checks too), and no table is declared."""
    s = new(part_layout, 17000)
    part_layout_play(s)
    for verb in ("partlayout", "elayout", "layoutprobe"):
        s.expect_con(f"{verb}: no table")
    for check in (*LAYOUT_PROBE, *LAYOUT_PROBE_LATE, *LAYOUT_PROBE_FULL):
        s.expect_con(f"layoutprobe {check} ok")
    s.expect_no_con("layoutprobe", "FAIL")
    s.expect_con(f"elayout {LB} 0")
    s.expect_con("partlayout 1 0")
    s.expect_con("partlayout 3 0")
    s.expect_con("tables declare 0 " + " ".join(str(n) for n in TABLES_BOUND))
    s.expect_con("partlayout 1 5")  # NO_ROOM
    level = "level serial={} map=" + MAP + " open={}"
    prefixed = f"class prefixed id=3 name=kp.entity {ENTITY_FIELDS}"
    s.expect_kpnp_order(
        1,
        level.format(1, 1),
        level.format(2, 1),
        prefixed,
        level.format(3, 1),
        prefixed,
        level.format(4, 1),
        prefixed,
        level.format(5, 0),
        prefixed,
    )
    s.expect_kpnp_count(1, "class prefixed ", 4)
    s.expect_kpnp_order(
        1,
        level.format(2, 1),
        layout_line(LB, 4),
        level.format(3, 1),
        LAYOUT_TABLE + "4",
        layouts_line(1, LAYOUT_1),
        layouts_line(3, LAYOUT_3),
        layout_line(LA, 1),
        layout_line(LB, 3),
        layout_line(LA, 3),
        layout_line(LB, 0),
        layout_line(LC, 2),
        f"gone e={LA}",
        f"seen e={LA} ",
        layout_line(LA, 0),
        level.format(4, 1),
        layout_line(LC, 0),
        layout_line(LB, 1),
        level.format(5, 0),
        layout_line(LB, 0),
        layout_line(LB, 1),
    )
    s.expect_kpnp_count(1, LAYOUT_TABLE, 1)
    s.expect_kpnp_count(1, "layouts ", 2)
    s.expect_kpnp_count(1, "layout e=", 11)
    return s


@scenario
def part_layout_tables() -> Scenario:
    """The stub game defines layout 1 as the map spawns and then declares wide tables (declaretables) whose entries in
    all are the bound, 65,536: with the layouts' table's 2 entries counted the declaration is refused (BAD_VALUE), and
    one of a model fewer, which takes the level to the bound with them, is accepted. A KPNP client that states the
    default limits is sent the level, the table of 2 entries and layout 1's entry, and enters it."""
    s = new(part_layout_tables, 6000)
    s.set("sv_kpnp", "1")
    s.client(500, 5000, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "enttable")
    define_layout(s.sv, 0, 1, LAYOUT_1)
    s.sv(0, "declaretables", *TABLES_BOUND)
    s.sv(0, "declaretables", TABLES_BOUND[0] - 1, *TABLES_BOUND[1:])
    layout_world(s.sv, 0)
    s.sv(0, "elayout", LA, 1)
    s.expect_con("declaretables 1 " + " ".join(str(n) for n in TABLES_BOUND))
    s.expect_con(f"declaretables 0 {TABLES_BOUND[0] - 1} {TABLES_BOUND[1]} {TABLES_BOUND[2]}")
    s.expect_kpnp_order(1, "accepted", f"level serial=1 map={MAP} open=0", LAYOUT_TABLE + "2", "entered serial=1")
    s.expect_kpnp_holds(1, f"name=kp.models entries={TABLES_BOUND[0] - 1}")
    s.expect_kpnp(1, layouts_line(1, LAYOUT_1))
    s.expect_kpnp(1, layout_line(LA, 1))
    s.expect_no_kpnp(1, "closed reason=2")
    s.expect(1, "spawned", 4500)
    s.expect_gaps(1)
    return s


@scenario
def part_layout_load() -> Scenario:
    """A coop game (a dedicated server saves only one) on a level whose game defines layouts 1 and 3 and light number 1,
    and gives entities numbers: KPNP client 1 is sent them and leaves; the operator saves, and the game loads the save
    (load). The loaded level starts with no layout, no light and no number: its SpawnEntities defines layout 2 and light
    number 2 alone, and the game gives one entity layout 2 and another light 2 after it has read the level. KPNP client
    2, which joins the loaded level, is sent the fields, each table of 3 entries with entry 2 alone, and the numbers."""
    s = new(part_layout_load, 9000)
    s.set("sv_kpnp", "1")
    s.set("coop", "1")
    # the first snapshot must find client 1 ready: joining at 450 leaves it about 50 ms to spare (about 1,200 bytes of
    # level messages at its rate)
    s.client(450, 2800, options=("kpnp",)).move(MOVE_MSEC)
    s.client(6000, 8500, options=("kpnp",)).move(MOVE_MSEC)
    s.sv(0, "enttable")
    layout_world(s.sv, 0)
    define_layout(s.sv, 0, 1, LAYOUT_1)
    define_layout(s.sv, 0, 3, LAYOUT_3)
    s.sv(0, "elayout", LA, 1)
    s.sv(0, "elayout", LB, 3)
    define_light(s.sv, 0, 1, LIGHT_1)
    s.sv(0, "lightset", LA, 1)
    s.op(3000, "save pl1")
    s.sv(45, "load", "pl1")

    def next_line(frame: int, *words: object) -> None:
        next_map(s, *words, frame=frame)

    next_line(0, "enttable")
    layout_world(next_line, 0)
    define_layout(next_line, 0, 2, LAYOUT_2)
    define_light(next_line, 0, 2, LIGHT_3)
    next_line(5, "elayout", LA, 2)
    next_line(5, "lightset", LB, 2)
    s.expect_con("Saving game...")
    s.expect_con("Loading game...")
    s.expect_kpnp_order(1, LAYOUT_TABLE + "4", layouts_line(1, LAYOUT_1), layouts_line(3, LAYOUT_3))
    s.expect_kpnp_order(1, layout_line(LA, 1), layout_line(LB, 3))
    s.expect_kpnp(2, f"class prefixed id=3 name=kp.entity {ENTITY_FIELDS}")
    s.expect_kpnp_order(2, LAYOUT_TABLE + "3", layouts_line(2, LAYOUT_2))
    s.expect_kpnp_count(2, "layouts ", 1)
    s.expect_kpnp_count(2, "layout e=", 1)
    s.expect_kpnp(2, layout_line(LA, 2))
    s.expect_kpnp_order(2, LIGHT_TABLE + "3", lights_line(2, LIGHT_3))
    s.expect_kpnp_count(2, "lights ", 1)
    s.expect_kpnp_count(2, "light e=", 1)
    s.expect_kpnp(2, light_line(LB, 2))
    s.expect_left(1)
    s.expect_left(2)
    s.expect(1, "spawned", 2500)
    s.expect(2, "spawned", 8000)
    s.expect_gaps(1)
    s.expect_gaps(2)
    return s


# ---- an entity's lights (game/kp_entity.h): KPNP clients are sent the level's light numbers and each entity's ----

# the stub game's lightprobe checklist in the header's order, each check and the status it must answer on a level with
# room for lights (1 BAD_ENTITY, 8 BAD_LIGHT, 2 BAD_VALUE, 5 NO_ROOM, 7 BAD_TIME, 0 OK); on a level whose tables are
# at the bound the room checks answer NO_ROOM instead (LIGHT_PROBE_FULL)
LIGHT_PROBE = (
    *(f"{check} 8" for check in ("light_zero", "light_past", "light_negative", "light_first")),
    "text_null 2",
    *(
        f"{check} 2"
        for check in (
            "key_twice",
            "key_unknown",
            "not_a_number",
            "range_past",
            "cone_past",
            "color_past",
            "cookie_dots",
            "not_closed",
            "outside",
        )
    ),
    "entry_past 5",
    "entry_bound 0",
    "entry_empty 0",
    "room 0",
    "empty 0",
    "set_ok 0",
    "clear_ok 0",
    *(f"{check} 1" for check in ("entity_world", "entity_negative", "entity_past", "entity_unused", "entity_first")),
    "entity_light_past 8",
    "entity_light_negative 8",
    "entity_not_set 0",
    "entity_none 0",
)
LIGHT_PROBE_FULL = ("entry_bound 5", "room 5", "set_ok 5")
LIGHT_PROBE_LATE = ("late 7", "late_first 7", "entity_late 0")
LIGHT_TABLE = "table id=13 name=KP_lights entries="  # the scripted KPNP client's line of the table's declaration
LIGHT_ENTRY_MOST = 32512  # KPNP_LIB_ENTRY_MOST: the longest entry of a light number this server's libkpnp sends
LIGHT_WORDS = 32  # a light's words in KP_lights as this server writes them, its word count first


def wire_word(value: float) -> int:
    """a real as KP_lights' word holds it: its IEEE 754 binary32 bits"""
    return int(struct.unpack("<I", struct.pack("<f", value))[0])


def binary32(value: float) -> float:
    """value rounded to a 32-bit float, as the engine keeps it"""
    return float(struct.unpack("<f", struct.pack("<f", value))[0])


@dataclass(frozen=True)
class Light:
    """a light of LightDefine's text (game/kp_entity.h): its keys, each at the header's default unless given"""

    kind: str = "point"
    color: tuple[float, float, float] = (1, 1, 1)
    intensity: float = 1
    range: float = 300
    cone: float = 60
    cone_inner: float = 0
    shadows: int = 0
    nearclip: float = 4
    beam: float = 0
    flare: float = 0
    flare_size: float = 8
    flare_offset: tuple[float, float, float] = (0, 0, 0)
    style: int | None = None
    cookie: str = ""
    attach: str = "entity"
    offset: tuple[float, float, float] = (0, 0, 0)
    aim: str = "attach"
    converge: tuple[float, float] = (40, 380)
    angles: tuple[float, float, float] = (0, 0, 0)
    view_offset: tuple[float, float, float] | None = None

    def block(self) -> str:
        """the light's block of LightDefine's text: the keys not at their default, each ' a double quote (a scene's
        word cannot hold one)"""
        default = Light()
        pairs = []
        for key in (f.name for f in fields(self)):
            value = getattr(self, key)
            if value == getattr(default, key):
                continue
            text = " ".join(f"{v:g}" for v in value) if isinstance(value, tuple) else str(value)
            pairs.append(f"{key} '{text}'" if " " in text else f"{key} {text}")
        return "{ " + " ".join(pairs) + " }"

    def text(self) -> str:
        """the light's part of its number's KP_lights entry: its words of eight lowercase hexadecimal digits, most
        significant first, a real as its binary32 bits, then the cookie's bytes as two digits each"""
        attach, _, part = self.attach.partition(" ")
        reals = (
            *(binary32(binary32(c) * binary32(self.intensity)) for c in self.color),
            self.range,
            self.cone,
            self.cone_inner,
            self.nearclip,
            self.beam,
        )
        words = [
            LIGHT_WORDS,
            ("point", "spot").index(self.kind) + 1,
            self.shadows | (2 if self.view_offset else 0),
            *(wire_word(v) for v in reals),
            0 if self.style is None else self.style + 1,
            ("entity", "direction", "part").index(attach),
            int(part or 0),
            *(wire_word(v) for v in self.offset),
            ("attach", "direction", "converge").index(self.aim),
            *(wire_word(v) for v in (*self.angles, *(self.view_offset or (0, 0, 0)), *self.converge)),
            *(wire_word(v) for v in (self.flare, self.flare_size, *self.flare_offset)),
            len(self.cookie),
        ]
        return "".join(f"{w:08x}" for w in words) + self.cookie.encode().hex()


# light 1: a flashlight on the entity's direction, with a cookie and a view_offset, and a styled point light with a
# flare on part 3; light 3: a spot that aims where the entity looks
LIGHT_1 = (
    Light(
        kind="spot",
        color=(1, 0.96, 0.9),
        range=900,
        cone_inner=18,
        shadows=1,
        nearclip=8,
        beam=0.25,
        cookie="pics/lights/lens.png",
        attach="direction",
        offset=(0, -6, 18),
        view_offset=(10, -7, -6),
    ),
    Light(
        color=(1, 0.5, 0.25),
        intensity=2,
        range=200,
        style=5,
        attach="part 3",
        flare=1.5,
        flare_size=12,
        flare_offset=(2, 0, 1),
    ),
)
LIGHT_3 = (Light(kind="spot", cone=40, aim="converge", converge=(50, 400), angles=(10, -20, 0)),)
LIGHT_FULL = (Light(),) * 127  # as many lights of the defaults as fill an entry to LIGHT_ENTRY_MOST


def define_light(add: Callable[..., None], frame: int, light: int, lights: tuple[Light, ...]) -> None:
    """the stub game's lightdef line that gives light number light its lights, at frame"""
    add(frame, "lightdef", light, '"' + " ".join(x.block() for x in lights) + '"')


def lights_line(light: int, lights: tuple[Light, ...]) -> str:
    """the scripted KPNP client's line for light's table entry"""
    text = "".join(x.text() for x in lights)
    return f"lights {light} len={len(text)} {text}"


def light_line(entity: int, light: int) -> str:
    """the scripted KPNP client's line for an entity's light number"""
    return f"light e={entity} light={light}"


def entity_light_play(s: Scenario) -> None:
    """entity_light's five levels (its docstring)"""
    s.set("sv_kpnp", "1")
    s.client(500, 18000, options=("kpnp",)).move(17500)
    layout_world(s.sv, 0)
    s.sv(0, "lightprobe", LA)
    define_light(s.sv, 0, 1, LIGHT_1)
    s.sv(10, "lightset", LA, 1)
    s.sv(30, "changemap", MAP)

    def next_line(frame: int, *words: object) -> None:
        next_map(s, *words, frame=frame)

    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(0, "lightprobe", LA)
    next_line(15, "lightprobe", LA, "late")
    next_line(20, "lightset", LB, 4)
    next_line(30, "changemap", MAP)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    define_light(next_line, 0, 1, LIGHT_1)
    define_light(next_line, 0, 3, LIGHT_3)
    define_light(next_line, 0, 2, LIGHT_FULL)
    define_light(next_line, 0, 2, (Light(),) * 128)  # NO_ROOM: one light more
    next_line(0, "lightset", LA, 1)
    next_line(0, "lightset", LB, 3)
    # the level's 33 KB of declarations reach the client by about frame 17
    next_line(30, "lightset", LA, 3)
    next_line(35, "lightset", LB, 0)
    next_line(40, "lightset", LC, 2)
    next_line(42, "lightset", LB, 4)  # past the table's entries
    next_line(45, "remove", LA)
    next_line(46, "spawn", LA, BOX, 160, 64, 0)
    next_line(60, "changemap", MAP)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(10, "lightset", LB, 1)
    next_line(20, "changemap", MAP)
    next_line(0, "tables", *TABLES_BOUND)
    next_line(0, "enttable")
    layout_world(next_line, 0)
    next_line(0, "lightprobe", LA)
    define_light(next_line, 0, 1, LIGHT_1[:1])
    next_line(10, "lightset", LB, 1)
    for t in (2500, 9500, 17000):
        s.expect(1, "spawned", t)
    s.expect_left(1, levels=True)
    s.expect_clean(1)
    s.expect_gaps(1)


@scenario
def entity_light() -> Scenario:
    """A KPNP client plays five levels. On the first the stub game has not looked up the entity extension: the entity
    class has no field under the project's prefix, and its lightdef, lightset and lightprobe lines print that there is
    no table. The second level's game looks the table up as the map spawns and defines no light: the entity class ends
    with the extension's fields, KP_light last, no KP_lights table is declared, every check of the probe answers as the
    extension's rules say (BAD_TIME from a later frame), and the client is sent a number the game gives an entity
    though no light is defined. On the third the game defines light numbers 1 (two lights), 3 (one) and 2 (127 lights
    of the defaults, an entry of 32,512 bytes, the most this server's protocol library sends) as the map spawns, then
    light 2 again with 128 lights, which LightDefine answers NO_ROOM: the client is sent the table with 4 entries and
    the three entries, bit for bit (light 2's of 127 lights), and each number the game gives, changes and takes away,
    the number past the table's entries, and none for an entity the game frees and spawns again. The fourth level
    defines no light: no table, no entity keeps its number, and a number the game gives is sent. On the fifth the game
    declares wide tables at the bound: LightDefine answers NO_ROOM (the probe's room checks too), and no table is
    declared."""
    s = new(entity_light, 19000)
    entity_light_play(s)
    for verb in ("lightdef", "lightset", "lightprobe"):
        s.expect_con(f"{verb}: no table")
    for check in (*LIGHT_PROBE, *LIGHT_PROBE_LATE, *LIGHT_PROBE_FULL):
        s.expect_con(f"lightprobe {check} ok")
    s.expect_no_con("lightprobe", "FAIL")
    s.expect_con("lightset 0")
    s.expect_con("lightdef 0")
    s.expect_con("tables declare 0 " + " ".join(str(n) for n in TABLES_BOUND))
    s.expect_con("lightdef 5")  # NO_ROOM
    level = "level serial={} map=" + MAP + " open={}"
    prefixed = f"class prefixed id=3 name=kp.entity {ENTITY_FIELDS}"
    s.expect_kpnp_order(
        1,
        level.format(1, 1),
        level.format(2, 1),
        prefixed,
        level.format(3, 1),
        prefixed,
        level.format(4, 1),
        prefixed,
        level.format(5, 0),
        prefixed,
    )
    s.expect_kpnp_count(1, "class prefixed ", 4)
    s.expect_kpnp_order(
        1,
        level.format(2, 1),
        light_line(LB, 4),
        level.format(3, 1),
        LIGHT_TABLE + "4",
        light_line(LA, 1),
        light_line(LB, 3),
        light_line(LA, 3),
        light_line(LB, 0),
        light_line(LC, 2),
        light_line(LB, 4),
        f"gone e={LA}",
        f"seen e={LA} ",
        light_line(LA, 0),
        level.format(4, 1),
        light_line(LB, 0),
        light_line(LC, 0),
        light_line(LB, 1),
        level.format(5, 0),
        light_line(LB, 0),
        light_line(LB, 1),
    )
    s.expect_kpnp(1, lights_line(1, LIGHT_1))
    s.expect_kpnp(1, lights_line(3, LIGHT_3))
    s.expect_kpnp(1, f"lights 2 len={LIGHT_ENTRY_MOST} {Light().text() * 3}")
    s.expect_kpnp_count(1, LIGHT_TABLE, 1)
    s.expect_kpnp_count(1, "lights ", 3)
    s.expect_kpnp_count(1, "light e=", 13)
    s.expect_no_kpnp(1, "closed reason=2")
    return s


@scenario
def entity_light_queue() -> Scenario:
    """A KPNP client joins a level whose game defines light numbers 1 to 8 as the map spawns, each 127 lights of the
    defaults (32,512 bytes, the longest entry this server's protocol library sends). The first seven are taken; the
    eighth would take the level's declarations past what the library can queue for a client, and LightDefine answers
    NO_ROOM. The client is sent the table with 8 entries and the seven entries bit for bit, is not dropped, and leaves
    with its own close."""
    s = new(entity_light_queue, 16000)
    s.set("sv_kpnp", "1")
    s.client(500, 15000, options=("kpnp",)).move(14500)  # the level's 230 KB take about 10 s at the client's rate
    s.sv(0, "enttable")
    layout_world(s.sv, 0)
    for light in range(1, 9):
        define_light(s.sv, 0, light, LIGHT_FULL)
    s.sv(10, "lightset", LA, 7)
    s.expect_con("lightdef 0")
    s.expect_con("lightdef 5")  # NO_ROOM
    s.expect_kpnp(1, LIGHT_TABLE + "8")
    for light in range(1, 8):
        s.expect_kpnp(1, f"lights {light} len={LIGHT_ENTRY_MOST} {Light().text() * 3}")
    s.expect_kpnp_count(1, "lights ", 7)
    s.expect_kpnp(1, light_line(LA, 7))
    s.expect_no_kpnp(1, "closed reason=2")
    s.expect_left(1)
    s.expect_clean(1)
    return s


LIGHT_TEXT_MAP = "gen_light_text"
# kp_light entities after the generated rooms' own: between others, after a comment, with a TrenchBroom layer key and
# with two classnames, and a block of another class whose targetname is kp_light
LIGHT_TEXT_ENTITIES = (
    '{ "classname" "kp_light" "origin" "96 128 96" "range" "256" }\n'
    "// a lamp\n"
    '{ "classname" "kp_light" "kind" "spot" "origin" "160 64 120" "_tb_layer" "1" }\n'
    '{ "classname" "info_null" "targetname" "kp_light" "origin" "448 96 0" }\n'
    '{ "classname" "func_wall" "classname" "kp_light" "origin" "64 64 64" }\n'
)


def entity_lump(data: bytes) -> bytes:
    """a BSP file's entity lump (lump 0) up to its terminator: the text the server gives the game"""
    offset, length = struct.unpack_from("<2i", data, 8)
    return data[offset : offset + length].split(b"\0", 1)[0]


def fnv1a(data: bytes) -> int:
    """the 32-bit FNV-1a hash the stub game's spawntext line prints"""
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


@scenario
def map_light_text() -> Scenario:
    """The game gets a map's entity text as it is, kp_light entities included: on a map of the generated rooms with
    kp_light entities among its own, the stub game's spawntext line prints the length and hash of the text SpawnEntities
    was given, which are those of the map's entity lump."""
    s = new(map_light_text, 1000)
    data = bsp.two_rooms(**gencontent.ROOMS["gen_rooms"], entities=LIGHT_TEXT_ENTITIES)
    lump = entity_lump(data)
    if not lump.endswith(LIGHT_TEXT_ENTITIES.encode()):
        msg = f"{LIGHT_TEXT_MAP}: the generated map's entities do not end with the kp_light blocks"
        raise ValueError(msg)
    s.map = LIGHT_TEXT_MAP
    s.content = {f"maps/{LIGHT_TEXT_MAP}.bsp": data}
    s.sv(5, "spawntext")
    s.expect_con(f"spawntext {len(lump)} {fnv1a(lump):08x}")
    return s


def part_layout_p32_play(s: Scenario, *, kpnp: bool) -> None:
    """part_layout_p32's play: client 1 (a KPNP client with kpnp, else a protocol 32 one) joins at half a second and the
    protocol 32 client 2 at three seconds, when client 1 is in the game; the stub game defines layouts 1 and 3 as the
    map spawns, and gives, changes and takes away numbers while both play"""
    s.set("sv_kpnp", "1" if kpnp else "0")
    s.client(500, options=("kpnp",) if kpnp else ()).move(MOVE_MSEC)
    s.client(3000).move(MOVE_MSEC)
    s.sv(0, "enttable")
    layout_world(s.sv, 0)
    define_layout(s.sv, 0, 1, LAYOUT_1)
    define_layout(s.sv, 0, 3, LAYOUT_3)
    s.sv(45, "elayout", LA, 1)
    s.sv(45, "elayout", LB, 3)
    s.sv(50, "elayout", LA, 3)
    s.sv(55, "elayout", LB, 0)
    s.sv(60, "remove", LA)
    s.sv(61, "spawn", LA, BOX, 160, 64, 0)
    s.sv(65, "elayout", LA, 1)
    s.expect(1, "spawned", 7500)
    s.expect(2, "spawned", 7500)
    s.expect_con(f"elayout {LA} 0")


@scenario
def part_layout_p32() -> Scenario:
    """A protocol 32 client on a level whose game sets part layouts and gives entities numbers, changed and taken away
    while it plays, with a KPNP client in the game too (sv_kpnp 1): the level stays open, and the protocol 32 client is
    sent what part_layout_p32_off sends it, where the server has KPNP off. Compare the two plays' svrec.txt at every
    bless: client 2's datagrams out (the "out 2" lines) and its entity lines are the same in both. Their wire lines'
    per=2: values are not: the challenge client 2 is sent comes from the server's random sequence, which the KPNP
    client's connection advances otherwise than a protocol 32 client's, and the client's move checksums follow it."""
    s = new(part_layout_p32, 8000)
    part_layout_p32_play(s, kpnp=True)
    s.expect_kpnp_order(1, f"level serial=1 map={MAP} open=1", LAYOUT_TABLE + "4")
    s.expect_kpnp_count(1, "layouts ", 2)
    s.expect_kpnp_count(1, "layout e=", 6)
    s.expect_gaps(1)
    return s


@scenario
def part_layout_p32_off() -> Scenario:
    """part_layout_p32's play with KPNP off (sv_kpnp 0), client 1 a protocol 32 client: client 2 is sent what it is
    sent there."""
    s = new(part_layout_p32_off, 8000)
    part_layout_p32_play(s, kpnp=False)
    return s
