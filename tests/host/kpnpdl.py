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
            and .eject, in the manifest's order, into the store, by hash, with nothing new in its game folders, and
            plays; the glTF file the server has beside the model is not offered, nor (generated) a glTF-only model
            whose original the client has installed; the server leaves the 64-byte path out and counts it; the file of
            length zero is not listed
  again     a second connection fetches nothing; after it, in the same program, a local game on the same map reads
            the client's own files again (the open lines), the sound too: no content outlives its tie
  resume    a client quit when part of the map has arrived (no partial file but the map's); the next connection
            resumes the fetch (resumed=1). Then on other folders: the partial map damaged before the next connection,
            whose fetch then fails and closes it (the map is needed), and a third that fetches the map from its start
  hostile   a server whose file changed in place after the level began (generated: the entry fails, its partial
            file is dropped), with a file above the client's total of 1 GiB (generated: skipped, never fetched), and
            with allow_download_maps 0: a client whose map is another than the server's (generated) or that has none
            (retail) is closed with reason 5 and its text
  many      (generated) a level that names 240 small sounds the client lacks: every one fetched and stored (the
            client's kpnp.files line counts in answers_waited the answers held back for the library's room; a list
            of this size does not fill it, so that count is not checked)
  p32       (generated) the same content over protocol 32 (cl_kpnp 0): the map is downloaded into the game folder as
            before; a glTF file the server names for a model the client has is not asked for, nor its .frames; a
            model named directly as a glTF file is downloaded with its .frames and .eject, and an MD3 model with the
            two images it names (one named without a type, asked as a .tga)
The logs of every program go to --out.
"""

import argparse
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
from dlloss import read_from_pak
from gen import formats

SKIP = 77  # ctest's skip code: no retail data
PORT = 27946
WAIT = 120.0  # seconds a step may take (the retail map's fetch at the connection's rate takes about a minute)
LEVEL_WAIT = 30.0  # seconds a server may take to start its level, and a fetch to reach a third of the map
HUGE_WAIT = 300.0  # the same for the server that hashes the file of 1 GiB at its level's start (sanitizer builds too)
RESUME_WAIT = 60.0  # seconds to start a client and hold a third of the map (the retail map: about 20 at the rate)
LINUX = sys.platform.startswith("linux")
STORE = ".downloads"  # the client's store, under the folder it writes to
WAITS = (
    'alias w5 "wait;wait;wait;wait;wait"\n'
    'alias w20 "w5;w5;w5;w5"\n'
    'alias w100 "w20;w20;w20;w20;w20"\n'
    'alias w1000 "w100;w100;w100;w100;w100;w100;w100;w100;w100;w100"\n'
)
SCRIPT = "kpnpdl.cfg"  # each program's script, in its game folder
# what the engine writes into a game folder of its own: its settings, the console log, the saves, the script
ENGINE_FILES = re.compile(r"^(config\.cfg|qconsole\.log|save/.*|" + re.escape(SCRIPT) + ")$")
CLIENT = ("in_script 1", "cl_maxfps 60", "r_maxfps 60", "cd_nocd 1")
KPNP = (*CLIENT, "cl_kpnp 1")  # a client of the KPNP runs; the p32 run's has cl_kpnp 0
HELD_FRAMES = 1500  # the frames a client of the "again" run plays the level before it disconnects (at cl_maxfps 60)
HELD_SECONDS = HELD_FRAMES // 60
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


class Engine:
    """a program in a folder of its own (root: its base folder, the game folder root/main): on Linux started from a
    folder beside it holding the program, the null renderer and SDL3, with its home folder beside it too; on Windows
    from root (the program writes its log beside itself). Its log file and output go to out when it stops."""

    def __init__(
        self, name: str, a: argparse.Namespace, root: Path, *, settings: tuple[str, ...], script: str, scene: list[str]
    ) -> None:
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
        # the folder the program writes to (downloads, the store): the home folder's on Linux, the base folder's here
        self.writes = self.home / ".kingpin" if LINUX else root
        (root / "main" / SCRIPT).write_text(WAITS + script)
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
            stdin=subprocess.DEVNULL,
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

    def stop(self) -> None:
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(20)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.output.close()
        (self.out / f"{self.name}.log").write_text(self.log())

    def store(self) -> Path:
        return self.writes / STORE

    def game_files(self) -> dict[str, str]:
        """every file of the program's game folders but those the engine writes itself, with its hash"""
        found = {}
        for folder in {self.root / "main", self.writes / "main"}:
            for p in sorted(folder.rglob("*")):
                rel = p.relative_to(folder).as_posix()
                if p.is_file() and not ENGINE_FILES.match(rel):
                    found[rel] = sha(p.read_bytes())
        return found


def store_path(store: Path, digest: str) -> Path:
    return store / digest[:2] / digest


def part_path(store: Path, digest: str) -> Path:
    return store / "part" / digest


@dataclass
class Setup:
    """what a mode serves and what the client has"""

    a: argparse.Namespace
    base: Path
    map: str  # the map the server plays
    local_map: str  # the map of the local game after the "again" run's connection: it names the same files
    server_files: dict[str, bytes]  # the files the checks name, as the server has them
    order: list[str]  # the files fetched, in the manifest's order
    model: str  # the model with the glTF file beside it
    glb: str  # the glTF file beside it, which a server never offers
    client_files: Callable[[Path], None]  # writes a client's own game folder
    fails: list[str] = field(default_factory=list)
    engines: list[Engine] = field(default_factory=list)

    def check(self, run: str, ok: bool, what: str) -> bool:  # noqa: FBT001
        if not ok:
            self.fails.append(f"{run}: {what}")
            print(f"FAIL {run}: {what}", flush=True)
        return ok

    def start(self, name: str, root: Path, settings: tuple[str, ...], script: str, scene: list[str]) -> Engine:
        e = Engine(name, self.a, root, settings=settings, script=script, scene=scene)
        self.engines.append(e)
        return e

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
        common = ("dedicated 1", f"port {PORT}", "public 0", "sv_kpnp 1", "deathmatch 1", "maxclients 4")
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
            f"port {PORT}",
            "deathmatch 1",
            "maxclients 4",
            "sv_kpnp 1",
        )
        script = f"map {level or self.s.map}\n" + "w1000\n" * 600  # a listen server: its script keeps it waiting
        return self.s.start(name, root, (*common, *settings), script, scene)


# ---- the runs ----


def connect(port: int = PORT) -> str:
    return f"connect 127.0.0.1:{port}\n"


def entered(c: Engine) -> bool:
    """the client reached the level's snapshots after its files"""
    return any(fields(line).get("reached") == "snapshot" for line in c.events("kpnp.level"))


def files_line(c: Engine) -> str:
    lines = c.events("kpnp.files")
    return lines[-1] if lines else ""


def wait_level(c: Engine) -> bool:
    """waits until the client has played the level (its files' event comes before), or its connection closed"""
    return c.wait_for(lambda: entered(c) or bool(c.events("kpnp.closed")))


def check_stored(s: Setup, run: str, c: Engine, rels: list[str]) -> list[tuple[int, str]]:
    """each of rels is in the client's store, by the server's hash: its (write time, name), in the order of rels"""
    stored = []
    for rel in rels:
        digest = sha(s.server_files[rel])
        p = store_path(c.store(), digest)
        if s.check(run, p.is_file(), f"{rel} is not in the store as {p.relative_to(c.writes)}"):
            s.check(run, sha(p.read_bytes()) == digest, f"the store's copy of {rel} is not the server's")
            stored.append((p.stat().st_mtime_ns, rel))
    return stored


def check_not_stored(s: Setup, run: str, c: Engine, rels: list[str], why: str) -> None:
    for rel in rels:
        data = s.server_files[rel]
        s.check(run, not store_path(c.store(), sha(data)).exists(), f"{rel} is in the store: {why}")


def run_fetch(s: Setup, m: Mode, server: Engine) -> Engine:
    """the first connection: every file fetched; returns the stopped client (its home is the next run's)"""
    run = "fetch"
    if m.generated and server.events("kpnp.manifest"):
        man = server.events("kpnp.manifest")[-1]
        s.check(run, number(man, "left_out") >= 1, f"the 64-byte path was not left out and counted: {man!r}")
    root = m.client_root("client1")
    # the sounds of the level loaded by the sound loader thread, which reads the files the level's fetch tied
    c = s.start("fetch", root, (*KPNP, "s_initsound 1"), connect(), [])
    before = c.game_files()
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    s.check(run, not c.events("kpnp.closed") or entered(c), f"closed: {c.events('kpnp.closed')[-1:]}")
    line = files_line(c)
    s.check(run, number(line, "fetched") >= len(s.order) and number(line, "failed") == 0, f"kpnp.files: {line!r}")
    stored = check_stored(s, run, c, [*s.order, *([kc.SOUND] if m.generated else [])])
    # the manifest's order: one fetch at a time, so each is written no earlier than the one before (a tie in time is
    # two small files written in one clock tick)
    times = [t for t, rel in stored if rel in s.order]
    if len(times) == len(s.order):
        s.check(run, times == sorted(times), f"not fetched in the manifest's order {s.order}")
    check_not_stored(s, run, c, [s.glb], "a server never offers a file beside a model's original")
    if m.generated:
        check_not_stored(s, run, c, [kc.FRAMES], "a server never offers a file beside a model's original")
        check_not_stored(s, run, c, [kc.OWN_GLB], "the client has an original of that model")
        check_not_stored(s, run, c, [kc.LONG], "the file under the 64-byte path was fetched")
        s.check(run, not store_path(c.store(), sha(b"")).exists(), "the file of length zero was fetched")
    s.check(run, c.game_files() == before, f"the game folders changed: {sorted(set(c.game_files()) ^ set(before))}")
    s.check(run, entered(c), "the client did not reach the level's snapshots")
    return c


def held_script() -> str:
    """the script lines that play HELD_FRAMES frames"""
    return "w1000\n" * (HELD_FRAMES // 1000) + "w100\n" * (HELD_FRAMES % 1000 // 100)


def run_again(s: Setup, m: Mode, first: Engine) -> None:
    """a second connection from the same folders fetches nothing; then a local game on the same map, in the same
    program, reads the client's own files: the map (the collision map read again) and the sound"""
    run = "again"
    root = first.root
    script = connect() + held_script() + "disconnect\n" + f"map {s.local_map}\n"
    stored = sorted(p.name for p in first.store().rglob("*") if p.is_file())
    scene = [f"sv 0 model {s.model}", *([kc.cs_sound(1, kc.SOUND)] if m.generated else [])]
    # the open lines are debug lines; the sounds are loaded on the main thread (s_async 0), which prints theirs before
    # the level's map.load event
    sound = ("s_initsound 1", "s_async 0") if m.generated else ("s_initsound 0",)
    settings = (*KPNP, "log_level debug", "deathmatch 0", *sound)
    c = s.start("again", root, settings, script, scene)
    before = c.game_files()

    def local_loaded() -> bool:
        log = c.log()
        cut = log.find(" ev=client.disconnect ")
        return cut >= 0 and f" ev=map.load map={s.local_map} " in log[cut:]

    s.check(run, c.wait_for(local_loaded, WAIT + HELD_SECONDS), "the local game did not load after the disconnect")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "fetched") == 0 and number(line, "held_store") >= len(s.order), f"kpnp.files: {line!r}")
    s.check(run, entered(c), "the client did not reach the level's snapshots")
    s.check(run, sorted(p.name for p in first.store().rglob("*") if p.is_file()) == stored, "the store changed")
    s.check(run, c.game_files() == before, "the game folders changed")
    log = c.log()
    cut = log.find(" ev=client.disconnect ")
    during, after = (log[:cut], log[cut:]) if cut >= 0 else (log, "")
    map_hash = sha(s.server_files[f"maps/{s.map}.bsp"])
    s.check(run, map_hash in during, "no open line names the store's map while connected")
    # the open lines name the file as the search found it, from the base folder: "./main/<path>"
    for rel in (f"maps/{s.local_map}.bsp", kc.SOUND) if m.generated else ():
        opened = [x for x in after.splitlines() if "FindFile: " in x and x.rstrip('"').endswith(f"/main/{rel}")]
        s.check(run, bool(opened), f"the local game did not read the client's own {rel} again")
    s.check(run, STORE not in after, f"the local game opened a file of the store ({STORE} named after the end)")


def stop_part_way(s: Setup, run: str, name: str, root: Path) -> Path:
    """a client that is stopped once a third of the map is in its partial file: the partial file. Its fetch is held to
    the connection's rate (max_download_rate), so that it takes seconds: at the rate a fetch states by default the map
    is in before a third of it could be seen. The setting is archived, so a later client in the same folders fetches at
    that rate too"""
    data = s.server_files[f"maps/{s.map}.bsp"]
    c = s.start(name, root, (*KPNP, "s_initsound 0", f"max_download_rate {kc.RATE}"), connect(), [])
    part = part_path(c.store(), sha(data))

    def third() -> bool:
        return part.is_file() and part.stat().st_size >= len(data) // 3

    s.check(run, c.wait_for(third, RESUME_WAIT), f"no partial map of {len(data) // 3} bytes or more in {STORE}/part")
    s.stop(c)
    held = part.stat().st_size if part.is_file() else 0
    s.check(run, 0 < held < len(data), f"the partial map holds {held} of {len(data)} bytes after the quit")
    return part


def run_resume(s: Setup, m: Mode) -> None:
    """a client quit with part of the map; its next connection resumes"""
    run = "resume"
    root = m.client_root("client3")
    digest = sha(s.server_files[f"maps/{s.map}.bsp"])
    part = stop_part_way(s, run, "resume1", root)
    # only the fetch that ran has a partial file: an entry answered "fetch" makes none before its first bytes
    parts = sorted(p.name for p in part.parent.iterdir()) if part.parent.is_dir() else []
    s.check(run, parts == [digest], f"{STORE}/part holds {parts}, not the map's partial file alone")
    c = s.start("resume2", root, (*KPNP, "s_initsound 0"), connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "resumed") == 1, f"kpnp.files: {line!r}")
    p = store_path(c.store(), digest)
    s.check(run, p.is_file() and sha(p.read_bytes()) == digest, "the resumed map is not the server's in the store")
    s.check(run, not part.exists(), "the partial map is still there")
    s.check(run, entered(c), "the client did not reach the level's snapshots")


def run_resume_damaged(s: Setup, m: Mode) -> None:
    """a partial map with one byte changed: the resumed fetch fails the library's check of the whole, the map is
    needed so the connection is closed, and the next connection fetches the map from its first byte"""
    run = "resume-damaged"
    root = m.client_root("client3d")
    rel = f"maps/{s.map}.bsp"
    digest = sha(s.server_files[rel])
    part = stop_part_way(s, run, "damaged1", root)
    if part.is_file():
        data = bytearray(part.read_bytes())
        data[len(data) // 2] ^= 0xFF
        part.write_bytes(bytes(data))
    c = s.start("damaged2", root, (*KPNP, "s_initsound 0"), connect(), [])
    s.check(run, c.wait_event("kpnp.closed"), "the client with the damaged partial map was not closed")
    s.stop(c)
    closed = fields(c.events("kpnp.closed")[-1]) if c.events("kpnp.closed") else {}
    s.check(run, closed.get("reason") == "file", f"kpnp.closed: {closed}")
    s.check(run, f"Download of {rel} failed" in c.log(), f"no line 'Download of {rel} failed'")
    s.check(run, not entered(c), "the client entered the level with a damaged map")
    s.check(run, not part.exists(), "the damaged partial map is still there")
    c = s.start("damaged3", root, (*KPNP, "s_initsound 0"), connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "resumed") == 0 and number(line, "fetched") >= 1, f"kpnp.files: {line!r}")
    p = store_path(c.store(), digest)
    s.check(run, p.is_file() and sha(p.read_bytes()) == digest, "the map fetched again is not the server's")
    s.check(run, entered(c), "the client did not reach the level's snapshots")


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
    c = s.start("hostile1", root, (*KPNP, "s_initsound 0"), connect(), [])
    s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
    s.stop(c)
    line = files_line(c)
    s.check(run, number(line, "failed") >= 1, f"the changed file did not fail: {line!r}")
    s.check(run, f"Download of {changed} failed" in c.log(), f"no line 'Download of {changed} failed'")
    for digest in (sha(old), sha(new)):
        s.check(run, not store_path(c.store(), digest).exists(), "the changed file is in the store")
        s.check(run, not part_path(c.store(), digest).exists(), "the changed file's partial file is kept")
    s.check(run, number(line, "skipped") >= 1, f"the file above the total was not skipped: {line!r}")
    huge = [p for p in c.store().rglob("*") if p.is_file() and p.stat().st_size > (1 << 20)]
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
        # the map is needed and not offered: generated, the client's own map is another than the server's (its hash
        # differs); retail, the client has none
        c = s.start("hostile2", m.client_root("client5"), (*KPNP, "s_initsound 0"), connect(), [])
        s.check(run, c.wait_event("kpnp.closed"), "the client without the server's map was not closed")
        s.stop(c)
        closed = fields(c.events("kpnp.closed")[-1]) if c.events("kpnp.closed") else {}
        s.check(run, closed.get("reason") == "file" and bool(closed.get("text")), f"kpnp.closed: {closed}")
        s.check(run, not entered(c), "the client without the server's map entered the level")
    finally:
        s.stop(server)


def run_many(s: Setup, m: Mode) -> None:
    """(generated) a level of 240 small sounds the client lacks, the map held: every sound fetched and stored, and the
    client's answers waited for room in the library at least once"""
    run = "many"
    server = m.server("server-many", (), kc.MANY_SCENE)
    try:
        s.check(run, m.manifest_ready(server), "the server logged no kpnp.manifest")
        root = m.client_root("client7")
        held = root / "main" / "maps" / f"{s.map}.bsp"
        held.write_bytes(s.server_files[f"maps/{s.map}.bsp"])  # the server's own copy: only the sounds are fetched
        c = s.start("many", root, (*KPNP, "s_initsound 0"), connect(), [])
        s.check(run, wait_level(c), "the client did not play the level, nor close, in time")
        s.stop(c)
        line = files_line(c)
        s.check(run, number(line, "fetched") >= len(kc.MANY) and number(line, "failed") == 0, f"kpnp.files: {line!r}")
        check_stored(s, run, c, kc.MANY)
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
        c = s.start("p32", root, (*CLIENT, "s_initsound 0", "cl_kpnp 0"), connect(), [])
        loaded = c.wait_for(lambda: f" ev=map.load map={kc.P32_MAP} " in c.log())
        s.check(run, loaded, "the protocol 32 client did not load the level")
        s.stop(c)
        main = c.writes / "main"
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
        s.check(run, not c.store().exists(), f"protocol 32 wrote to {STORE}")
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
    return Setup(a, base, RETAIL_COPY, "kpdm1", files, order, RETAIL_MODEL, RETAIL_GLB, lambda _: None)


def generated_setup(a: argparse.Namespace, base: Path) -> Setup:
    files = kc.server_game(base / "content")

    def client(root: Path) -> None:
        kc.client_game(root)
        shutil.copyfile(a.game_library, root / "main" / "gamex86_64.so")

    order = [f"maps/{kc.MAP}.bsp", kc.MODEL, kc.NEW_GLB, kc.NEW_FRAMES, kc.NEW_EJECT]
    return Setup(a, base, kc.MAP, kc.MAP, files, order, kc.MODEL, kc.GLB, client)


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
