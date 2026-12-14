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

import textwrap
from collections.abc import Callable
from dataclasses import dataclass, field

MAP = "gen_rooms"
MAXCLIENTS = 4
FIRST = MAXCLIENTS + 2  # the first entity number a scenario spawns (the clients, then the map's door)
DOOR = MAXCLIENTS + 1
MOVE_MSEC = 20  # the milliseconds of each move command
BOX, TWOBOX, CUBE, BALL = "models/gen/box.md2", "models/gen/twobox.mdx", "models/gen/cube.md2", "models/gen/ball.mdx"


def short(degrees: float) -> int:
    """an angle as a move command carries it: a signed 16-bit share of a turn"""
    v = round(degrees * 65536 / 360) & 0xFFFF
    return v - 0x10000 if v >= 0x8000 else v  # noqa: PLR2004


def quoted(s: str) -> str:
    """a string of an input file (rrtext.h's form)"""
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


@dataclass
class Client:
    """a scripted client: when it joins and leaves (milliseconds; leave 0: it stays) and its input file's lines"""

    number: int
    join: int
    leave: int
    lines: list[str] = field(default_factory=list)

    def __post_init__(self) -> None:
        info = f"\\name\\bot{self.number:02d}\\skin\\male_thug/001 001 001\\rate\\25000\\hand\\0\\fov\\90\\ver\\122"
        self.lines.append(f"info {quoted(info)}")

    def move(self, msec: int, *, yaw: float = 0, pitch: float = 0, fwd: int = 0, side: int = 0, up: int = 0) -> None:
        """move commands for msec milliseconds, one every MOVE_MSEC"""
        cmd = f"angles={short(pitch)},{short(yaw)},0 forwardmove={fwd} sidemove={side} upmove={up}"
        self.lines.extend([f"u {MOVE_MSEC} {cmd}"] * (msec // MOVE_MSEC))

    def text(self) -> str:
        return "\n".join(["svin 1", *self.lines]) + "\n"


@dataclass
class Scenario:
    """a scenario being written: the map, the settings, the clients, the operator's lines, the stub game's sv lines
    (for the first map, in the order of their frames) and the expectations svplay.py checks"""

    doc: str
    end: int
    clients: list[Client] = field(default_factory=list)
    ops: list[tuple[int, str]] = field(default_factory=list)
    sv_lines: list[tuple[int, str]] = field(default_factory=list)
    expects: list[str] = field(default_factory=list)

    def client(self, join: int, leave: int = 0) -> Client:
        c = Client(len(self.clients) + 1, join, leave)
        self.clients.append(c)
        return c

    def op(self, time: int, command: str) -> None:
        self.ops.append((time, command))

    def sv(self, frame: int, *words: object) -> None:
        self.sv_lines.append((frame, " ".join(["sv", str(frame), *(str(w) for w in words)])))

    def expect(self, number: int, state: str, time: int) -> None:
        self.expects.append(f"expect {number} {state} at {time}")

    def files(self, name: str) -> dict[str, str]:
        """the scenario file and its input files, by file name"""
        head = [f"# {line}" for line in textwrap.wrap(self.doc, 116)]
        clients = [
            f"client {c.number} 10.0.0.{c.number}:27901 {1000 + c.number} {c.join} {c.leave} {name}.{c.number}.txt"
            for c in self.clients
        ]
        ops = [f"op {t} {command}" for t, command in sorted(self.ops, key=lambda o: o[0])]
        sv = [line for _, line in sorted(self.sv_lines, key=lambda t: t[0])]
        body = [*head, f"map {MAP}", f"set maxclients {MAXCLIENTS}", f"end {self.end}", *clients, *ops, *sv]
        out = {f"{name}.txt": "\n".join([*body, *self.expects]) + "\n"}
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


def walk(c: Client, legs: list[tuple[int, float, int, int, int]], until: int) -> None:
    """moves along the legs (milliseconds, yaw, forward, side, up), again and again, for until milliseconds"""
    time = 0
    while time < until:
        for msec, yaw, fwd, side, up in legs:
            c.move(msec, yaw=yaw, fwd=fwd, side=side, up=up)
            time += msec


@scenario
def round_4() -> Scenario:
    """Four clients join a second apart and move for thirty seconds: through the doorway into the far room and back,
    along the near room, up and down while turning, and turning on the spot with a chat line. The game spawns, moves
    and removes entities in both rooms and slides the door; the doorway's area portal is open, then closed for five
    seconds, while each client is sent only the entities of its own room. Each leaves in turn at the end."""
    s = new(round_4, 36000)
    clients = [s.client(500 + 1000 * i, 32000 + 250 * i) for i in range(4)]
    walk(clients[0], [(2400, 0, 40, 0, 0), (2400, 180, 40, 0, 0)], 30000)
    walk(clients[1], [(1600, 90, 30, 0, 0), (400, 0, 0, 20, 0), (1600, 270, 30, 0, 0), (400, 180, 0, 20, 0)], 30000)
    for i in range(30000 // 1000):
        clients[2].move(500, yaw=i * 12, fwd=30, up=40)
        clients[2].move(500, yaw=i * 12 + 6, fwd=30, up=-40)
    clients[3].move(10000, yaw=0)
    clients[3].lines.append(f"cmd {quoted('say hello from the round')}")
    for i in range(20000 // 500):
        clients[3].move(500, yaw=i * 9, pitch=(i % 5) * 4 - 8)
    s.sv(0, "spawn", FIRST, BOX, 160, 64, 0)
    s.sv(0, "spawn", FIRST + 1, TWOBOX, 400, 200, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(40, "glide", FIRST, 0, 4, 0, 0, 10, 0, 30)
    s.sv(80, "spawn", FIRST + 2, BALL, 420, 64, 16)
    s.sv(100, "portal", 1, "closed")
    s.sv(120, "glide", DOOR, 0, 4, 0, 0, 0, 0, 10)
    s.sv(150, "portal", 1, "open")
    s.sv(160, "remove", FIRST + 1)
    s.sv(200, "set", FIRST, "frame", 2)
    s.sv(220, "glide", FIRST + 2, -4, 0, 0, 0, 0, 0, 25)
    s.sv(260, "spawn", FIRST + 1, CUBE, 128, 200, 8)
    s.sv(300, "remove", FIRST + 2)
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
    s.sv(0, "spawn", FIRST, BOX, 160, 64, 0)
    s.sv(0, "spawn", FIRST + 1, BALL, 400, 200, 8)
    s.op(4000, "gamemap gen_rooms2")
    s.op(9000, "map gen_rooms")
    for t in (3000, 8000, 13000):
        s.expect(1, "spawned", t)
        s.expect(2, "spawned", t)
    return s
