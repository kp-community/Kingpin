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
"""saveplay.py: saves, a level change and a load in the real engine (on Windows, with the null renderer as its
renderer) with the retail game library, played by a console script (in_script, a fixed frame time). tests/README.md,
"The save test".

A session is one run of the engine in a new folder, a script that starts or loads a game, plays it for a number of
frames, changes level (gamemap), saves (save) and quits. The save folders of one session are the next session's
(main/save). What a session shows is read from its console log (viewpos: where the player is) and from the null
renderer's digest, one line per frame, which hashes what the frame draws (the world, the entities, the lights, the
animations): the entities of the last frames of a session stand for the state of the level it ends in.

The checks (the retail map pair sr1 and sr2, a hub):
  repeat    every session plays twice and shows the same
  saves     a save, then a load in a new process, puts the player where it was and the level in the state it was in
            (in sr2 the save is made while the level's opening scene runs: the place is the scene's camera, which a
            load puts on the same path, a step further on)
  hub       a level left with gamemap and saved with the game (save in the next level) comes back the same after the
            game is loaded in a new process, as it does without the restart
  control   sv_noreload 1 (the server does not read a level's state back) shows a different level on the way back, so
            the checks above would notice a state that was not kept
  original  a save made by Kingpin 1.21 itself (kingpin.exe and its gamex86.dll, mksave121.py) loads and play continues
  loopback  the local game is played over KPNP (cl_kpnp 1, the default): for each connection of a session, the
            datagrams the server sent (its kpnp.closed event) and those the client received (its own) differ by no more
            than can still be in flight when the connection closes (IN_FLIGHT): nothing is lost on the loopback
The hash file holds what the sessions showed (positions and the level digests), blessed with --bless. Each session's
client.begin events (the server frame and level each ClientBegin came at, with the level's game_frame_offset) are
printed, and every session's lines are written to OUT/sessions.txt. With --p32 every session is played with cl_kpnp 0
(the local game over protocol 32) and the hash file is neither checked nor blessed, so that two runs' sessions.txt and
begin lines can be compared.
"""

import argparse
import hashlib
import math
import shutil
import sys
from pathlib import Path

import cldiff
import play
import twinstats

HASHES = "saves 1"
FRAMES = 50  # the frames at the end of a session that stand for the level's state
# units: how far the place after a load may be from the place after the save, in sr2, where the scene's camera moves
# (about 10 units in 40 frames: a load puts it one such step further on)
NEAR = 20
# set after play.ENGINE_SET: the script's keys are the only input (in_script), the game is single-player, and the
# server's debug events are logged (client.begin)
SAVE_SET = ("in_script 1", "deathmatch 0", "log_level info,server=debug")
# the datagrams of a connection the client may not have read when it closed: the server's three CLOSE copies (KP-RFC
# 0003 5.6), none of which it reads at the quit, where it closes in the same frame (every session's connection ends so)
IN_FLIGHT = 3
INTRO = 4100  # frames until the player can move in sr1 (the level opens with a scene)
WAIT = """alias w5 "wait;wait;wait;wait;wait"
alias w20 "w5;w5;w5;w5"
alias w100 "w20;w20;w20;w20;w20"
alias w1000 "w100;w100;w100;w100;w100;w100;w100;w100;w100;w100"
"""


def wait(frames: int) -> str:
    """script lines that wait frames (a multiple of 20) frames: each wait ends the frame's commands"""
    out = []
    for size, name in ((1000, "w1000"), (100, "w100"), (20, "w20")):
        out += [name] * (frames // size)
        frames %= size
    if frames:
        msg = "waits come in twenties"
        raise ValueError(msg)
    return "\n".join(out) + "\n"


def hold(keys: str, frames: int) -> str:
    """a key held for frames frames"""
    return f"+{keys}\n{wait(frames)}-{keys}\n"


def say(name: str) -> str:
    """a marker in the console log with the player's place after it"""
    return f"echo @{name}\nviewpos\n"


def script(*steps: str) -> str:
    return WAIT + "".join(steps) + "quit\n"


def sr1_save(name: str) -> tuple[str, ...]:
    """a new game on sr1: walk, stand still and save as name (mksave121.py plays it in Kingpin 1.21 too)"""
    return (
        "map sr1\n",
        wait(INTRO),
        say("start"),
        hold("forward", 100),
        hold("moveleft", 100),
        wait(200),
        say("settle1"),
        wait(20),
        say("save1"),
        f"save {name}\n",
        wait(20),
    )


def session_new(*, noreload: bool = False) -> tuple[str, str]:
    """a new game on sr1: play, save, to sr2 (it opens with a scene), save there with the hub (sr1's state is in it),
    back to sr1"""
    text = script(
        *sr1_save("s1"),
        "gamemap sr2\n",
        wait(500),
        say("sr2"),
        "save s2\n",
        wait(40),
        say("sr2b"),
        "gamemap sr1\n",
        wait(300),
        say("return"),
    )
    return ("new_noreload" if noreload else "new"), text


def session_load_hub(*, noreload: bool = False) -> tuple[str, str]:
    """a new process loads the save made in sr2 and goes back to sr1"""
    text = script("load s2\n", wait(40), say("loaded"), "gamemap sr1\n", wait(300), say("return"))
    return ("load_hub_noreload" if noreload else "load_hub"), text


def session_load_level() -> tuple[str, str]:
    """a new process loads the save made in sr1 and plays on"""
    text = script("load s1\n", wait(300), say("loaded"), hold("forward", 100), say("played"))
    return "load_level", text


def session_load_original(name: str) -> tuple[str, str]:
    """a new process loads a save made by Kingpin 1.21 and plays on"""
    text = script(f"load {name}\n", wait(300), say("loaded"), hold("forward", 100), say("played"))
    return "load_original", text


def run_session(a: argparse.Namespace, text: str, out: Path, *, saves: Path | None, extra: tuple[str, ...]) -> int:
    """one session in the engine (play.run_engine): the console log, the structured log, the digest and the save
    folders in out; saves is the folder whose save folders the session starts with. With --p32 the local game is played
    over protocol 32"""
    files = ((saves, "main/save"),) if saves is not None else ()
    p32 = ("cl_kpnp 0",) if a.p32 else ()
    return play.run_engine(a, text, out, files=files, settings=(*SAVE_SET, *p32, *extra), keep=("save",))


def distance(a: str, b: str) -> float:
    """between the places of two viewpos lines"""
    pa, pb = (tuple(int(v) for v in s.split(")")[0].strip("(").split()) for s in (a, b))
    return math.dist(pa, pb)


def read_log(path: Path) -> tuple[dict[str, str], list[str]]:
    """the places the script said (marker: viewpos line), and the console lines that mean a failure"""
    places: dict[str, str] = {}
    problems = []
    marker = ""
    for line in path.read_text(errors="replace").splitlines():
        if line.startswith("@"):
            marker = line[1:].strip()
        elif marker and line.startswith("("):
            places[marker] = line.strip()
            marker = ""
        elif line.startswith("joystick not found"):
            continue  # Kingpin 1.21 says so at start-up on a machine with no joystick
        elif any(w in line for w in ("rror", "Failed", "Can't", "No such", "Bad save", "not found")):
            problems.append(line.strip())
    return places, problems


def read_tail(path: Path) -> str:
    """the last FRAMES frames of a digest, hashed: the entities only, as refdef carries the time, which a new process
    starts again. Every session ends in a level it entered the same number of frames before"""
    c = [sections["ents"] for _, sections in play.read_digest(path).frames]
    return f"frames={len(c)} last{FRAMES}={hashlib.sha256(chr(10).join(c[-FRAMES:]).encode()).hexdigest()[:16]}"


def read_events(out: Path) -> list[twinstats.Event]:
    """the events of the structured log a session left in out: each one's name and its keys"""
    events = []
    for line in twinstats.log_lines(out) or []:
        keys = dict(w.split("=", 1) for w in cldiff.split_quoted(line) if "=" in w)
        if "ev" in keys:
            events.append((keys.pop("ev"), keys))
    return events


def in_flight(events: list[twinstats.Event]) -> tuple[dict[str, int], list[str]]:
    """each KPNP connection's datagrams the server sent less those the client received (the two sides' kpnp.closed
    events of one conn), and the connections only one side logged"""
    sent = {k["conn"]: int(k["datagrams_sent"]) for ev, k in events if ev == "kpnp.closed" and "client" in k}
    got = {k["conn"]: int(k["datagrams_received"]) for ev, k in events if ev == "kpnp.closed" and "server" in k}
    return {c: sent[c] - got[c] for c in sorted(set(sent) & set(got))}, sorted(set(sent) ^ set(got))


def loss_problems(events: list[twinstats.Event]) -> list[str]:
    """the connections whose datagrams sent and received differ by more than IN_FLIGHT, or only one side logged"""
    unsent, one_sided = in_flight(events)
    problems = [f"connection {c}: only one side logged its close" for c in one_sided]
    return problems + [
        f"connection {c}: {n} datagrams the client did not receive"
        for c, n in unsent.items()
        if not 0 <= n <= IN_FLIGHT
    ]


def begin_lines(events: list[twinstats.Event]) -> list[str]:
    """each ClientBegin of the session: its level, server frame and protocol, and the level's game_frame_offset"""
    offsets = {k.get("lev"): k.get("game_frame_offset", "-") for ev, k in events if ev == "move.level"}
    return [
        f"lev={k.get('lev')} server_frame={k.get('server_frame')} protocol={k.get('protocol')} "
        f"game_frame_offset={offsets.get(k.get('lev'), '-')}"
        for ev, k in events
        if ev == "client.begin"
    ]


class Result:
    """what one session showed"""

    def __init__(self, name: str, out: Path, code: int) -> None:
        self.name, self.out, self.code = name, out, code
        self.places, self.problems = read_log(out / "console.log") if (out / "console.log").is_file() else ({}, [])
        self.tail = read_tail(out / "digest.txt") if (out / "digest.txt").is_file() else ""
        events = read_events(out)
        self.problems += loss_problems(events)
        self.begins = begin_lines(events)
        self.connections = sum(1 for ev, k in events if ev == "kpnp.closed" and "client" in k)
        self.unread = list(in_flight(events)[0].values())  # each connection's datagrams sent and not received

    def lines(self) -> list[str]:
        return [f"{self.name} place {k}={v}" for k, v in self.places.items()] + [f"{self.name} tail {self.tail}"]

    def level(self) -> str:
        """what the level looked like at the end (the tail's hash)"""
        return self.tail.split()[1]


def twice(
    a: argparse.Namespace, session: tuple[str, str], out: Path, saves: Path | None = None, extra: tuple[str, ...] = ()
) -> Result | None:
    """the session played twice: the first play's result when both show the same, else None and the reason printed"""
    name, text = session
    results = []
    for n in (1, 2):
        play_out = out / name / f"play{n}"
        code = run_session(a, text, play_out, saves=saves, extra=extra)
        r = Result(name, play_out, code)
        if code or r.problems or not r.tail:
            print(f"{name}: FAIL: play {n} ended with {code}: {r.problems[:3]} (see {play_out})")
            return None
        results.append(r)
    if results[0].lines() != results[1].lines():
        diff = [x for x, y in zip(results[0].lines(), results[1].lines(), strict=False) if x != y]
        print(f"{name}: FAIL: the two plays show different things: {diff[:2]}")
        return None
    if results[0].begins != results[1].begins:
        print(f"{name}: FAIL: the sign-on took different frames: {results[0].begins} and {results[1].begins}")
        return None
    r = results[0]
    unread = ",".join(map(str, r.unread)) or "-"
    begins = "; ".join(r.begins) or "-"
    print(f"{name}: {r.connections} KPNP connections (sent less received: {unread}); ClientBegin: {begins}")
    return r


def play_all(a: argparse.Namespace, out: Path) -> dict[str, Result] | None:
    """every session, each played twice: the results by name, or None when one failed"""
    noreload = ("sv_noreload 1",)
    new = twice(a, session_new(), out)
    if new is None:
        return None
    saves = out / "new" / "play1" / "save"
    sessions = {
        "new": new,
        "load_hub": twice(a, session_load_hub(), out, saves),
        "load_level": twice(a, session_load_level(), out, saves),
        "new_noreload": twice(a, session_new(noreload=True), out, None, noreload),
        "load_hub_noreload": twice(a, session_load_hub(noreload=True), out, saves, noreload),
    }
    if a.original:
        sessions["load_original"] = twice(a, session_load_original(a.original_name), out, Path(a.original) / "save")
    if None in sessions.values():
        return None
    return sessions  # type: ignore[return-value]


def verify_original(result: Result, original: str) -> list[str]:
    """why the save made by Kingpin 1.21 does not load here with the player where it was and the game going on"""
    saved = Path(original, "place.txt").read_text().strip()
    places = result.places
    failures = []
    if places["loaded"] != saved:
        failures.append(f"load of the 1.21 save: the player is at {places['loaded']}, it was at {saved}")
    if places["played"] == places["loaded"]:
        failures.append("load of the 1.21 save: the player does not move after the load")
    return failures


def verify(s: dict[str, Result], original: str) -> list[str]:
    """why the sessions do not show a game that saves, changes level and loads: the failures"""
    new, hub, level = s["new"], s["load_hub"], s["load_level"]
    failures = []
    # the save made in sr1 puts the player where it was (it had stopped), and the game goes on from there
    if new.places["settle1"] != new.places["save1"]:
        failures.append(
            f"the player was still moving before the save: {new.places['settle1']}, then {new.places['save1']}"
        )
    if level.places["loaded"] != new.places["save1"]:
        failures.append(f"load of s1: the player is at {level.places['loaded']}, it was at {new.places['save1']}")
    if level.places["played"] == level.places["loaded"]:
        failures.append("load of s1: the player does not move after the load")
    # the save made in sr2, during the level's opening scene, puts the scene's camera near where it was
    near = distance(hub.places["loaded"], new.places["sr2b"])
    if near > NEAR:
        failures.append(f"load of s2: the player is at {hub.places['loaded']}, {near:.0f} from {new.places['sr2b']}")
    # the way back to sr1 puts the player in the same place with and without the restart
    if hub.places["return"] != new.places["return"]:
        failures.append(
            f"back in sr1 after a load: the player is at {hub.places['return']}, not {new.places['return']}"
        )
    # sv_noreload 1 (the server does not read a level's state back) makes sr1 on the way back another level, with and
    # without a restart: so the level the save holds is the one the game goes back to
    if s["new_noreload"].level() == new.level():
        failures.append(
            "sv_noreload 1 shows the same sr1 on the way back: the check cannot tell a kept state from a lost one"
        )
    if s["load_hub_noreload"].level() == hub.level():
        failures.append("after a load, sv_noreload 1 shows the same sr1 on the way back: the saved state was not used")
    if original:
        failures += verify_original(s["load_original"], original)
    return failures


def check(a: argparse.Namespace) -> int:
    if not (Path(a.game) / "main" / "Pak0.pak").is_file():
        print("no retail game folder: skipped")
        return play.ALL_SKIPPED
    if a.p32 and a.bless:
        print("--p32 plays are not blessed: the hash file holds the default plays")
        return 2
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    sessions = play_all(a, out)
    if sessions is None:
        return 1
    lines = [line for r in sessions.values() for line in r.lines()]
    (out / "sessions.txt").write_text(chr(10).join([HASHES, *lines]) + chr(10))
    failures = verify(sessions, a.original)
    for f in failures:
        print(f"FAIL: {f}")
    if a.p32:
        print(f"--p32: the sessions are in {out / 'sessions.txt'}, not checked against the hash file")
        return 1 if failures else 0
    return 1 if failures or bless_or_compare(a, list(sessions.values())) else 0


def bless_or_compare(a: argparse.Namespace, results: list[Result]) -> int:
    """the hash file: the lines of the sessions this run played are written with --bless (the others are kept), else
    each must be the file's (a session this run did not play, the 1.21 save's, is not held to it)"""
    path = Path(a.hashes) / "saves.txt"
    held = path.read_text().splitlines()[1:] if path.is_file() else []
    names = {r.name for r in results}
    now = [line for r in results for line in r.lines()]
    if a.bless:
        kept = [line for line in held if line.split()[0] not in names]
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(chr(10).join([HASHES, *kept, *now]) + chr(10))
        print(f"blessed {path}")
        return 0
    if not held:
        print(f"FAIL: no hash file {path} (bless it with --bless)")
        return 1
    have = [line for line in held if line.split()[0] in names]
    wrong = [f"{h!r} in the hash file, {x!r} now" for h, x in zip(have, now, strict=False) if h != x]
    if wrong or len(have) != len(now):
        print(
            f"FAIL: the sessions show something other than {path}: {wrong[:3]} ({len(have)} lines held, {len(now)} now)"
        )
        return 1
    print(f"ok: {len(results)} sessions, each played twice, {len(now)} lines as in {path.name}")
    return 0


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--kingpin", required=True, help="the engine")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--sdl", required=True, help="the SDL3 library the engine loads")
    p.add_argument("--game", required=True, help="the retail game folder")
    p.add_argument("--out", required=True)
    p.add_argument("--hashes", required=True, help="the folder of saves.txt")
    p.add_argument("--bless", action="store_true")
    p.add_argument("--original", default="", help="a folder with a save folder made by Kingpin 1.21 (mksave121.py)")
    p.add_argument("--original-name", default="orig1")
    p.add_argument("--p32", action="store_true", help="play every session with cl_kpnp 0; the hash file is not used")
    return check(p.parse_args())


if __name__ == "__main__":
    sys.exit(main())
