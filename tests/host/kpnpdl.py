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
"""kpnpdl.py: a level's files fetched over KPNP by one engine from another (tests/README.md, "The KPNP fetch test").

  kpnpdl.py --generated --kingpin EXE --renderer LIB --game-library LIB --out DIR
  kpnpdl.py --retail --kingpin EXE --renderer DLL --sdl DLL --game DIR --out DIR

Two engine programs on 127.0.0.1, each in new folders of its own: a server, and a client with the null renderer as its
renderer library (on Linux with SDL's dummy video and audio drivers). --generated (Linux): a dedicated server with the
stub game library on the content of kpnpcontent.py, its configuration strings named by a scene (KP_GAME_SCENE).
--retail (Windows): a listen server with the retail game on a copy of kpdm1 under another name, with a glTF file beside
one of the models the game names; skipped (77) without the retail game.

The runs, in order (every one is run, and every failure reported, even after an earlier one failed):
  fetch     the client fetches the map, the model and (generated) a model that is only a glTF file with its .frames
            and .eject, in the manifest's order, into the game folder it writes to, and plays; its game folders gain
            exactly the files fetched, each the server's; the glTF file the server has beside the model is not
            offered, nor (generated) a glTF-only model whose original the client has installed; (generated) the
            client's own sound, other bytes than the server's under another letter case, is kept and no second file
            of that name appears; the server leaves the 64-byte path out and counts it; the file of length zero is not
            listed; the client's HELLO states the rate of play (40000, its setting rate at the default), it states a
            higher rate while it fetches and the rate of play again after (kpnp.rate)
  again     a second connection fetches nothing and reads the map fetched (the open lines) and (generated) the
            client's own sound; a rate set during play is stated (kpnp.rate); then a new program from the same folders
            plays a local game on that map, and reads the map fetched
  resume    a client quit when part of the map has arrived (no partial file but the map's); the next connection
            resumes the fetch (resumed=1). Then on other folders: the partial map damaged before the next connection,
            whose fetch then fails and closes it (the map is needed), and a third that fetches the map from its start;
            and a partial map of other bytes, shorter than the map, left under the map's partial name: the same
  differs   (generated) a client whose own map of the server's map's name is another: it plays its map in a local
            game, connects and is closed with reason 5 and the redownload line; redownload keeps its map as a
            backup, and the client fetches the server's map and plays
  hostile   a server whose file changed in place after the level began (generated: the entry fails, its partial
            file is dropped), with a file above the client's total of 1 GiB (generated: skipped, never fetched), and
            with allow_download_maps 0: a client that has no map is closed with reason 5 and its text, and (generated)
            one whose own map of that name is another is closed with reason 5 and no redownload line, and a
            redownload leaves its map where it is
  many      (generated) a level that names 240 small sounds the client lacks: every one fetched (the client's
            kpnp.files line counts in answers_waited the answers held back for the library's room; a list of this
            size does not fill it, so that count is not checked)
  p32       (generated) the same content over protocol 32 (cl_kpnp 0): the map is downloaded into the game folder; a
            glTF file the server names for a model the client has is not asked for, nor its .frames; a model named
            directly as a glTF file is downloaded with its .frames and .eject, and an MD3 model with the two images it
            names (one named without a type, asked as a .tga)
Some commands must wait for something only the client's log shows (it is in the level, its connection closed): that
client's script ends in kpstep, and the test gives it the commands when the log shows the event (Engine.then). The logs
of every program go to --out.
"""

import argparse
import contextlib
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kpnpcontent as kc
import play
from dlloss import read_from_pak
from gen import formats

SKIP = 77  # ctest's skip code: no retail data
WAIT = 120.0  # seconds a step may take (the retail map's fetch at the connection's rate takes about a minute)
LEVEL_WAIT = 30.0  # seconds a server may take to start its level
HUGE_WAIT = 300.0  # the same for the server that hashes the file of 1 GiB at its level's start (sanitizer builds too)
RESUME_WAIT = 60.0  # seconds a client may take to start and fetch the first RESUME_BYTES of the map at the slowed rate
RESUME_BYTES = 2 * 16 * 1024  # two pieces: a resumed fetch takes the bytes it already has in 16 KiB pieces (cl_kpnp.c)
LINUX = sys.platform.startswith("linux")
WAITS = (
    'alias w5 "wait;wait;wait;wait;wait"\n'
    'alias w20 "w5;w5;w5;w5"\n'
    'alias w100 "w20;w20;w20;w20;w20"\n'
    'alias w1000 "w100;w100;w100;w100;w100;w100;w100;w100;w100;w100"\n'
    'alias kpstep "exec kpstep.cfg"\n'
)
SCRIPT = "kpnpdl.cfg"  # each program's script, in its game folder
# a script that ends in kpstep runs this file once a frame until Engine.then puts the next commands in it
STEP = "kpstep.cfg"
STEP_NEW = "kpstep.new"  # Engine.then writes the next commands here, then renames the file to STEP
STEP_WAIT = "wait\nkpstep\n"
# what the engine and the test write into the engine's own game folder: the settings, the console log, the saves, the
# script and its step files
TEST_FILES = "|".join(re.escape(x) for x in (SCRIPT, STEP, STEP_NEW))
ENGINE_FILES = re.compile(r"^(config\.cfg|qconsole\.log|save/.*|" + TEST_FILES + ")$")
# every client on a port the system picks, as players on their own machines are: on the client port the last client
# used, a server ignores a connection for sv_reconnect_limit (3) seconds
CLIENT = ("in_script 1", "cl_maxfps 60", "r_maxfps 60", "cd_nocd 1", "clientport 0")
KPNP = (*CLIENT, "cl_kpnp 1")  # a client of the KPNP runs; the p32 run's has cl_kpnp 0
PLAY_RATE = 40000  # the rate a client states in play while its setting rate is at its default (cl_kpnp.c)
LOW_RATE = 10000  # the rate the "again" run's client sets during play
FULL_SPEED = "max_download_rate 0"  # no limit on a fetch: without it, the limit an earlier client saved in config.cfg
FIELD = re.compile(r'(\w+)=("(?:[^"\\]|\\.)*"|\S*)')


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def fields(line: str) -> dict[str, str]:
    """a log line's fields (logfmt), quotes taken off"""
    return {k: v[1:-1] if v.startswith('"') else v for k, v in FIELD.findall(line)}


def number(line: str, key: str) -> int:
    try:
        return int(fields(line).get(key, "-1"))
    except ValueError:
        return -1


def writes(root: Path) -> Path:
    """the folder a program in root writes to (its downloads): its home folder's on Linux, the base folder here"""
    return root.parent / f"{root.name}-home" / ".kingpin" if LINUX else root


class Engine:
    """a program in a folder of its own (root: its base folder, the game folder root/main): on Linux started from a
    folder beside it holding the program, the null renderer and SDL3, with its home folder beside it too; on Windows
    from root (the program writes its log beside itself). Its log file and output go to out when it stops."""

    def __init__(
        self,
        name: str,
        a: argparse.Namespace,
        root: Path,
        *,
        settings: tuple[str, ...],
        script: str,
        scene: list[str],
        console: bool = False,
    ) -> None:
        """console: the program's standard input is a pipe (a dedicated server's console): send() writes to it, and
        stop() asks it to quit first"""
        self.name, self.out, self.root = name, Path(a.out), root
        self.home = root.parent / f"{root.name}-home"
        (root / "main").mkdir(parents=True, exist_ok=True)
        bindir = root.parent / f"{root.name}-bin" if LINUX else root
        bindir.mkdir(exist_ok=True)
        files = [Path(a.kingpin), Path(a.renderer)]
        files += sorted(Path(a.kingpin).parent.glob("libSDL3.so*")) if LINUX else [Path(a.sdl)]
        for f in files:
            shutil.copyfile(f, bindir / f.name)
        exe = bindir / Path(a.kingpin).name
        exe.chmod(0o755)
        self.logfile = self.home / ".kingpin" / "last-run.log" if LINUX else bindir / "last-run.log"
        self.writes = writes(root)
        (root / "main" / SCRIPT).write_text(WAITS + script)
        (root / "main" / STEP).write_text(STEP_WAIT)
        self.logfile.unlink(missing_ok=True)  # an earlier program's in the same folders: never read as this one's
        args = [str(exe)]
        if a.game:
            args += ["+set", "cddir", str(Path(a.game).resolve())]
        for s in ("ip 127.0.0.1", "logfile 2", *settings):
            args += ["+set", *s.split(maxsplit=1)]
        env = dict(os.environ, KP_EXTPROBE="none", HOME=str(self.home))
        for driver in ("SDL_VIDEO_DRIVER", "SDL_VIDEODRIVER", "SDL_AUDIO_DRIVER", "SDL_AUDIODRIVER"):
            env[driver] = "dummy"
        env.pop("KP_GAME_SCENE", None)
        if scene:
            env["KP_GAME_SCENE"] = kc.scene_text(scene)
        self.home.mkdir(exist_ok=True)
        self.output = (self.out / f"{name}.stdout.txt").open("w")
        self.proc = subprocess.Popen(  # noqa: S603
            [*args, "+exec", SCRIPT],
            cwd=root,
            env=env,
            stdin=subprocess.PIPE if console else subprocess.DEVNULL,
            stdout=self.output,
            stderr=subprocess.STDOUT,
        )

    def log(self) -> str:
        try:
            return self.logfile.read_text(errors="replace")
        except OSError:
            return ""

    def events(self, ev: str) -> list[str]:
        return [line for line in self.log().splitlines() if f" ev={ev} " in line + " "]

    def wait_for(self, found: Callable[[], bool], seconds: float = WAIT) -> bool:
        """true when found() is, within seconds, while the program runs"""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if found():
                return True
            if self.proc.poll() is not None:
                return found()
            time.sleep(0.2)
        return False

    def wait_event(self, ev: str, seconds: float = WAIT) -> bool:
        return self.wait_for(lambda: bool(self.events(ev)), seconds)

    def send(self, line: str) -> None:
        """a line typed at the program's console (console=True)"""
        if self.proc.stdin and self.proc.poll() is None:
            self.proc.stdin.write((line + "\n").encode())
            self.proc.stdin.flush()

    def then(self, commands: str) -> None:
        """gives a script waiting in kpstep its next commands. The step file is replaced whole, so the program never
        reads half of it; Windows refuses the rename while the program has the file open, so it is tried again"""
        new, step = self.root / "main" / STEP_NEW, self.root / "main" / STEP
        new.write_text(commands)
        end = time.monotonic() + 5
        while time.monotonic() < end:
            with contextlib.suppress(PermissionError):
                new.replace(step)
                return
            time.sleep(0.01)
        new.replace(step)

    def stop(self) -> None:
        if self.proc.stdin:
            self.send("quit")
            with contextlib.suppress(subprocess.TimeoutExpired):
                self.proc.wait(10)
            self.proc.stdin.close()
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(20)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.output.close()
        (self.out / f"{self.name}.log").write_text(self.log())

    def game(self) -> Path:
        """the game folder the program writes to: where its downloads go"""
        return self.writes / "main"

    def game_files(self) -> dict[str, str]:
        """every file of the program's game folders but those the engine writes itself, with its hash"""
        found = {}
        for folder in {self.root / "main", self.writes / "main"}:
            for p in sorted(folder.rglob("*")):
                rel = p.relative_to(folder).as_posix()
                if p.is_file() and not ENGINE_FILES.match(rel):
                    found[rel] = sha(p.read_bytes())
        return found


def partial(p: Path) -> Path:
    """the partial file of a fetch into p"""
    return p.with_name(p.name + ".tmp")


@dataclass
class Setup:
    """what a mode serves and what the client has"""

    a: argparse.Namespace
    base: Path
    map: str  # the map the server plays
    server_files: dict[str, bytes]  # the files the checks name, as the server has them
    order: list[str]  # the files fetched, in the manifest's order
    model: str  # the model with the glTF file beside it
    glb: str  # the glTF file beside it, which a server never offers
    client_files: Callable[[Path], None]  # writes a client's own game folder
    own: dict[str, bytes] = field(default_factory=dict)  # files of the client's own that the server has other bytes of
    own_map: bytes = b""  # a map of the server's map's name that is the client's own ("differs"; none: not run)
    fails: list[str] = field(default_factory=list)
    engines: list[Engine] = field(default_factory=list)
    port: int = field(default_factory=play.free_port)  # the server's

    def check(self, run: str, ok: bool, what: str) -> bool:  # noqa: FBT001
        if not ok:
            self.fails.append(f"{run}: {what}")
            print(f"FAIL {run}: {what}", flush=True)
        return ok

    def start(self, name: str, root: Path, settings: tuple[str, ...], script: str, scene: list[str]) -> Engine:
        e = Engine(name, self.a, root, settings=settings, script=script, scene=scene)
        self.engines.append(e)
        return e

    def connect(self) -> str:
        """a client's script line that connects to the server"""
        return f"connect 127.0.0.1:{self.port}\n"

    def stop(self, *engines: Engine) -> None:
        for e in engines:
            e.stop()
            if e in self.engines:
                self.engines.remove(e)


# ---- the two modes ----


class Mode:
    """starts the server and makes the clients' folders"""

    generated: bool

    def __init__(self, s: Setup) -> None:
        self.s = s

    def server(self, name: str, settings: tuple[str, ...], scene: list[str], level: str = "") -> Engine:
        raise NotImplementedError

    def client_root(self, name: str) -> Path:
        root = self.s.base / name
        (root / "main").mkdir(parents=True)
        self.s.client_files(root)
        return root

    def manifest_ready(self, server: Engine, seconds: float = LEVEL_WAIT) -> bool:
        return server.wait_event("kpnp.manifest", seconds)


class Generated(Mode):
    generated = True

    def server(self, name: str, settings: tuple[str, ...], scene: list[str], level: str = "") -> Engine:
        root = self.s.base / name
        kc.server_game(root)
        shutil.copyfile(self.s.a.game_library, root / "main" / "gamex86_64.so")
        if kc.cs_sound(5, kc.HUGE) in scene:
            with (root / "main" / kc.HUGE).open("wb") as f:  # sparse: no gigabyte written
                f.truncate(kc.HUGE_BYTES)
        common = ("dedicated 1", f"port {self.s.port}", "public 0", "sv_kpnp 1", "deathmatch 1", "maxclients 4")
        script = f"map {level or self.s.map}\n"
        return self.s.start(name, root, (*common, *settings), script, scene)


class Retail(Mode):
    generated = False

    def server(self, name: str, settings: tuple[str, ...], scene: list[str], level: str = "") -> Engine:
        root = self.s.base / name
        for rel, data in self.s.server_files.items():
            (root / "main" / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / "main" / rel).write_bytes(data)
        common = (
            "s_initsound 0",
            "in_script 1",
            "cd_nocd 1",
            f"port {self.s.port}",
            "deathmatch 1",
            "maxclients 4",
            "sv_kpnp 1",
        )
        script = f"map {level or self.s.map}\n" + "w1000\n" * 600  # a listen server: its script keeps it waiting
        return self.s.start(name, root, (*common, *settings), script, scene)


# ---- the runs ----


def entered(c: Engine) -> bool:
    """the client reached the level's snapshots after its files"""
    return any(fields(line).get("reached") == "snapshot" for line in c.events("kpnp.level"))


def remote_events(c: Engine, ev: str) -> list[str]:
    """a client's events of a name on its connections to the server, not on its own local game's (whose client lines
    name the server localhost, and whose server lines name no server)"""
    return [x for x in c.events(ev) if fields(x).get("server", "localhost") != "localhost"]


def files_line(c: Engine) -> str:
    lines = c.events("kpnp.files")
    return lines[-1] if lines else ""


def wait_level(c: Engine) -> bool:
    """waits until the client has played the level (its files' event comes before), or its connection closed"""
    return c.wait_for(lambda: entered(c) or bool(c.events("kpnp.closed")))


def check_fetched(s: Setup, run: str, c: Engine, rels: list[str]) -> list[tuple[int, str]]:
    """each of rels is in the game folder the client writes to, with the server's bytes, and its partial file is gone:
    its (write time, name), in the order of rels"""
    fetched = []
    for rel in rels:
        p = c.game() / rel
        if s.check(run, p.is_file(), f"{rel} was not fetched into {p.parent}"):
            s.check(run, p.read_bytes() == s.server_files[rel], f"the fetched {rel} is not the server's")
            fetched.append((p.stat().st_mtime_ns, rel))
        s.check(run, not partial(p).exists(), f"the partial file of {rel} is still there")
    return fetched


def check_not_fetched(s: Setup, run: str, c: Engine, rels: list[str], why: str) -> None:
    for rel in rels:
        data = s.server_files[rel]
        s.check(run, c.game_files().get(rel) != sha(data), f"{rel} was fetched: {why}")


def check_gained(s: Setup, run: str, before: dict[str, str], after: dict[str, str], fetched: int) -> None:
    """the game folders gained exactly the files fetched, each the server's, and changed no file they had"""
    gained = sorted(set(after) - set(before))
    s.check(run, set(before) <= set(after), f"files went: {sorted(set(before) - set(after))}")
    s.check(run, all(after[rel] == before[rel] for rel in before if rel in after), "a file the client had changed")
    s.check(run, len(gained) == fetched, f"the game folders gained {gained}, not the {fetched} files fetched")
    for rel in gained:
        ok = rel in s.server_files and after[rel] == sha(s.server_files[rel])
        s.check(run, ok, f"{rel} is in the game folders and is not a file of the server's")


def run_fetch(s: Setup, m: Mode, server: Engine) -> Engine:
    """the first connection: every file fetched; returns the stopped client (its home is the next run's)"""
    run = "fetch"
    if m.generated and server.events("kpnp.manifest"):
        man = server.events("kpnp.manifest")[-1]
        s.check(run, number(man, "left_out") >= 1, f"the 64-byte path was not left out and counted: {man!r}")
    root = m.client_root("client1")
    # the level's sounds loaded by the sound loader thread
    c = s.start("fetch", root, (*KPNP, "s_initsound 1"), s.connect(), [])
    before = c.game_files()
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    s.check(run, not c.events("kpnp.closed") or entered(c), f"closed: {c.events('kpnp.closed')[-1:]}")
    line = files_line(c)
    s.check(run, number(line, "fetched") >= len(s.order) and number(line, "failed") == 0, f"kpnp.files: {line!r}")
    fetched = check_fetched(s, run, c, s.order)
    # the manifest's order: one fetch at a time, so each is written no earlier than the one before (a tie in time is
    # two small files written in one clock tick)
    times = [t for t, _ in fetched]
    if len(times) == len(s.order):
        s.check(run, times == sorted(times), f"not fetched in the manifest's order {s.order}")
    check_not_fetched(s, run, c, [s.glb], "a server never offers a file beside a model's original")
    if m.generated:
        check_not_fetched(s, run, c, [kc.FRAMES], "a server never offers a file beside a model's original")
        check_not_fetched(s, run, c, [kc.OWN_GLB], "the client has an original of that model")
        check_not_fetched(s, run, c, [kc.LONG], "the file under the 64-byte path was fetched")
        s.check(run, sha(b"") not in c.game_files().values(), "the file of length zero was fetched")
    after = c.game_files()
    check_gained(s, run, before, after, number(line, "fetched"))
    for rel, data in s.own.items():
        mine = [x for x in after if x.lower() == rel.lower()]
        s.check(run, [after[x] for x in mine] == [sha(data)], f"the client's own {rel} was not kept alone: {mine}")
    s.check(run, entered(c), "the client did not reach the level's snapshots")
    conn = fields(c.events("kpnp.open")[0]).get("conn") if c.events("kpnp.open") else "-"
    opened = [fields(x) for x in server.events("kpnp.open")]
    opened_rate = [int(x.get("rate", "-1")) for x in opened if x.get("conn") == conn and "client" in x]
    s.check(run, opened_rate == [PLAY_RATE], f"the client's HELLO did not state {PLAY_RATE}: {opened_rate}")
    rates = [number(x, "rate") for x in c.events("kpnp.rate")]
    fetch_then_play = rates[1:] == [PLAY_RATE] and rates[0] > PLAY_RATE
    s.check(run, fetch_then_play, f"kpnp.rate: {rates}, not a fetch's rate then {PLAY_RATE}")
    return c


def opened(log: str, rel: str) -> bool:
    """an open line of the log names the file rel as the search found it in a game folder (".../main/<rel>")"""
    return any("FindFile: " in x and x.rstrip('"').endswith(f"/main/{rel}") for x in log.splitlines())


def run_again(s: Setup, m: Mode, first: Engine) -> None:
    """a second connection from the same folders fetches nothing, reads the map fetched and (generated) the client's
    own sound, and states the rate it sets during play; then a new program from those folders plays a local game on
    the same map: the map fetched"""
    run = "again"
    root = first.root
    script = s.connect() + "kpstep\n"
    scene = [f"sv 0 model {s.model}", *([kc.cs_sound(1, kc.SOUND)] if m.generated else [])]
    # the open lines are debug lines; the sounds are loaded on the main thread (s_async 0), which prints theirs before
    # the level's map.load event
    sound = ("s_initsound 1", "s_async 0") if m.generated else ("s_initsound 0",)
    settings = (*KPNP, "log_level debug", "deathmatch 0", *sound)
    c = s.start("again", root, settings, script, scene)
    before = c.game_files()
    if s.check(run, wait_level(c), "the client did not play the level, nor close, in time"):
        c.then(f"rate {LOW_RATE}\nw20\ndisconnect\n")
        s.check(run, c.wait_event("client.disconnect"), "the client did not disconnect in time")
    s.stop(c)
    line = files_line(c)
    held = number(line, "held_installed")
    s.check(run, number(line, "fetched") == 0 and held >= len(s.order), f"kpnp.files: {line!r}")
    s.check(run, entered(c), "the client did not reach the level's snapshots")
    rates = [number(x, "rate") for x in c.events("kpnp.rate")]
    s.check(run, rates == [LOW_RATE], f"the rate set during play was not stated alone: {rates}")
    s.check(run, c.game_files() == before, "the game folders changed")
    for rel in (f"maps/{s.map}.bsp", *s.own):
        s.check(run, opened(c.log(), rel), f"no open line names {rel} in the game folders while connected")
    local_settings = (*CLIENT, "log_level debug", "deathmatch 0", "s_initsound 0")
    local = s.start("again-local", root, local_settings, f"map {s.map}\n", [])
    loaded = local.wait_for(lambda: f" ev=map.load map={s.map} " in local.log())
    s.stop(local)
    s.check(run, loaded, "the local game did not load the map fetched")
    s.check(run, opened(local.log(), f"maps/{s.map}.bsp"), "no open line of the local game names the map fetched")


def stop_part_way(s: Setup, run: str, name: str, root: Path) -> Path:
    """a client stopped once RESUME_BYTES of the map are in its partial file: the partial file. max_download_rate slows
    its fetch so that it is still running then (at full speed the whole map arrives at once). The engine saves the
    setting in config.cfg, so a later client in the same folders sets FULL_SPEED"""
    rel = f"maps/{s.map}.bsp"
    data = s.server_files[rel]
    c = s.start(name, root, (*KPNP, "s_initsound 0", f"max_download_rate {kc.RATE}"), s.connect(), [])
    part = partial(c.game() / rel)

    def resumable() -> bool:
        return part.is_file() and part.stat().st_size >= RESUME_BYTES

    s.check(run, c.wait_for(resumable, RESUME_WAIT), f"no partial map of {RESUME_BYTES} bytes or more as {part.name}")
    s.stop(c)
    held = part.stat().st_size if part.is_file() else 0
    s.check(run, 0 < held < len(data), f"the partial map holds {held} of {len(data)} bytes after the quit")
    return part


def run_resume(s: Setup, m: Mode) -> None:
    """a client quit with part of the map; its next connection resumes"""
    run = "resume"
    root = m.client_root("client3")
    rel = f"maps/{s.map}.bsp"
    part = stop_part_way(s, run, "resume1", root)
    # only the fetch that ran has a partial file: an entry answered "fetch" makes none before its first bytes
    parts = sorted(p.name for p in writes(root).rglob("*.tmp"))
    s.check(run, parts == [part.name], f"the partial files are {parts}, not the map's alone")
    c = s.start("resume2", root, (*KPNP, "s_initsound 0", FULL_SPEED), s.connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "resumed") == 1, f"kpnp.files: {line!r}")
    check_fetched(s, run, c, [rel])
    s.check(run, entered(c), "the client did not reach the level's snapshots")


def fails_then_fetches(s: Setup, run: str, root: Path, part: Path, name: str) -> None:
    """a client whose partial map is not the start of the server's: the resumed fetch fails the library's check of the
    whole, the map is needed so the connection is closed, the partial file is removed, and the next connection fetches
    the map from its first byte"""
    rel = f"maps/{s.map}.bsp"
    c = s.start(f"{name}2", root, (*KPNP, "s_initsound 0", FULL_SPEED), s.connect(), [])
    s.check(run, c.wait_event("kpnp.closed"), "the client with the partial map of other bytes was not closed")
    s.stop(c)
    closed = fields(c.events("kpnp.closed")[-1]) if c.events("kpnp.closed") else {}
    s.check(run, closed.get("reason") == "file", f"kpnp.closed: {closed}")
    s.check(run, f"Download of {rel} failed" in c.log(), f"no line 'Download of {rel} failed'")
    s.check(run, not entered(c), "the client entered the level with a damaged map")
    s.check(run, not part.exists(), "the partial map of other bytes is still there")
    s.check(run, not (c.game() / rel).exists(), "the map of other bytes took the map's name")
    c = s.start(f"{name}3", root, (*KPNP, "s_initsound 0", FULL_SPEED), s.connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "resumed") == 0 and number(line, "fetched") >= 1, f"kpnp.files: {line!r}")
    check_fetched(s, run, c, [rel])
    s.check(run, entered(c), "the client did not reach the level's snapshots")


def run_resume_damaged(s: Setup, m: Mode) -> None:
    """a partial map with one byte changed"""
    run = "resume-damaged"
    root = m.client_root("client3d")
    part = stop_part_way(s, run, "damaged1", root)
    if part.is_file():
        data = bytearray(part.read_bytes())
        data[len(data) // 2] ^= 0xFF
        part.write_bytes(bytes(data))
    fails_then_fetches(s, run, root, part, "damaged")


def run_stale_partial(s: Setup, m: Mode) -> None:
    """a file of other bytes, shorter than the map, under the map's partial name (another server's fetch of a map of
    that name, say)"""
    run = "stale-partial"
    root = m.client_root("client3s")
    data = s.server_files[f"maps/{s.map}.bsp"]
    part = partial(writes(root) / "main" / "maps" / f"{s.map}.bsp")
    part.parent.mkdir(parents=True, exist_ok=True)
    part.write_bytes(bytes(b ^ 0x5A for b in data[: len(data) // 4]))
    fails_then_fetches(s, run, root, part, "stale")


def run_differs(s: Setup, m: Mode) -> None:
    """(generated) a client whose own map of the server's map's name is another: it plays its map in a local game,
    connects and is closed with reason 5 and the redownload line; in the same program redownload keeps its map as a
    backup (the collision map of the local game is not kept), and the client fetches the server's map and plays"""
    run = "differs"
    rel = f"maps/{s.map}.bsp"
    root = m.client_root("client8")
    mine = writes(root) / "main" / rel  # where redownload moves it from: the folder the program writes to
    mine.parent.mkdir(parents=True, exist_ok=True)
    mine.write_bytes(s.own_map)
    script = f"map {s.map}\nw100\n" + s.connect() + "kpstep\n"  # the local game is in the level within 100 waits
    c = s.start("differs", root, (*KPNP, "s_initsound 0", "deathmatch 0"), script, [])
    # (the local game is a KPNP connection too: only the connections to the server count)
    if c.wait_for(lambda: bool(remote_events(c, "kpnp.closed"))):
        c.then("redownload\n")
    played = c.wait_for(lambda: any(fields(x).get("reached") == "snapshot" for x in remote_events(c, "kpnp.level")))
    s.check(run, played, "the client did not play the level after redownload")
    s.stop(c)
    log = c.log()
    closes = remote_events(c, "kpnp.closed")
    first_load, first_close = log.find(f" ev=map.load map={s.map} "), log.find(closes[0]) if closes else -1
    s.check(run, 0 <= first_load < first_close, "the local game did not load its own map before connecting")
    closed = fields(closes[0]) if closes else {}
    s.check(run, closed.get("reason") == "file", f"the first connection was not closed with reason 5: {closed}")
    s.check(run, f"Local {rel} differs from the server's: redownload" in log, "no redownload line")
    moved = any("redownload: " in x and f"/main/{rel} kept as " in x for x in log.splitlines())
    s.check(run, moved, "redownload did not move the map")
    s.check(run, mine.is_file() and mine.read_bytes() == s.server_files[rel], "the map is not the server's after it")
    bak = mine.with_name(mine.name + ".bak")
    s.check(run, bak.is_file() and bak.read_bytes() == s.own_map, f"the client's own map is not kept as {bak.name}")


def hostile_changed(s: Setup, m: Mode, server: Engine) -> None:
    """(generated) a client that holds the map sees the file changed after the level began fail, and the one above
    the total skipped"""
    run = "hostile"
    changed = kc.CHANGED
    old = s.server_files[changed]
    new = bytes(b ^ 0x5A for b in old)  # the same length, other bytes
    (server.root / "main" / changed).write_bytes(new)
    root = m.client_root("client4")
    held = root / "main" / "maps" / f"{s.map}.bsp"
    held.parent.mkdir(parents=True, exist_ok=True)
    held.write_bytes(s.server_files[f"maps/{s.map}.bsp"])  # the server's own copy
    c = s.start("hostile1", root, (*KPNP, "s_initsound 0"), s.connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "failed") >= 1, f"the changed file did not fail: {line!r}")
    s.check(run, f"Download of {changed} failed" in c.log(), f"no line 'Download of {changed} failed'")
    p = c.game() / changed
    s.check(run, not p.exists(), "the changed file was kept")
    s.check(run, not partial(p).exists(), "the changed file's partial file is kept")
    s.check(run, number(line, "skipped") >= 1, f"the file above the total was not skipped: {line!r}")
    huge = [p for p in c.game().rglob("*") if p.is_file() and p.stat().st_size > (1 << 20)]
    s.check(run, not huge, f"a file above the total was written: {huge}")
    s.check(run, entered(c), "the client did not play on after a file not needed failed")


def run_hostile(s: Setup, m: Mode) -> None:
    """a file changed in place after the level began and a file above the total (generated), a needed file not
    offered (both)"""
    run = "hostile"
    scene = kc.HOSTILE_SCENE if m.generated else []
    server = m.server("server-hostile", ("allow_download_maps 0",), scene)
    try:
        s.check(run, m.manifest_ready(server, HUGE_WAIT), "the server logged no kpnp.manifest")
        if m.generated:
            hostile_changed(s, m, server)
        # the map is needed and not offered, and the client has none
        c = s.start("hostile2", m.client_root("client5"), (*KPNP, "s_initsound 0"), s.connect(), [])
        s.check(run, c.wait_event("kpnp.closed"), "the client without the server's map was not closed")
        s.stop(c)
        closed = fields(c.events("kpnp.closed")[-1]) if c.events("kpnp.closed") else {}
        s.check(run, closed.get("reason") == "file" and bool(closed.get("text")), f"kpnp.closed: {closed}")
        s.check(run, not entered(c), "the client without the server's map entered the level")
        if s.own_map:
            hostile_own_map(s, m)
    finally:
        s.stop(server)


def hostile_own_map(s: Setup, m: Mode) -> None:
    """(generated) a client whose own map of that name is another, against the server that does not send maps: closed
    with reason 5 and the library's line that names the map, and no redownload line, since redownload could not fetch
    the server's; a redownload then leaves the client's map where it is"""
    run = "hostile"
    root = m.client_root("client9")
    mine = writes(root) / "main" / "maps" / f"{s.map}.bsp"
    mine.parent.mkdir(parents=True, exist_ok=True)
    mine.write_bytes(s.own_map)
    c = s.start("hostile3", root, (*KPNP, "s_initsound 0"), s.connect() + "kpstep\n", [])
    if c.wait_event("kpnp.closed"):
        c.then("redownload\nw100\nquit\n")
    s.check(run, c.wait_for(lambda: c.proc.poll() is not None, WAIT), "the client with its own map did not quit")
    s.stop(c)
    closed = fields(c.events("kpnp.closed")[0]) if c.events("kpnp.closed") else {}
    lost = f"needed file not held: maps/{s.map}.bsp"
    s.check(run, closed.get("reason") == "file", f"the client with its own map was not closed with reason 5: {closed}")
    s.check(run, closed.get("text") == lost and lost in c.log(), f"the client with its own map was not told {lost!r}")
    s.check(run, "differs from the server's" not in c.log(), "the client with its own map got the redownload line")
    kept = mine.is_file() and mine.read_bytes() == s.own_map and not mine.with_name(mine.name + ".bak").exists()
    s.check(run, kept, "redownload moved the client's own map")


def run_many(s: Setup, m: Mode) -> None:
    """(generated) a level of 240 small sounds the client lacks, the map held: every sound fetched"""
    run = "many"
    server = m.server("server-many", (), kc.MANY_SCENE)
    try:
        s.check(run, m.manifest_ready(server), "the server logged no kpnp.manifest")
        root = m.client_root("client7")
        held = root / "main" / "maps" / f"{s.map}.bsp"
        held.parent.mkdir(parents=True, exist_ok=True)
        held.write_bytes(s.server_files[f"maps/{s.map}.bsp"])  # the server's own copy: only the sounds are fetched
        c = s.start("many", root, (*KPNP, "s_initsound 0"), s.connect(), [])
        s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
        s.stop(c)
        line = files_line(c)
        s.check(run, number(line, "fetched") >= len(kc.MANY) and number(line, "failed") == 0, f"kpnp.files: {line!r}")
        check_fetched(s, run, c, kc.MANY)
        s.check(run, entered(c), "the client did not reach the level's snapshots")
    finally:
        s.stop(server)


def run_p32(s: Setup, m: Mode) -> None:
    """protocol 32 on the same content: the map into the game folder; a glTF file named for a model the client has
    is not asked for, nor its .frames; a model named only as a glTF file comes with its .frames and .eject (the
    client asks for the second sidecar after the first's download), an MD3 model with the two images it names"""
    run = "p32"
    server = m.server("server-p32", ("allow_download 1",), kc.P32_SCENE, kc.P32_MAP)
    try:
        # the level has started (a server with KPNP lists its files)
        s.check(run, server.wait_event("kpnp.manifest", LEVEL_WAIT), "the server logged no kpnp.manifest")
        root = m.client_root("client6")
        c = s.start("p32", root, (*CLIENT, "s_initsound 0", "cl_kpnp 0"), s.connect(), [])
        loaded = c.wait_for(lambda: f" ev=map.load map={kc.P32_MAP} " in c.log())
        s.check(run, loaded, "the protocol 32 client did not load the level")
        s.stop(c)
        main = c.game()
        wanted = (
            f"maps/{kc.P32_MAP}.bsp",
            kc.NEW_GLB,
            kc.NEW_FRAMES,
            kc.NEW_EJECT,
            kc.NEW_MD3,
            f"{kc.NEW_MD3_TGA}.tga",
            kc.NEW_MD3_PNG,
        )
        for rel in wanted:
            p = main / rel
            ok = p.is_file() and p.read_bytes() == s.server_files[rel]
            s.check(run, ok, f"{rel} was not downloaded into the game folder")
        for folder in (root / "main", main):
            for rel in (kc.GLB, kc.FRAMES):
                s.check(run, not (folder / rel).exists(), f"{rel} was downloaded for a model the client has")
    finally:
        s.stop(server)


def run_all(s: Setup, m: Mode) -> None:
    server = m.server("server", (), kc.SCENE if m.generated else [])
    try:
        s.check("fetch", m.manifest_ready(server), "the server logged no kpnp.manifest")
        first = run_fetch(s, m, server)
        run_again(s, m, first)
        run_resume(s, m)
        run_resume_damaged(s, m)
        run_stale_partial(s, m)
        if s.own_map:
            run_differs(s, m)
    finally:
        s.stop(server)
    run_hostile(s, m)
    if m.generated:
        run_many(s, m)
        run_p32(s, m)


# ---- the retail game ----

RETAIL_MAP = "maps/kpdm1.bsp"
RETAIL_COPY = "kpnpdl"  # the map's name on the server: one the client's paks do not hold
# a model the game names on kpdm1, a loose file of the retail game folder, and a glTF file the server has beside it,
# which it never offers
RETAIL_MODEL = "models/weapons/g_shotgun/tris.md2"
RETAIL_GLB = "models/weapons/g_shotgun/tris.glb"


def retail_setup(a: argparse.Namespace, base: Path) -> Setup | None:
    game = Path(a.game or "")
    pak = game / "main" / "Pak0.pak"
    bsp = read_from_pak(pak, RETAIL_MAP) if pak.is_file() else None
    if bsp is None or not (game / "main" / RETAIL_MODEL).is_file():
        print(f"no {RETAIL_MAP} in {pak}, or no {RETAIL_MODEL}: skipped")
        return None
    png = formats.png(16, 16, formats.checker(16, 16, (250, 180, 40), (40, 40, 200), cell=4))
    files = {f"maps/{RETAIL_COPY}.bsp": bsp, RETAIL_GLB: formats.glb_box((-14, -14, 0), (14, 14, 28), png)}
    order = [f"maps/{RETAIL_COPY}.bsp"]
    return Setup(a, base, RETAIL_COPY, files, order, RETAIL_MODEL, RETAIL_GLB, lambda _: None)


def generated_setup(a: argparse.Namespace, base: Path) -> Setup:
    files = kc.server_game(base / "content")

    def client(root: Path) -> None:
        kc.client_game(root)
        shutil.copyfile(a.game_library, root / "main" / "gamex86_64.so")
        sound = root / "main" / kc.SOUND  # under another letter case than the server's list names it
        sound.rename(sound.with_name(sound.name.upper()))

    order = [f"maps/{kc.MAP}.bsp", kc.MODEL, kc.NEW_GLB, kc.NEW_FRAMES, kc.NEW_EJECT]
    own = {kc.SOUND: kc.client_files()[kc.SOUND]}
    return Setup(a, base, kc.MAP, files, order, kc.MODEL, kc.GLB, client, own, kc.client_map())


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--generated", action="store_true", help="generated content (Linux)")
    mode.add_argument("--retail", action="store_true", help="the retail game (Windows)")
    p.add_argument("--kingpin", required=True, help="the engine program")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--sdl", help="the SDL3 library the engine loads (Windows)")
    p.add_argument("--game-library", help="the stub game library (--generated)")
    p.add_argument("--game", help="the retail game folder (--retail)")
    p.add_argument("--out", required=True, help="the programs' logs")
    a = p.parse_args()
    if a.generated and not a.game_library:
        p.error("--generated needs --game-library")
    if a.retail and not a.sdl:
        p.error("--retail needs --sdl")
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="kpnpdl-", ignore_cleanup_errors=True) as t:
        base = Path(t)
        s = retail_setup(a, base) if a.retail else generated_setup(a, base)
        if s is None:
            return SKIP
        try:
            run_all(s, Retail(s) if a.retail else Generated(s))
        finally:
            s.stop(*list(s.engines))
    if s.fails:
        print(f"kpnpdl: {len(s.fails)} checks failed (the programs' logs are in {out})")
        return 1
    print("kpnpdl: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
