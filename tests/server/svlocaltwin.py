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
"""svlocaltwin.py: the local twin of the server scenario host: the same scripted KPNP play on a server with sv_kpnp 1,
its one client once local (its datagrams come from the loopback) and once remote (an address of another machine), and
the two server logs compared.

Each script is built in memory with svscenes.py's helpers and played twice, once per kind. The client states a rate
so high that pacing never binds (the library paces a remote client to its stated rate and does not pace a local one, a
difference the scripts must not meet).

  walk    the client walks out and back for five seconds in a room with moving entities and some sounds
  fight   the client walks while the game, a shot every half second, makes at its position a temporary entity, a sound
          and a projectile that glides for a second, among moving entities
  level   the client walks while the operator changes the map (gamemap), and walks on in the new level
  module  the client offers the movement-module extensions, the server runs the test movement module (sv_movement)
          and the client walks on its level

The scripted client asks for a challenge whether it is local or not and connects one millisecond after it comes, so
both clients join at the same time and their connect requests reach the same server frame. The two server logs
(svrec.txt) are compared with host/cldiff.py, challenges and spawn counts as symbols (its --normalise) and two more
(symbolised), under the rules of localtwin.rules: the client's address and the exceptions the door makes for the local
client (the design's section 7), each with its reason. Any other difference fails the test and its lines are printed;
so does a play that failed or whose client never entered its level, and a rule that matched nothing in any script.

The test is registered only in a build with libkpnp. Exit 0 when every script's two logs agree, 1 when they do not,
and 77 when there is no kphost, or the build has no libkpnp."""

import argparse
import hashlib
import re
import sys
from pathlib import Path

import svplay
import svscenes

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))
import cldiff

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile

SKIPPED = 77  # CTest's SKIP_RETURN_CODE
RULES = Path(__file__).with_name("localtwin.rules")
JOIN = 500  # the client's join time (ms)
RATE = 4_000_000_000  # the rate the client states, bytes a second: the library does not pace a remote client below it
OPTIONS = ("kpnp", f"rate={RATE}")  # a KPNP client whose rate nothing the script sends comes near
WALK_MSEC = 5000  # how long the client walks
LEGS: list[tuple[int, float, int, int, int]] = [(1000, 0, 30, 0, 0), (1000, 180, 30, 0, 0)]  # a walk out and back
MOVERS, SOUNDS = 12, 6  # the game's moving entities, and its sounds in a walk
SHOT_FRAMES = 5  # the fight's shots, in server frames (100 ms)
PROJECTILE_LIFE = 10  # server frames
LEVEL_AT = 3000  # when the operator changes the level (ms)
NEXT_MAP = "gen_rooms2"
CID = re.compile(r"\bcid=([0-9a-f]{8})\b")  # the connection identifier in the server's answer
DATAGRAM = re.compile(r"^(kin|kout) (\d+) len=(\d+) sha=\w+ hex=([0-9a-f]*)$")  # a KPNP datagram of the log
ACK_FLAG, ACK_DELAY = 1, 13  # the header's flag for its acknowledgement fields, and the byte of the delay (5.1)
CACHE_KEY = re.compile(r"^KP_KPNP_DIR:\w+=(.*)$", re.MULTILINE)


def entities(s: svscenes.Scenario, until: int) -> None:
    """the game's moving entities: MOVERS spawned in the near room, which glide to and fro for the whole play"""
    first = s.first
    for i in range(MOVERS):
        model = (svscenes.BOX, svscenes.BALL, svscenes.CUBE)[i % 3]
        s.sv(0, "spawn", first + i, model, 24 + 20 * i, 40 + 7 * i, 8 * (i % 4))
        s.sv(20, "glide", first + i, (-1, 1)[i % 2] * (1 + i % 3), 0, 0, 0, i % 5, 0, until // 100)


def walk_script(*, local: bool) -> svscenes.Scenario:
    """moving entities and sounds, from entities and at positions, while the client walks"""
    s = svscenes.Scenario(" ".join((walk_script.__doc__ or "").split()), WALK_MSEC + 2500)
    s.set("sv_kpnp", "1")
    svscenes.walk(client(s, WALK_MSEC + 1500, local=local), LEGS, WALK_MSEC)
    entities(s, WALK_MSEC)
    for i in range(SOUNDS):
        at = 30 + 7 * i
        if i % 2:
            s.sv(at, "sound", s.first + i, 1, "gen/beep.wav", 1, 1, 0)
        else:
            s.sv(at, "psound", 60 + 30 * i, 80, 24, 0, "gen/beep.wav", 1, 1)
    s.expect(1, "spawned", WALK_MSEC)
    return s


def fight_script(*, local: bool) -> svscenes.Scenario:
    """a temporary entity, a sound and a projectile at the client's position every half second"""
    s = svscenes.Scenario(" ".join((fight_script.__doc__ or "").split()), WALK_MSEC + 2500)
    s.set("sv_kpnp", "1")
    svscenes.walk(client(s, WALK_MSEC + 1500, local=local), LEGS, WALK_MSEC)
    entities(s, WALK_MSEC)
    pool = s.first + MOVERS
    for number, at in enumerate(range(30, WALK_MSEC // 100 + 10, SHOT_FRAMES)):
        where = (128 + 6 * (number % 7), 128 - 5 * (number % 5), 32)
        shot = pool + number % 4
        s.sv(at, "tent", "all", *where)
        s.sv(at, "psound", *where, 0, "gen/beep.wav", 1, 1)
        s.sv(at, "spawn", shot, svscenes.BALL, *where)
        s.sv(at + 1, "glide", shot, 12 * (-1, 1)[number % 2], 12, 0, 0, 0, 0, PROJECTILE_LIFE)
        s.sv(at + PROJECTILE_LIFE, "remove", shot)
    s.expect_kpnp(1, "event sound entity=0 index=1")
    s.expect_kpnp(1, "legacy")  # (the temporary entities)
    s.expect(1, "spawned", WALK_MSEC)
    return s


def level_script(*, local: bool) -> svscenes.Scenario:
    """the client plays on after the operator's gamemap"""
    s = svscenes.Scenario(" ".join((level_script.__doc__ or "").split()), WALK_MSEC + 2500)
    s.set("sv_kpnp", "1")
    svscenes.walk(client(s, WALK_MSEC + 1500, local=local), LEGS, WALK_MSEC)
    entities(s, LEVEL_AT)
    s.op(LEVEL_AT, f"gamemap {NEXT_MAP}")
    s.expect_kpnp_order(
        1,
        f"level serial=1 map={svscenes.MAP} open=1",
        "entered serial=1",
        f"level serial=2 map={NEXT_MAP} open=1",
        "entered serial=2",
    )
    s.expect(1, "spawned", LEVEL_AT - 500)
    s.expect(1, "spawned", WALK_MSEC)
    return s


def module_script(*, local: bool) -> svscenes.Scenario:
    """the client offers the movement-module extensions and walks on the server's module"""
    s = svscenes.Scenario(" ".join((module_script.__doc__ or "").split()), WALK_MSEC + 2500)
    module = modfile.module_bytes()
    sha = hashlib.sha256(module).hexdigest()
    s.set("sv_kpnp", "1")
    s.set("sv_movement", svscenes.MOVE_PATH)
    s.content = {svscenes.MOVE_PATH: module}
    svscenes.walk(client(s, WALK_MSEC + 1500, "movecode", "files", "fetch=kpmove/", local=local), LEGS, WALK_MSEC)
    s.expect_kpnp_order(1, "level serial=1", f"movement name=kp.movecode id={sha}", "entered serial=1")
    s.expect(1, "spawned", WALK_MSEC)
    return s


def client(s: svscenes.Scenario, leave: int, *options: str, local: bool) -> svscenes.Client:
    """the script's one KPNP client: local, or at an address of another machine"""
    return s.client(JOIN, leave, options=(*OPTIONS, *options), local=local)


SCRIPTS = {"walk": walk_script, "fight": fight_script, "level": level_script, "module": module_script}


def play(kind: str, side: str, a: argparse.Namespace) -> Path | None:
    """one play of a script with its client local or remote: its folder, or None when the play failed or its
    expectations (the client in the level, what the script made) were not met"""
    name = f"localtwin_{kind}_{side}"
    s = SCRIPTS[kind](local=side == "local")
    svscenes.SCENARIOS[name] = lambda: s  # (so that the play writes the script's files, as for a registered one)
    folder = Path(a.out) / name
    folder.mkdir(parents=True, exist_ok=True)
    for file, text in s.files(name).items():
        (folder / file).write_text(text, newline="\n")
    code, _ = svplay.play_scenario(a.kphost, a.game, folder / f"{name}.txt", "every", folder)
    failed = [f"the play ended with {code} (see {folder / 'console.log'})"] if code else []
    if not code:
        failed = svplay.expectations(folder / f"{name}.txt", folder / "svrec.txt")
    for why in failed:
        print(f"svlocaltwin: {name}: {why}")
    return None if failed else folder


def symbolised(log: cldiff.Log) -> cldiff.Log:
    """the log with two things of a KPNP connection's datagrams as symbols: the connection's identifier (a random
    value the library picks for each connection: in the server's answer and in the first five bytes of every datagram),
    and the acknowledgement delay of the header (byte 13 of a datagram that has the acknowledgement fields), the
    milliseconds the sender held back what it acknowledges. The library paces a remote connection to the rate its peer
    states and a local one not at all (KP-RFC 0003 4.8): the last datagram of the connection's first burst leaves a
    millisecond later for the remote client, so the acknowledgement delays that follow are a millisecond longer. The
    bytes of every other field, and every datagram's length, are compared."""
    wire = [x for g in log.groups for x in g.wire]
    cid = next((m[1] for x in wire if (m := CID.search(x))), "")

    def line(text: str) -> str:
        text = text.replace(f"cid={cid}", "cid=<cid>") if cid else text
        m = DATAGRAM.match(text)
        if not m or not cid:
            return text
        data = bytearray(bytes.fromhex(m[4]))
        data[1:5] = bytes(4)
        if data[0] & ACK_FLAG and len(data) > ACK_DELAY:
            data[ACK_DELAY] = 0
        return f"{m[1]} {m[2]} len={m[3]} sha={hashlib.sha256(data).hexdigest()[:16]} hex={data.hex()}"

    groups = [
        cldiff.Group(
            g.frame, [line(x) for x in g.state], [line(x) for x in g.events], g.ticks, [line(x) for x in g.wire], g.game
        )
        for g in log.groups
    ]
    return cldiff.Log(log.kind, log.host, log.version, groups)


def compare(kind: str, plays: list[Path], rules: list[cldiff.Rule], *, verbose: bool) -> bool:
    """the two logs of a script, the local play's first, under the rules: whether they agree, with the differences
    printed when not (and with those a rule allows too when verbose)"""
    logs = [symbolised(cldiff.normalised(cldiff.read_log(p / "svrec.txt"))) for p in plays]
    lines: list[str] = []
    verdict = cldiff.report(logs[0], logs[1], rules, 20, lines)
    ok = verdict in ("SAME", "TINY", "EXPECTED")
    print(f"svlocaltwin: {kind}: {verdict}")
    if not ok or verbose:
        print("\n".join(f"  {x}" for x in lines))
    return ok


def has_libkpnp(kphost: Path) -> bool:
    """false when a CMake cache above kphost says the build has no libkpnp; true when it says so or there is none"""
    for folder in kphost.resolve().parents:
        cache = folder / "CMakeCache.txt"
        if cache.is_file():
            m = CACHE_KEY.search(cache.read_text(errors="replace"))
            return bool(m and m[1].strip())
    return True


def main() -> int:
    """plays every script local and remote and compares each pair"""
    p = argparse.ArgumentParser(description=(__doc__ or "").split("\n\n")[0])
    p.add_argument("--kphost", required=True, help="the test host")
    p.add_argument("--game", required=True, help="the generated game folder (with main/)")
    p.add_argument("--out", required=True, help="the folder for the plays")
    p.add_argument("--only", choices=sorted(SCRIPTS), help="one script")
    p.add_argument("-v", action="store_true", help="print the differences that a rule allows too")
    a = p.parse_args()
    if not Path(a.kphost).is_file() or not has_libkpnp(Path(a.kphost)):
        print("svlocaltwin: no kphost, or a build without libkpnp")
        return SKIPPED
    rules = cldiff.read_rules(RULES)
    ok = True
    for kind in [a.only] if a.only else list(SCRIPTS):
        plays = [play(kind, side, a) for side in ("local", "remote")]
        folders = [x for x in plays if x]
        ok = len(folders) == len(plays) and compare(kind, folders, rules, verbose=a.v) and ok
    for rule in rules:
        if not rule.used and not a.only:
            print(f"svlocaltwin: stale rule (line {rule.line}): {rule.kind} {rule.key}")
            ok = False
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
