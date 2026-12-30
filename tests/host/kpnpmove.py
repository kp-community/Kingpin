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
"""kpnpmove.py: a server's movement module fetched over KPNP and run by the client (tests/README.md, "The movement
module tests").

  kpnpmove.py --kingpin EXE --renderer LIB --game-library LIB --game DIR --out DIR

The engine program as a dedicated server with the stub game library on the generated content (DIR, every program's
cddir), sv_kpnp 1 and sv_movement naming a module in its game folder: the test module with one of Pmove's
constants changed (modfile.variant), so that a client that predicts with Pmove misses where one that predicts with the
module does not. Then the engine program as a client with the null renderer, each run in new folders of its own (but
"again"), on 127.0.0.1. The stub game's players are spectators: the walk is a flight back and forth, in which the
changed constant shows; prediction misses are counted from the walk's start (cl_showmiss 1 then), so the player's
placement is not one. A client walks, records or leaves when its log shows it entered the game (kpnpdl's Engine.then);
a client kept out is stopped once its connection is closed or refused. The move.module events are read from each
program's structured log (last-run.log).

The runs, in order (every one is run, and every failure reported):
  server     the server loads the module: its event with the module's SHA-256, and its console line
  fetch      a KPNP client offers the movement modules' extension (its kpnp.open names it), fetches the module into
             kpmove/<hex>.wasm in the game folder it writes to (the server's bytes, no partial file left), selects it
             for prediction (its move.module event, with the module's SHA-256) and walks without a prediction miss;
             the stub game's nudge (16 units up at once) then shows one, so misses are counted
  again      a second connection from the same folders holds the file (nothing fetched, the file unchanged) and
             selects it again
  off        a client with cl_movecode 0 does not offer the extension and fetches nothing; the server closes it at its
             HELLO (reason 3, extension) with the sentence that says what to use, and it never enters
  installed  the module's bytes in the client's installed game folder, not the one it writes to: not held (the store is
             the game folder in play alone), so the client fetches the module and selects it
  other      a file of other bytes under the module's store path: the client neither fetches the module nor writes over
             that file, refuses it (its SHA-256 is not the level's) and closes (reason 5, file), naming the module; it
             never enters
  oversize   a file under the store path one byte longer than a module may be: the same, refused for its length
  p32        a protocol 32 client is refused with the same sentence as the off run's, never enters and stores nothing
With --demo (host.kpnp_movecode_demo), instead:
  record     a client with movement modules on fetches the module, selects it, records its walk (demos/kpnpmove.kpnp)
  play       another client, in folders that do not hold the module, plays the recording to its end: a demo never
             refuses for its movement (no close, no line that it cannot run the module) and fetches nothing. The demo
             players of libkpnp 0.3.0 and earlier end play of a recording whose server activated an extension they do
             not implement (kp-network-protocol issue #1): that end, after a record run that passed, and only that end,
             skips (77)
Linux only, as kpnpdl.py's generated runs (the engine programs with SDL's dummy drivers, a base folder linked under
/tmp); skipped (77) elsewhere, and when the engine has no KPNP. The logs of every program go to --out."""

import argparse
import hashlib
import shutil
import sys
import tempfile
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from kpnpdl import CLIENT, KPNP, LEVEL_WAIT, LINUX, WAIT, Engine, entered, fields, number, partial, writes
from play import free_port

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile

SKIP = 77  # ctest's skip code
MAP = "gen_rooms"  # a map of the generated content that protocol 32 clients can play
MODULE_PATH = "movecode/move.wasm"  # the server's module in its game folder, and its sv_movement
EVENT = "move.module"  # a side's record of the module it loaded or refused
MISS = "prediction miss on "  # cl_showmiss's line
WALK_MARK = "kpnpmove: the walk begins"  # echoed as the walk begins, after the client entered the level
NUDGE_MARK = "kpnpmove: the nudge"  # echoed after the walk, before the stub game moves the player unforeseen
ENTERED = " entered the game"  # the stub game's print when a player begins
NO_PREDICTION = "No movement prediction for this level: "
DEMO = "kpnpmove"  # the recording's name: demos/kpnpmove.kpnp
DEMO_EXT = "The demo uses an extension this client lacks."  # the line of the demo player's refusal of an extension
REFUSED = "This level needs movement-module support: use a Community Kingpin client over KPNP with cl_movecode 1."
CANNOT_RUN = "this client cannot run the level's movement module "  # the client's close, before the module's path
# one flight there and back, about 2 seconds: 40 waits forward, 30 at rest, 40 back, 30 at rest (kpnpdl's WAITS aliases)
WALK = "+forward\nw20\nw20\n-forward\nw20\nw5\nw5\n+back\nw20\nw20\n-back\nw20\nw5\nw5\n"
WALK_FRAMES = 70  # the frames the walk takes at the least: half its waits (a frame can run more than one)
NUDGE = f"echo {NUDGE_MARK}\ncmd nudge\nw20\nw20\nw20\n"  # the stub game's nudge: 16 units up, under the teleport bound
# the walk's first commands, 100 waits after the client entered the game: misses are shown from here on, so the
# player's placement does not count as one
WALK_START = f"w100\necho {WALK_MARK}\nset cl_showmiss 1\n"
LEAVE = "disconnect\nw20\nquit\n"  # a client's last commands: it leaves the server and quits


@dataclass
class Run:
    """the programs of the test, and what failed"""

    a: argparse.Namespace
    base: Path
    module: bytes  # the server's module
    fails: list[str] = field(default_factory=list)
    engines: list[Engine] = field(default_factory=list)
    port: int = field(default_factory=free_port)  # the server's

    def check(self, run: str, ok: bool, what: str) -> bool:  # noqa: FBT001
        if not ok:
            self.fails.append(f"{run}: {what}")
            print(f"FAIL {run}: {what}", flush=True)
        return ok

    def start(self, name: str, root: Path, settings: tuple[str, ...], script: str) -> Engine:
        e = Engine(name, self.a, root, settings=settings, script=script, scene=[])
        self.engines.append(e)
        return e

    def stop(self, *engines: Engine) -> None:
        for e in engines:
            e.stop()
            if e in self.engines:
                self.engines.remove(e)

    def store(self, root: Path) -> Path:
        """where a client in root stores the server's module"""
        rel: str = modfile.store_path(self.module)
        return writes(root) / "main" / rel


def connect(r: Run) -> str:
    """a client's script: it connects, then waits for the test's next commands (kpnpdl's Engine.then)"""
    return f"connect 127.0.0.1:{r.port}\nkpstep\n"


def mark_line(lines: list[str], mark: str) -> int | None:
    """the line of the log where a mark was echoed (the echo, not the command)"""
    return next((i for i, x in enumerate(lines) if mark in x and "echo" not in x), None)


def walk_start(lines: list[str]) -> int | None:
    return mark_line(lines, WALK_MARK)


def misses(c: Engine) -> tuple[list[str], list[str]] | None:
    """the prediction misses the client showed during its walk, and after its nudge; None when it did not walk (its
    marks are missing, or fewer frames apart than the walk takes)"""
    lines = c.log().splitlines()
    start, nudge = walk_start(lines), mark_line(lines, NUDGE_MARK)
    if start is None or nudge is None:
        return None
    if int(fields(lines[nudge]).get("f", "0")) - int(fields(lines[start]).get("f", "0")) < WALK_FRAMES:
        return None
    return [x for x in lines[start:nudge] if MISS in x], [x for x in lines[nudge:] if MISS in x]


def module_events(e: Engine, side: str) -> list[dict[str, str]]:
    return [f for f in (fields(x) for x in e.events(EVENT)) if f.get("side") == side]


def offered(c: Engine) -> bool:
    """the client's kpnp.open names the extension among those active on the connection"""
    return any(modfile.extension() in fields(x).get("ext", "").split(",") for x in c.events("kpnp.open"))


def files_line(c: Engine) -> str:
    lines = c.events("kpnp.files")
    return lines[-1] if lines else ""


def play(r: Run, name: str, root: Path, settings: tuple[str, ...], commands: str) -> Engine:
    """a client in root that connects and, once it has entered the game and has the level's snapshots, runs commands
    (they end with LEAVE)"""
    c = r.start(name, root, (*settings, "s_initsound 0"), connect(r))
    in_level = c.wait_for(lambda: ENTERED in c.log() and entered(c), WAIT)
    if r.check(name, in_level, "the client did not enter the game in time"):
        c.then(commands)
        r.check(name, c.wait_for(lambda: c.proc.poll() is not None, WAIT), "the client did not quit in time")
    r.stop(c)
    closed = [fields(x) for x in c.events("kpnp.closed")]
    r.check(name, all(x.get("by_peer") != "1" for x in closed), f"the server closed the connection: {closed}")
    return c


def kept_out(r: Run, name: str, root: Path, settings: tuple[str, ...]) -> Engine:
    """a client in root that connects and is stopped once its connection is closed or refused; it must never have
    entered the game"""
    c = r.start(name, root, (*settings, "s_initsound 0"), connect(r))
    ended = c.wait_for(lambda: bool(c.events("kpnp.closed")) or REFUSED in c.log(), WAIT)
    r.check(name, ended, "the client's connection was not closed or refused in time")
    r.stop(c)
    r.check(name, ENTERED not in c.log(), "the client entered the game")
    return c


def closed(r: Run, run: str, c: Engine, reason: str, *, by_peer: bool) -> None:
    """the connection's kpnp.closed event: closed for reason (by name), by the server (by_peer) or by the client"""
    ends = [fields(x) for x in c.events("kpnp.closed")]
    ok = any(x.get("reason") == reason and x.get("by_peer") == ("1" if by_peer else "0") for x in ends)
    r.check(run, ok, f"the connection was not closed for {reason} by the {'server' if by_peer else 'client'}: {ends}")


def selected(r: Run, run: str, c: Engine, sha: str) -> None:
    """the client selected the module of that SHA-256 for prediction, once, and predicts (a client that does not
    predict shows no miss either, and says why)"""
    loaded = [x for x in module_events(c, "client") if x.get("result") == "loaded"]
    ok = len(loaded) == 1 and loaded[0].get("sha256") == sha and loaded[0].get("source") == modfile.store_path(r.module)
    r.check(run, ok, f"the client's {EVENT} events are not one load of the module: {module_events(c, 'client')}")
    r.check(run, NO_PREDICTION not in c.log(), f"the client says {NO_PREDICTION!r}")


def refused(r: Run, run: str, c: Engine, reason: str, event: dict[str, str]) -> None:
    """the client refused the file under the store path for reason, with those fields in its event, and said it does
    not predict"""
    events = module_events(c, "client")
    ok = len(events) == 1 and events[0].get("result") == "refused" and reason in events[0].get("reason", "")
    ok = ok and all(events[0].get(k) == v for k, v in event.items())
    r.check(run, ok, f"the client's {EVENT} events are not one refusal for {reason!r}: {events}")
    line = f"{NO_PREDICTION}the module {modfile.store_path(r.module)} was refused: "
    r.check(run, any(line in x and reason in x for x in c.log().splitlines()), f"no line {line!r} with {reason!r}")


def run_server(r: Run, server: Engine, sha: str) -> None:
    run = "server"
    events = module_events(server, "server")
    ok = len(events) == 1 and events[0].get("result") == "loaded" and events[0].get("sha256") == sha
    r.check(run, ok, f"the server's {EVENT} events are not one load of the module: {events}")
    line = f"Movement module {MODULE_PATH} loaded ("
    r.check(run, line in server.log(), f"the server's console has no line {line!r}")


def run_fetch(r: Run, sha: str) -> Path:
    """the first connection fetches, selects and walks; returns its folders, which the next run uses"""
    run = "fetch"
    root = r.base / "client-fetch"
    c = play(r, run, root, KPNP, WALK_START + WALK + NUDGE + LEAVE)
    r.check(run, offered(c), f"the client's kpnp.open does not name {modfile.extension()}")
    line = files_line(c)
    r.check(run, number(line, "fetched") >= 1 and number(line, "failed") == 0, f"kpnp.files: {line!r}")
    stored = r.store(root)
    ok = stored.is_file() and stored.read_bytes() == r.module
    r.check(run, ok, f"the module is not in {stored} as the server has it")
    r.check(run, not partial(stored).exists(), "the module's partial file is still there")
    selected(r, run, c, sha)
    walked = misses(c)
    if walked is None:
        r.check(run, False, f"the client did not walk for {WALK_FRAMES} frames")  # noqa: FBT003
        return root
    missed, nudged = walked
    r.check(run, not missed, f"the client predicting with the module missed {len(missed)} times: {missed[:3]}")
    r.check(run, bool(nudged), "the client showed no prediction miss after the nudge: its misses are not counted")
    return root


def run_again(r: Run, root: Path, sha: str) -> None:
    run = "again"
    stored = r.store(root)
    before = stored.stat().st_mtime_ns if stored.is_file() else -1
    c = play(r, run, root, KPNP, LEAVE)
    line = files_line(c)
    r.check(run, number(line, "fetched") == 0 and number(line, "failed") == 0, f"kpnp.files: {line!r}")
    after = stored.stat().st_mtime_ns if stored.is_file() else -2
    r.check(run, before == after, "the stored module was written again")
    selected(r, run, c, sha)


def run_off(r: Run) -> None:
    run = "off"
    root = r.base / "client-off"
    c = kept_out(r, run, root, (*KPNP, "cl_movecode 0"))
    r.check(run, not offered(c), f"the client with cl_movecode 0 offered {modfile.extension()}")
    stores = [p for folder in (root, writes(root)) for p in (folder / "main" / "kpmove").glob("*")]
    r.check(run, not stores, f"the client with cl_movecode 0 stored {stores}")
    r.check(run, not module_events(c, "client"), "the client with cl_movecode 0 loaded or refused a module")
    closed(r, run, c, "extension", by_peer=True)
    r.check(run, REFUSED in c.log(), f"the client's console has no line {REFUSED!r}")


def run_installed(r: Run, sha: str) -> None:
    """the module's bytes in the installed game folder (root/main), which is not the one the client writes to"""
    run = "installed"
    root = r.base / "client-installed"
    installed = root / "main" / modfile.store_path(r.module)
    installed.parent.mkdir(parents=True)
    installed.write_bytes(r.module)
    c = play(r, run, root, KPNP, LEAVE)
    line = files_line(c)
    r.check(run, number(line, "fetched") >= 1, f"the module in the installed folder was held: {line!r}")
    stored = r.store(root)
    r.check(run, stored.is_file() and stored.read_bytes() == r.module, f"the module was not fetched into {stored}")
    r.check(run, installed.read_bytes() == r.module, "the installed copy changed")
    selected(r, run, c, sha)


def run_held_file(r: Run, run: str, data: bytes, reason: str, event: dict[str, str]) -> None:
    """a file of other bytes under the store path, in the folder the client writes to: kept as it is, not fetched over,
    refused for reason, with those fields in the client's event, and the connection closed by the client naming the
    module and the reason"""
    root = r.base / f"client-{run}"
    stored = r.store(root)
    stored.parent.mkdir(parents=True)
    stored.write_bytes(data)
    c = kept_out(r, run, root, KPNP)
    line = files_line(c)
    r.check(run, number(line, "fetched") == 0 and number(line, "skipped") >= 1, f"kpnp.files: {line!r}")
    r.check(run, stored.read_bytes() == data, "the file under the store path was written over")
    refused(r, run, c, reason, event)
    closed(r, run, c, "file", by_peer=False)
    text = f"{CANNOT_RUN}{modfile.store_path(r.module)}: {reason}"
    r.check(run, text in c.log(), f"the client's console has no line with {text!r}")


def run_p32(r: Run) -> None:
    run = "p32"
    root = r.base / "client-p32"
    c = kept_out(r, run, root, (*CLIENT, "cl_kpnp 0"))
    r.check(run, REFUSED in c.log(), f"the protocol 32 client's console has no line {REFUSED!r}")
    r.check(run, not r.store(root).exists(), "the protocol 32 client stored the module")


def run_record(r: Run, sha: str) -> bytes | None:
    """a client with movement modules on fetches and selects the module and records its walk; the recording's bytes"""
    run = "record"
    root = r.base / "client-record"
    c = play(r, run, root, KPNP, f"record {DEMO}\n{WALK}stop\nw20\n{LEAVE}")
    selected(r, run, c, sha)
    recording = writes(root) / "main" / "demos" / f"{DEMO}.kpnp"
    ok = r.check(run, recording.is_file() and recording.stat().st_size > 0, f"no recording in {recording}")
    return recording.read_bytes() if ok else None


def run_play(r: Run, data: bytes) -> bool:
    """the recording played in folders that do not hold the module, to its end; false when libkpnp's demo player ended
    play for the recording's extension (kp-network-protocol issue #1)"""
    run = "play"
    root = r.base / "client-play"
    demos = writes(root) / "main" / "demos"
    demos.mkdir(parents=True)
    (demos / f"{DEMO}.kpnp").write_bytes(data)
    # a play that ends before nextserver is set (demomap clears it) does not quit: the test stops it
    script = f"demomap {DEMO}.kpnp\nw20\nset nextserver quit\n"
    c = r.start(run, root, (*KPNP, "s_initsound 0"), script)
    ended = c.wait_for(lambda: c.proc.poll() is not None or bool(c.events("demo.play")), WAIT)
    r.check(run, ended, "the demo's play did not end in time")
    r.stop(c)
    ends = [fields(x) for x in c.events("demo.play")]
    if [x.get("cause") for x in ends] == ["extension"] and DEMO_EXT in c.log():
        return False
    r.check(run, [x.get("cause") for x in ends] == ["end"], f"the demo's play did not reach its end: {ends}")
    r.check(run, CANNOT_RUN not in c.log(), f"the client's console has a line {CANNOT_RUN!r}")
    r.check(run, not c.events("kpnp.closed"), f"a connection was closed: {c.events('kpnp.closed')}")
    stores = [p for folder in (root, writes(root)) for p in (folder / "main" / "kpmove").glob("*")]
    r.check(run, not stores, f"the demo's play stored {stores}")
    return True


def run_demo(r: Run, _server: Engine, sha: str) -> bool:
    """the record and play runs; false when the play was ended by issue #1"""
    data = run_record(r, sha)
    return True if data is None or r.fails else run_play(r, data)


def start_server(r: Run) -> Engine:
    root = r.base / "server"
    (root / "main" / MODULE_PATH).parent.mkdir(parents=True)
    (root / "main" / MODULE_PATH).write_bytes(r.module)
    shutil.copyfile(r.a.game_library, root / "main" / "gamex86_64.so")
    settings = (
        "dedicated 1",
        f"port {r.port}",
        "public 0",
        "sv_kpnp 1",
        "deathmatch 1",
        "maxclients 4",
        f"sv_movement {MODULE_PATH}",
    )
    return r.start("server", root, settings, f"map {MAP}\n")


def run_all(r: Run, server: Engine, sha: str) -> bool:
    """every run but the demo's"""
    run_server(r, server, sha)
    root = run_fetch(r, sha)
    run_again(r, root, sha)
    run_off(r)
    run_installed(r, sha)
    other = bytes(b ^ 0x5A for b in r.module)
    run_held_file(r, "other", other, "its SHA-256 is not the one the level names", {"bytes": str(len(other))})
    oversize = r.module + bytes(modfile.max_file() + 1 - len(r.module))
    too_long = "it is not in the game folder, cannot be read or is over "
    run_held_file(r, "oversize", oversize, too_long, {"bytes": "-1", "sha256": "none"})  # never read
    run_p32(r)
    return True


def served(r: Run, runs: Callable[[Run, Engine, str], bool]) -> bool | None:
    """runs, while the server runs its level; None when the engine has no KPNP"""
    sha = hashlib.sha256(r.module).hexdigest()
    server = start_server(r)
    try:
        level = server.wait_event("kpnp.manifest", LEVEL_WAIT)
        if not level and " ev=map.load " in server.log() and " ev=kpnp." not in server.log():
            return None
        r.check("server", level, "the server logged no kpnp.manifest")
        return runs(r, server, sha)
    finally:
        r.stop(server)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--kingpin", required=True, help="the engine program")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--game-library", required=True, help="the stub game library")
    p.add_argument("--game", required=True, help="the generated content (every program's base folder)")
    p.add_argument("--out", required=True, help="the programs' logs")
    p.add_argument("--demo", action="store_true", help="the record and play runs instead of the others")
    a = p.parse_args()
    if not LINUX:
        print("kpnpmove: needs Linux, as kpnpdl.py's generated runs: skipped")
        return SKIP
    a.sdl = None
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    with (
        tempfile.TemporaryDirectory(prefix="kpnpmove-", ignore_cleanup_errors=True) as t,
        tempfile.TemporaryDirectory(prefix="kpm", dir="/tmp") as short,
    ):
        # every program's base folder (cddir) is a short one whose main is a link to --game's: the stub game library
        # builds file names under cddir in 64-character buffers, and the engine refuses a cddir too long for them
        (Path(short) / "main").symlink_to(Path(a.game).resolve() / "main", target_is_directory=True)
        a.game = short
        r = Run(a, Path(t), modfile.variant())
        try:
            kpnp = served(r, run_demo if a.demo else run_all)
        finally:
            r.stop(*list(r.engines))
    if kpnp is None:
        print("kpnpmove: the engine has no KPNP: skipped")
        return SKIP
    if r.fails:
        print(f"kpnpmove: {len(r.fails)} checks failed (the programs' logs are in {out})")
        return 1
    if kpnp is False:
        print(
            "kpnpmove: skipped: the recording passed its checks, and libkpnp's demo player ended its play because the"
            " recording's server activated an extension the library does not implement (kp-network-protocol issue #1;"
            " the library this engine was built with lacks the fix)"
        )
        return SKIP
    print("kpnpmove: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
