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
"""kpnppeer.py: the engine and kpnp-peer, libkpnp's test peer, talking to each other.

  kpnppeer.py --kingpin EXE --renderer LIB --game-library LIB --peer EXE --out DIR

The peer is a client and a server written on the library alone, so each run shows whether the engine's own KPNP code
and an independent one agree. Linux only (the stub game library and the generated content are); skipped (77) elsewhere.
Every program is on 127.0.0.1, in folders of its own, and is stopped at the end of its run.

The runs, in order (every one is run, and every failure reported):
  server    the engine's dedicated server on the generated content and kpnp-peer as a client judging the connection for
            30 seconds: the peer enters the level, fetches every file the server offers, gets a snapshot, and ends the
            connection; it exits 0 and the server logs the connection's end
  level     the same, and the server's console changes the map 15 seconds in: the peer enters the second level too
            (two manifests, the connection one and the same until the end)
  many      four peers at once: each exits 0 and the server logs four ends
  slow      one peer that states a rate far below the server's snapshots, with more entities in the level than that rate
            carries: it exits 0 (the server holds entities back and the peer's judge accepts them) and the server's end
            line for it counts a time paced above zero
  record    one peer that records its run (--demo): the file is made, then the engine's client plays it with demomap:
            play ends cleanly whatever it refuses (a demo.play event, its line, nextserver run), and why is printed
  client    the engine's client with the null renderer against kpnp-peer as a server (--files 4): the peer's classic
            level has no map the client holds, so the client may refuse it; whatever it does, it ends cleanly (a close
            with a reason and its line, the program still running, no fatal error); what it did with the files is
            printed, not judged
There is no run for a peer that states fewer entities than the server has: the peer states 2048, which no level here
reaches.
"""

import argparse
import json
import shutil
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kpnpcontent as kc
from kpnpdl import KPNP, Engine, fields, number
from play import free_port

SKIP = 77  # ctest's skip code
SECONDS = 30  # a peer's run
TWO = 2  # the levels of the level change
CHANGE_AT = 15.0  # seconds after the peers start that the server's console changes the map
LEVEL_WAIT = 30.0  # seconds a server may take to start its level
MARGIN = 45.0  # seconds a peer may take beyond its own run (the connect, the fetch of the files and the end)
SLOW_RATE = 12000  # the slow peer's stated rate, bytes a second
MAXCLIENTS = 8
FIRST = MAXCLIENTS + 1  # the first entity after the players' slots
CROWD = 160  # entities of the slow run's level
LINUX = sys.platform.startswith("linux")
SECOND_MAP = kc.P32_MAP  # the other generated map
CLOSE_KEYS = (
    "reason",
    "cause",
    "snaps_sent",
    "snaps_dropped",
    "direct_dropped",
    "bytes_sent",
    "paced_ms",
    "window_stalled_ms",
)
FATAL = ("Com_Error", "ev=error", "level=error", "ERROR:", "Segmentation", "assertion")


def start_server(a: argparse.Namespace, base: Path, name: str, level: str, scene: list[str], *, port: int) -> Engine:
    """the engine's dedicated server in folders of its own, at port, on the generated content; its console is a pipe"""
    root = base / name
    kc.server_game(root)
    shutil.copyfile(a.game_library, root / "main" / "gamex86_64.so")
    ns = argparse.Namespace(**{**vars(a), "game": None, "sdl": None})
    settings = ("dedicated 1", f"port {port}", "public 0", "sv_kpnp 1", "deathmatch 1", f"maxclients {MAXCLIENTS}")
    return Engine(name, ns, root, settings=settings, script=f"map {level}\n", scene=scene, console=True)


def wait_events(e: Engine, ev: str, count: int, seconds: float) -> bool:
    """true when the program has logged count events ev within seconds"""
    return e.wait_for(lambda: len(e.events(ev)) >= count, seconds)


def parse(line: str) -> dict[str, object]:
    """one line of a peer's log (a line that is not JSON, such as a crash report's, is an event of its own)"""
    try:
        event = json.loads(line)
    except ValueError:
        return {"what": "unreadable", "detail": line}
    return event if isinstance(event, dict) else {"what": "unreadable", "detail": line}


class Peer:
    """a kpnp-peer process: its log, JSON lines, goes to a file in the output folder"""

    def __init__(self, a: argparse.Namespace, name: str, args: list[str]) -> None:
        self.name = name
        self.path = Path(a.out) / f"{name}.jsonl"
        self.output = self.path.open("w")
        self.proc = subprocess.Popen(  # noqa: S603
            [a.peer, *args],
            stdin=subprocess.DEVNULL,
            stdout=self.output,
            stderr=subprocess.STDOUT,
        )

    def finish(self, seconds: float) -> int | None:
        """the exit status, None when the peer did not end within seconds (it is stopped then)"""
        try:
            return self.proc.wait(seconds)
        except subprocess.TimeoutExpired:
            return None

    def stop(self) -> None:
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.output.close()

    def events(self) -> list[dict[str, object]]:
        return [parse(line) for line in self.path.read_text(errors="replace").splitlines()]

    def summary(self) -> str:
        events = self.events()
        last = [e for e in events if e.get("summary")]
        why = "; ".join(
            f"{e['what']}: {e.get('detail')}" for e in events if e.get("what") in ("fault", "fail", "judge")
        )
        return f"ok={last[-1].get('ok')} {why}" if last else "no summary line"

    def seen(self) -> str:
        """the kinds of event the peer logged, each once, in the order first seen"""
        return ",".join(dict.fromkeys(str(e.get("what", "-")) for e in self.events() if not e.get("summary")))


class Run:
    def __init__(self, a: argparse.Namespace, base: Path) -> None:
        self.a, self.base = a, base
        self.port = free_port()  # every server's: the engine's and the peer's
        self.fails: list[str] = []
        self.name = ""

    def check(self, ok: bool, what: str) -> bool:  # noqa: FBT001
        if not ok:
            self.fails.append(f"{self.name}: {what}")
            print(f"FAIL {self.name}: {what}", flush=True)
        return ok

    def note(self, text: str) -> None:
        print(f"  {self.name}: {text}", flush=True)

    def show(self, title: str, log: str) -> None:
        """the lines of a program's log that say what went wrong: its fatal lines and its last ones"""
        lines = log.splitlines()
        bad = [x for x in lines if any(w in x for w in FATAL)]
        for x in [*bad[:8], "...", *lines[-6:]]:
            print(f"    {title}| {x[:300]}", flush=True)

    def server(self, level: str, scene: list[str]) -> Engine:
        return start_server(self.a, self.base, f"{self.name}-server", level, scene, port=self.port)

    def peer(self, name: str, *extra: str, seconds: int = SECONDS) -> Peer:
        args = ["connect", "--port", str(self.port), "--judge", "connection", "--seconds", str(seconds), *extra]
        return Peer(self.a, f"{self.name}-{name}", args)

    def check_peers(self, peers: list[Peer], seconds: int = SECONDS) -> None:
        for p in peers:
            code = p.finish(seconds + MARGIN)
            self.note(f"{p.name}: exit {code}, {p.summary()}, events {p.seen()}")
            self.check(code == 0, f"{p.name} did not pass: exit {code}, {p.summary()}")

    def server_clean(self, server: Engine) -> None:
        log = server.log()
        self.check(server.proc.poll() is None, f"the server ended (status {server.proc.poll()})")
        for word in FATAL:
            if not self.check(word not in log, f"the server's log has {word!r}"):
                self.show("server", log)
                break


def scene_for(entities: int) -> list[str]:
    """the stub game's scene: the model and entities that glide, laid out on a grid"""
    lines = [f"sv 0 model {kc.MODEL}"]
    cols = 16
    for i in range(entities):
        n = FIRST + i
        lines.append(f"sv 0 spawn {n} {kc.MODEL} {64 + 24 * (i % cols)} {64 + 24 * (i // cols)} 0")
    lines += [f"sv 1 glide {FIRST + i} 0 4 0 0 1 0 900" for i in range(entities)]
    return lines


def closed_lines(server: Engine) -> list[str]:
    return server.events("kpnp.closed")


def run_server(r: Run) -> None:
    r.name = "server"
    s = r.server(kc.MAP, kc.SCENE)
    try:
        r.check(wait_events(s, "kpnp.manifest", 1, LEVEL_WAIT), "the server logged no kpnp.manifest")
        p = r.peer("peer")
        try:
            r.check_peers([p])
            r.check(wait_events(s, "kpnp.closed", 1, 15), "the server logged no kpnp.closed")
            for line in closed_lines(s):
                r.note(line.split("ev=", 1)[-1][:300])
            r.check(
                number(s.events("kpnp.level")[-1] if s.events("kpnp.level") else "", "snapshot_ms") >= 0,
                "the server's kpnp.level line shows no snapshot",
            )
            r.server_clean(s)
        finally:
            p.stop()
    finally:
        s.stop()


def run_level(r: Run) -> None:
    r.name = "level"
    s = r.server(kc.MAP, kc.SCENE)
    try:
        r.check(wait_events(s, "kpnp.manifest", 1, LEVEL_WAIT), "the server logged no kpnp.manifest")
        p = r.peer("peer")
        try:
            time.sleep(CHANGE_AT)
            s.send(f"map {SECOND_MAP}")
            r.check_peers([p])
            r.check(wait_events(s, "kpnp.closed", 1, 15), "the server logged no kpnp.closed")
            maps = [fields(x).get("map") for x in s.events("kpnp.manifest")]
            r.note(f"the server's manifests: {maps}")
            r.check(maps[:TWO] == [kc.MAP, SECOND_MAP], f"the server's manifests are for {maps}, not both maps")
            r.server_clean(s)
        finally:
            p.stop()
    finally:
        s.stop()


def run_many(r: Run) -> None:
    r.name = "many"
    count = 4
    s = r.server(kc.MAP, kc.SCENE)
    peers: list[Peer] = []
    try:
        r.check(wait_events(s, "kpnp.manifest", 1, LEVEL_WAIT), "the server logged no kpnp.manifest")
        peers = [r.peer(f"peer{i}") for i in range(count)]
        r.check_peers(peers)
        r.check(wait_events(s, "kpnp.closed", count, 15), f"the server logged fewer than {count} kpnp.closed")
        r.check(len(s.events("kpnp.open")) >= count, f"the server logged {len(s.events('kpnp.open'))} kpnp.open lines")
        r.server_clean(s)
    finally:
        for p in peers:
            p.stop()
        s.stop()


def run_slow(r: Run) -> None:
    r.name = "slow"
    s = r.server(SECOND_MAP, scene_for(CROWD))
    try:
        if not r.check(wait_events(s, "kpnp.manifest", 1, LEVEL_WAIT), "the server logged no kpnp.manifest"):
            r.show("server", s.log())
        seconds = 60
        p = r.peer("peer", "--rate", str(SLOW_RATE), seconds=seconds)
        try:
            r.check_peers([p], seconds)
            r.check(wait_events(s, "kpnp.closed", 1, 15), "the server logged no kpnp.closed")
            lines = closed_lines(s)
            for line in lines:
                r.note(" ".join(f"{k}={v}" for k, v in fields(line).items() if k in CLOSE_KEYS))
            paced = [number(x, "paced_ms") for x in lines]
            r.check(bool(paced) and max(paced) > 0, f"the server's end line shows no time paced: {paced}")
            r.server_clean(s)
        finally:
            p.stop()
    finally:
        s.stop()


def play_demo(r: Run, demo: Path) -> None:
    """the engine's client plays a file the peer recorded: play ends cleanly, whatever it refuses (its demo.play event,
    the line that says why, nextserver run: the program quits), and the cause is printed"""
    root = r.base / "play-client"
    (root / "main" / "demos").mkdir(parents=True)
    kc.client_game(root)
    shutil.copyfile(r.a.game_library, root / "main" / "gamex86_64.so")
    shutil.copyfile(demo, root / "main" / "demos" / demo.name)
    ns = argparse.Namespace(**{**vars(r.a), "game": None, "sdl": None})
    # demomap clears nextserver (as map does), so it is set after; nothing waits behind it, so that the quit the end of
    # play queues runs at once
    script = f"demomap {demo.name}\nset nextserver quit\n"
    c = Engine("play", ns, root, settings=(*KPNP, "s_initsound 0", "log_level debug"), script=script, scene=[])
    try:
        ended = c.wait_for(lambda: c.proc.poll() is not None, 60)
        r.check(ended, "the engine's client's play of the peer's recording did not end")
        r.check(c.proc.poll() == 0, f"the engine's client ended with status {c.proc.poll()}")
        log = c.log()
        r.note(f"play: {len(log.splitlines())} log lines, ended={ended}")
        plays = c.events("demo.play")
        for line in plays:
            r.note(line.split("ev=", 1)[-1][:300])
        r.check(len(plays) == 1, "the play logged no demo.play event")
        output = Path(r.a.out) / "play.stdout.txt"
        for line in output.read_text(errors="replace").splitlines() if output.is_file() else []:
            if line.startswith(("The demo", "The file", "The recorded")):
                r.note(f"play: {line[:300]}")
        if not ended or any(w in log for w in FATAL):
            r.show("play client", log)
        for word in FATAL:
            r.check(word not in log, f"the client's log has {word!r}")
    finally:
        c.stop()


def run_record(r: Run) -> None:
    r.name = "record"
    s = r.server(kc.MAP, kc.SCENE)
    demo = Path(r.a.out) / "peer.kpnp"
    try:
        r.check(wait_events(s, "kpnp.manifest", 1, LEVEL_WAIT), "the server logged no kpnp.manifest")
        p = r.peer("peer", "--demo", str(demo), seconds=20)
        try:
            r.check_peers([p], 20)
            r.check(demo.is_file() and demo.stat().st_size > 0, "the peer wrote no recording")
            r.note(f"the recording: {demo.stat().st_size if demo.is_file() else 0} bytes")
            r.server_clean(s)
        finally:
            p.stop()
    finally:
        s.stop()
    if demo.is_file() and demo.stat().st_size > 0:
        play_demo(r, demo)


def run_client(r: Run) -> None:
    r.name = "client"
    peer = Peer(r.a, "client-peer", ["serve", "--port", str(r.port), "--files", "4", "--seconds", str(SECONDS)])
    root = r.base / "client"
    (root / "main").mkdir(parents=True)
    kc.client_game(root)
    shutil.copyfile(r.a.game_library, root / "main" / "gamex86_64.so")
    ns = argparse.Namespace(**{**vars(r.a), "game": None, "sdl": None})
    c = Engine("client", ns, root, settings=(*KPNP, "s_initsound 0"), script=f"connect 127.0.0.1:{r.port}\n", scene=[])
    try:
        closed = c.wait_event("kpnp.closed", SECONDS + MARGIN)
        r.check(closed, "the client logged no kpnp.closed")
        r.check(c.proc.poll() is None, f"the client's program ended (status {c.proc.poll()})")
        for line in c.events("kpnp.closed")[-1:]:
            r.note(line.split("ev=", 1)[-1][:300])
        for line in c.events("kpnp.files")[-1:]:
            r.note(line.split("ev=", 1)[-1][:300])
        log = c.log()
        for word in FATAL:
            r.check(word not in log, f"the client's log has {word!r}")
        r.note(f"the peer's server: exit {peer.finish(SECONDS + MARGIN)}, {peer.summary()}")
    finally:
        c.stop()
        peer.stop()


def guarded(r: Run, run: Callable[[Run], None]) -> None:
    """one run; an exception in it is a failure of that run, and the next run goes on"""
    try:
        run(r)
    except Exception as e:  # noqa: BLE001
        r.check(False, f"the run stopped with {type(e).__name__}: {e}")  # noqa: FBT003


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--kingpin", required=True, help="the engine program")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--game-library", required=True, help="the stub game library")
    p.add_argument("--peer", required=True, help="a built kpnp-peer")
    p.add_argument("--out", required=True, help="the programs' logs")
    a = p.parse_args()
    if not LINUX or not Path(a.peer).is_file():
        print("kpnppeer: needs Linux and a built kpnp-peer: skipped")
        return SKIP
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="kpnppeer-", ignore_cleanup_errors=True) as t:
        r = Run(a, Path(t))
        for run in (run_server, run_level, run_many, run_slow, run_record, run_client):
            guarded(r, run)
    if r.fails:
        print(f"kpnppeer: {len(r.fails)} checks failed (the programs' logs are in {out})")
        return 1
    print("kpnppeer: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
