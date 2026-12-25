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
placement is not one. The move.module events are read from each program's structured log (last-run.log).

The runs, in order (every one is run, and every failure reported):
  server     the server loads the module: its event with the module's SHA-256, and its console line
  fetch      a KPNP client offers the movement modules' extension (its kpnp.open names it), fetches the module into
             kpmove/<hex>.wasm in the game folder it writes to (the server's bytes, no partial file left), selects it
             for prediction (its move.module event, with the module's SHA-256) and walks without a prediction miss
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
Linux only (the stub game library and the generated content are); skipped (77) elsewhere, and when the engine has no
KPNP. The logs of every program go to --out."""

import argparse
import hashlib
import shutil
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from kpnpdl import CLIENT, KPNP, LEVEL_WAIT, LINUX, WAIT, Engine, fields, number, partial, writes

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
import modfile  # type: ignore[import-not-found]

SKIP = 77  # ctest's skip code
PORT = 27956  # a port of this test's own: it runs beside the other KPNP tests
MAP = "gen_rooms"  # a map of the generated content that protocol 32 clients can play
MODULE_PATH = "movecode/move.wasm"  # the server's module in its game folder, and its sv_movement
EVENT = "move.module"  # a side's record of the module it loaded or refused
MISS = "prediction miss on "  # cl_showmiss's line
WALK_MARK = "kpnpmove: the walk begins"  # echoed once the client has had time to enter the level
ENTER_WAIT = "w1000\n"  # the frames a client is given to connect, fetch and enter: about 17 seconds at cl_maxfps 60
ENTERED = " entered the game"  # the stub game's print when a player begins
NO_PREDICTION = "No movement prediction for this level: "
REFUSED = "This level needs movement-module support: use a Community Kingpin client over KPNP with cl_movecode 1."
CANNOT_RUN = "this client cannot run the level's movement module "  # the client's close, before the module's path
WALK = "+forward\nw40\n-forward\nw30\n+back\nw40\n-back\nw30\n" * 4  # four flights there and back, about 9 seconds


@dataclass
class Run:
    """the programs of the test, and what failed"""

    a: argparse.Namespace
    base: Path
    module: bytes  # the server's module
    fails: list[str] = field(default_factory=list)
    engines: list[Engine] = field(default_factory=list)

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


def script(*, walk: bool) -> str:
    """a client's script: it connects, gives itself time to enter the level, shows its prediction misses from then on,
    walks (walk) and quits"""
    enter = f"connect 127.0.0.1:{PORT}\n{ENTER_WAIT}echo {WALK_MARK}\nset cl_showmiss 1\n"
    return enter + (WALK if walk else "") + "disconnect\nw20\nquit\n"


def walk_start(lines: list[str]) -> int | None:
    """the line of the log where the walk began (the echoed mark, not the command)"""
    return next((i for i, x in enumerate(lines) if WALK_MARK in x and "echo" not in x), None)


def misses(c: Engine) -> list[str]:
    """the prediction misses the client showed after its walk began"""
    lines = c.log().splitlines()
    start = walk_start(lines)
    return [x for x in lines[start:] if MISS in x] if start is not None else []


def module_events(e: Engine, side: str) -> list[dict[str, str]]:
    return [f for f in (fields(x) for x in e.events(EVENT)) if f.get("side") == side]


def offered(c: Engine) -> bool:
    """the client's kpnp.open names the extension among those active on the connection"""
    return any(modfile.extension() in fields(x).get("ext", "").split(",") for x in c.events("kpnp.open"))


def files_line(c: Engine) -> str:
    lines = c.events("kpnp.files")
    return lines[-1] if lines else ""


def play(r: Run, name: str, root: Path, settings: tuple[str, ...], *, walk: bool) -> Engine:
    """a client in root that connects, plays and quits; it must have entered the level before its walk began"""
    c = r.start(name, root, (*settings, "s_initsound 0"), script(walk=walk))
    r.check(name, c.wait_for(lambda: c.proc.poll() is not None, WAIT), "the client did not quit in time")
    r.stop(c)
    lines = c.log().splitlines()
    entered = next((i for i, x in enumerate(lines) if ENTERED in x), None)
    mark = walk_start(lines)
    ok = entered is not None and mark is not None and entered < mark
    r.check(name, ok, "the client was not in the game when its walk began")
    closed = [fields(x) for x in c.events("kpnp.closed")]
    r.check(name, all(x.get("by_peer") != "1" for x in closed), f"the server closed the connection: {closed}")
    return c


def kept_out(r: Run, name: str, root: Path, settings: tuple[str, ...]) -> Engine:
    """a client in root that connects and quits, and must never have entered the level"""
    c = r.start(name, root, (*settings, "s_initsound 0"), script(walk=False))
    r.check(name, c.wait_for(lambda: c.proc.poll() is not None, WAIT), "the client did not quit in time")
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
    c = play(r, run, root, KPNP, walk=True)
    r.check(run, offered(c), f"the client's kpnp.open does not name {modfile.extension()}")
    line = files_line(c)
    r.check(run, number(line, "fetched") >= 1 and number(line, "failed") == 0, f"kpnp.files: {line!r}")
    stored = r.store(root)
    ok = stored.is_file() and stored.read_bytes() == r.module
    r.check(run, ok, f"the module is not in {stored} as the server has it")
    r.check(run, not partial(stored).exists(), "the module's partial file is still there")
    selected(r, run, c, sha)
    missed = misses(c)
    r.check(run, not missed, f"the client predicting with the module missed {len(missed)} times: {missed[:3]}")
    return root


def run_again(r: Run, root: Path, sha: str) -> None:
    run = "again"
    stored = r.store(root)
    before = stored.stat().st_mtime_ns if stored.is_file() else -1
    c = play(r, run, root, KPNP, walk=False)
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
    c = play(r, run, root, KPNP, walk=False)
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


def start_server(r: Run) -> Engine:
    root = r.base / "server"
    (root / "main" / MODULE_PATH).parent.mkdir(parents=True)
    (root / "main" / MODULE_PATH).write_bytes(r.module)
    shutil.copyfile(r.a.game_library, root / "main" / "gamex86_64.so")
    settings = (
        "dedicated 1",
        f"port {PORT}",
        "public 0",
        "sv_kpnp 1",
        "deathmatch 1",
        "maxclients 4",
        f"sv_movement {MODULE_PATH}",
    )
    return r.start("server", root, settings, f"map {MAP}\n")


def run_all(r: Run) -> bool:
    """every run; false when the engine has no KPNP"""
    sha = hashlib.sha256(r.module).hexdigest()
    server = start_server(r)
    try:
        level = server.wait_event("kpnp.manifest", LEVEL_WAIT)
        if not level and " ev=map.load " in server.log() and " ev=kpnp." not in server.log():
            return False
        r.check("server", level, "the server logged no kpnp.manifest")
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
    finally:
        r.stop(server)
    return True


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--kingpin", required=True, help="the engine program")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--game-library", required=True, help="the stub game library")
    p.add_argument("--game", required=True, help="the generated content (every program's base folder)")
    p.add_argument("--out", required=True, help="the programs' logs")
    a = p.parse_args()
    if not LINUX:
        print("kpnpmove: needs Linux (the stub game library and the generated content): skipped")
        return SKIP
    a.sdl = None
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="kpnpmove-", ignore_cleanup_errors=True) as t:
        r = Run(a, Path(t), modfile.variant())
        try:
            kpnp = run_all(r)
        finally:
            r.stop(*list(r.engines))
    if not kpnp:
        print("kpnpmove: the engine has no KPNP: skipped")
        return SKIP
    if r.fails:
        print(f"kpnpmove: {len(r.fails)} checks failed (the programs' logs are in {out})")
        return 1
    print("kpnpmove: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
