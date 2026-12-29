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
"""play.py: plays demos and client scenes in the headless test host (kphost) and checks each one."""

import argparse
import hashlib
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

import cldiff
import clscenes
import twinstats

ALL_SKIPPED = 77  # CTest's SKIP_RETURN_CODE
# the server messages a demo holds before its first frame (qcommon/qcommon.h): the ones read here, and the frame
SVC_LAYOUT, SVC_INVENTORY, SVC_HUD, SVC_NOP = 5, 6, 7, 8
SVC_PRINT, SVC_STUFFTEXT, SVC_SERVERDATA, SVC_CONFIGSTRING, SVC_CENTERPRINT = 12, 13, 14, 15, 17
SVC_SPAWNBASELINE, SVC_FRAME = 16, 22
MAX_ITEMS = 256
CS_MODELSKINS, MAX_MODELS = 928, 256  # game/q_shared.h
GENERATED_MAP = "gen_rooms"
RECORD_FROM, RECORD_TO = 100, 400  # the frames of the closed-loop session the generated demo holds
SAY_AT = 300  # the frame at which the client says something in it: a chat line, drawn with the notify lines
REPO = Path(__file__).resolve().parents[2]
CLHASH = "clhash 1"
MSEC = 10  # the milliseconds of each frame (kphost's default; the engine's fixedtime)
PLAY_SET = f"msec={MSEC}"  # how the demos are played
# the client settings of a scene, pinned whatever their defaults: the frame loop, the update rate, prediction and
# delta compression on, no footsteps
SCENE_PROFILE = ("cl_async 0", "cl_maxfps 100", "cl_updaterate 0", "cl_predict 1", "cl_nodelta 0", "cl_footsteps 0")
# both plays of a twin: whole coordinates for protocol 32, so that the twin's origins are KPNP's (its one-byte steps add
# their error up); the spawn data uncompressed, so that the twin's sign-on prints no note of it
TWIN_SET = ("net_origin_offset 0", "net_compress 0")
# a KPNP scene's server settings: a deathmatch for two (with deathmatch 0 the server makes maxclients 1) with KPNP on
# for other machines, and TWIN_SET
KPNP_SERVER = ("deathmatch 1", "maxclients 2", "sv_kpnp 1", *TWIN_SET)
KPNP_RULES = Path(__file__).with_name("kpnp.rules")
LOCALTWIN_RULES = Path(__file__).with_name("localtwin.rules")  # the local twin's, besides kpnp.rules'
# the text of a restart: protocol 32's final message carries it (SV_FinalMessage), a KPNP connection's close does not
RESTART_PRINTS = (r'print "Server restarted\x0a"',)
# the classic scenes the local twin plays on every pull request (localtwin --pr): a walk, entities, the HUD, a map's
# door and a pause (a level change cannot be twinned: protocol 32 reconnects at it, KPNP keeps the connection)
LOCALTWIN_PR = ("player_walk", "entity_spawn_remove", "player_stats", "map_door", "casings_pause")
# the perf window of a KPNP scene's plays, in seconds: short, so that a play of a second has the server's send times
# (twinstats.py); not one of the scene's settings: it moves no hash while the console shows no info lines (the host's
# con_loglevel warn), and no KPNP scene shows them
KPNP_PERF_WINDOW = "0.1"
# a KPNP scene's own settings go into this file of the home folder, which the play runs with +exec
KPNP_CFG = "kpnp_scene.cfg"
# a scene's capture of the client's mixer (clscenes.Scene.capture): the file s_capture writes in the home folder's main
# folder, moved into the play's folder
CAPTURE = "capture.wav"
KPKT = "kpkt "  # a client-state log's line for a KPNP datagram (clrec.c)
# a client-state log's line for a server's accept (clrec.c): of protocol 32 when it is all of the line
ACCEPT = 'pkt oob "client_connect'
P32_ACCEPT = ACCEPT + '"'
CA_ACTIVE = 4  # the client state of a client in the game (client.h)
# the keys of the logs' figures that are wall-clock times or depend on them (the close lines' and perf.window's): the
# hashed logs (clrec.txt, and the server tests' svrec.txt) hold console text only as it is printed, and the host's
# console shows warnings and worse, so none of these gets there; a play whose log has one fails
WALL_CLOCK = re.compile(
    r"\b(read_us|kpnp_tick_sum_ms|send_ms|send_kpnp_sum_ms|send_p32_sum_ms|rtt_smoothed_us|paced_ms|window_stalled_ms|wall_ms)="
)
REFDIGEST = "refdigest 1"
# the null renderer's sections (tests/host/ref_null.c); the calls section depends on the compiler (the order in which it
# evaluates a call's arguments that draw random numbers), the others do not
SECTIONS = ("refdef", "ents", "dlights", "particles", "2d", "anims", "calls")
SHARED = SECTIONS[:-1]
QBSP_RULES = Path(__file__).with_name("qbsp.rules")  # what a QBSP scene's log may differ in from the scene it repeats
ENGINE_TIMEOUT = 600  # seconds a play in the engine may take
# the engine's settings for a play like kphost's: frames of MSEC milliseconds, not paced (r_maxfps 0), no sound or CD
# device, no socket, the log off the console (as kphost has it)
ENGINE_SET = (
    f"fixedtime {MSEC}",
    "r_maxfps 0",
    "s_initsound 0",
    "cd_nocd 1",
    "noudp 1",
    "con_loglevel warn",
    "logfile 2",
    "cl_demowait 0",
)


def downloaded_pak(files: dict[str, str]) -> bytes:
    """a pak file holding the text files"""
    data, entries = b"", b""
    for name, text in files.items():
        raw = text.encode()
        entries += struct.pack("<56sii", name.encode(), 12 + len(data), len(raw))
        data += raw
    return struct.pack("<4sii", b"PACK", 12 + len(data), len(entries)) + data + entries


def run_host(
    kphost: str,
    game: str,
    args: list[str],
    out: Path,
    demo: Path | None = None,
    *,
    downloaded: dict[str, str] | None = None,
    home_files: dict[str, str | bytes] | None = None,
    home_links: dict[str, str] | None = None,
) -> int:
    """runs kphost from the game folder (the engine's basedir), its output in out/console.log, with a new home folder
    (holding the demo, if one is given) in the system's temporary folder: the engine cuts its paths at 128
    characters, so a home folder in out would make what it finds depend on where out is. The home folder is moved to
    out/home after the run. downloaded: text files for a pak that arrived by download (marked as one, as the engine
    marks it). home_files: files written to the home folder's main folder (a map list, a model's .frames).
    home_links: links made in the home folder's main folder (a path there -> the link's target); the copy into out/home
    keeps them as links.
    The program's own name is "kphost" (the engine refuses longer arguments than 127
    characters, its first too)."""
    with tempfile.TemporaryDirectory(prefix="kphost-") as home:
        main = Path(home) / ".kingpin" / "main"
        if demo:
            (main / "demos").mkdir(parents=True)
            shutil.copyfile(demo, main / "demos" / demo.name)
        if home_files or downloaded or home_links:
            main.mkdir(parents=True, exist_ok=True)
        for name, data in (home_files or {}).items():
            (main / name).parent.mkdir(parents=True, exist_ok=True)
            if isinstance(data, bytes):
                (main / name).write_bytes(data)
            else:
                (main / name).write_text(data)
        for name, target in (home_links or {}).items():
            (main / name).parent.mkdir(parents=True, exist_ok=True)
            (main / name).symlink_to(target)
        if downloaded:
            (main / "pak1.pak").write_bytes(downloaded_pak(downloaded))
            (main / "pak1.pak.dl").write_text("downloaded\n")
        with (out / "console.log").open("w") as f:
            p = subprocess.run(  # noqa: S603
                ["kphost", "--home", home, *args],  # noqa: S607
                executable=kphost,
                cwd=game,
                stdout=f,
                stderr=subprocess.STDOUT,
                check=False,
            )
        shutil.rmtree(out / "home", ignore_errors=True)
        shutil.copytree(home, out / "home", symlinks=True)
        return p.returncode


# ---- the demo's own configstrings ----


def read_string(msg: bytes, pos: int) -> tuple[bytes, int]:
    end = msg.index(b"\0", pos)
    return msg[pos:end], end + 1


class DemoReader:
    """the configstrings of a demo's messages up to its first frame"""

    def __init__(self) -> None:
        self.found: dict[int, bytes] = {}
        self.loaded = False  # past the baselines: the client has loaded the map

    def message(self, msg: bytes) -> bool:
        """reads one message; true at the first frame. A message the reader cannot follow to its end (a baseline, a
        sound, a temporary entity) is left at that point."""
        i = 0
        while i < len(msg):
            cmd = msg[i]
            i += 1
            if cmd == SVC_FRAME:
                return True
            if cmd == SVC_SPAWNBASELINE:
                self.loaded = True
                break
            i = self.command(cmd, msg, i)
            if i < 0:
                break
        return False

    def command(self, cmd: int, msg: bytes, i: int) -> int:
        """reads one command at i; returns where the next one starts, -1 for a command it does not read"""
        if cmd == SVC_CONFIGSTRING:
            (index,) = struct.unpack_from("<h", msg, i)
            self.found[index], i = read_string(msg, i + 2)
            if self.loaded and CS_MODELSKINS <= index < CS_MODELSKINS + MAX_MODELS:
                i += 1  # Kingpin: a skin list sent once the client has loaded the map is followed by a name's length
        elif cmd == SVC_SERVERDATA:
            _, i = read_string(msg, i + 9)  # protocol, server count, attract loop; the game folder
            _, i = read_string(msg, i + 2)  # the player number; the level's name
        elif cmd in (SVC_STUFFTEXT, SVC_CENTERPRINT, SVC_LAYOUT):
            _, i = read_string(msg, i)
        elif cmd == SVC_PRINT:
            _, i = read_string(msg, i + 1)
        elif cmd == SVC_INVENTORY:
            i += 2 * MAX_ITEMS
        elif cmd not in (SVC_NOP, SVC_HUD):
            return -1
        return i


def demo_configstrings(demo: Path) -> dict[int, bytes]:
    """the configstrings a demo sets before its first frame (the client's once it is active)"""
    data = demo.read_bytes()
    reader = DemoReader()
    pos = 0
    while pos + 4 <= len(data):
        (size,) = struct.unpack_from("<i", data, pos)
        if size < 0 or reader.message(data[pos + 4 : pos + 4 + size]):
            break
        pos += 4 + size
    return reader.found


def quoted(s: bytes) -> str:
    """the string as the host writes it (tests/host/client.c)"""
    out = []
    for c in s:
        if c in b'"\\':
            out.append("\\" + chr(c))
        elif c < 0x20 or c > 0x7E:  # noqa: PLR2004
            out.append(f"\\x{c:02x}")
        else:
            out.append(chr(c))
    return '"' + "".join(out) + '"'


def configstring_lines(found: dict[int, bytes]) -> list[str]:
    return [f"cs {i} {quoted(s)}" for i, s in sorted(found.items()) if s]


# ---- the renderer digest ----


@dataclass
class Digest:
    """a refdigest file (tests/host/ref_null.c): each frame's world count and section hashes, and from them the hash
    of each section over the frames from the first that draws the world. Before it the client loads, and the console
    it draws blinks its cursor on the system's clock (client/console.c), which no run repeats."""

    frames: list[tuple[int, dict[str, str]]] = field(default_factory=list)
    first: int = 0  # the first frame that draws the world (1-based; 0: none)
    hashes: dict[str, str] = field(default_factory=dict)

    def line(self) -> str:
        """the hash file's digest line"""
        sections = " ".join(f"{s}={self.hashes[s]}" for s in SHARED)
        return f"digest frames={len(self.frames)} from={self.first} {sections}"


def read_digest(path: Path) -> Digest:
    lines = path.read_text().splitlines()
    if not lines or lines[0] != REFDIGEST:
        msg = f"{path}: not a renderer digest ({REFDIGEST!r} expected)"
        raise SystemExit(msg)
    d = Digest()
    for line in lines[1:]:
        tokens = dict(t.split("=", 1) for t in line.split()[2:])
        d.frames.append((int(tokens.pop("world")), tokens))
    d.first = next((i + 1 for i, (world, _) in enumerate(d.frames) if world), 0)
    drawn = d.frames[d.first - 1 :] if d.first else []
    d.hashes = {s: cldiff.sha_lines([t[s] for _, t in drawn], 16) for s in SECTIONS}
    return d


def differing_frames(a: Digest, b: Digest) -> dict[str, list[int]]:
    """the frames (counted from 1) in which each section of two digests differs"""
    return {
        s: [i + 1 for i, (x, y) in enumerate(zip(a.frames, b.frames, strict=False)) if x[1][s] != y[1][s]]
        for s in SECTIONS
    }


def same_drawn(a: Digest, b: Digest) -> bool:
    """two digests have the same frames and the same sections from the first frame that draws the world"""
    if len(a.frames) != len(b.frames) or a.first != b.first:
        return False
    return not any(f >= a.first for frames in differing_frames(a, b).values() for f in frames)


# ---- the hash files ----


@dataclass
class Hashes:
    """where a play's hash files are, and how they are used"""

    folder: Path
    generated: bool  # a recording made by the host: one other than the hash file's fails (a retail one is skipped)
    bless: bool = False


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def content_line(game: str, generated: bool) -> str:  # noqa: FBT001
    """the data a play is good for: the generated content, or the Kingpin 1.21 pak0.pak"""
    if generated:
        return "content generated"
    main = Path(game) / "main"
    paks = [p for p in main.iterdir() if p.name.lower() == "pak0.pak"] if main.is_dir() else []
    return f"data pak0.pak sha256={sha256_file(paks[0]) if paks else 'missing'}"


def reference_line(host: str) -> str:
    """the preset of the first bless (the host line's compiler): explain builds the reference with it"""
    cc = dict(t.split("=", 1) for t in host.split()[1:] if "=" in t).get("cc", "gcc")
    return f"reference preset=linux-{cc}"


def environment(host: str) -> str:
    """a host or raw line's os, arch and cc: what a raw line is good for"""
    return " ".join(t for t in host.split()[1:] if t.split("=")[0] in ("os", "arch", "cc"))


def hash_lines(
    log: cldiff.Log, digest: Digest, recording: Path, content: str, play_set: str, *, capture: Path | None = None
) -> dict[str, str]:
    """a play's hash file lines by their first word ("raw" is the environment's); a capture line when the play wrote
    one (a scene's capture)"""
    h = cldiff.state_hashes(log)
    lines = {
        "recording": f"recording sha256={sha256_file(recording)}",
        "content": content,
        "set": f"set {play_set}",
        "state": f"state frames={h['frames']} q={h['q']} ev={h['ev']} blocks={h['blocks']}",
        "digest": digest.line(),
        "raw": f"raw {environment(log.host)} ticks={h['ticks']} calls={digest.hashes['calls']}",
    }
    if capture is not None and capture.is_file():
        lines["capture"] = f"capture sha256={sha256_file(capture)}"
    return lines


def first_block(a: str, b: str) -> str:
    """where two state lines' blocks first differ"""
    ba = dict(t.split("=", 1) for t in a.split()[1:]).get("blocks", "")
    bb = dict(t.split("=", 1) for t in b.split()[1:]).get("blocks", "")
    for i in range(0, max(len(ba), len(bb)), 4):
        if ba[i : i + 4] != bb[i : i + 4]:
            return f"; the first difference is in frames {i // 4 * cldiff.BLOCK + 1}..{(i // 4 + 1) * cldiff.BLOCK}"
    return ""


def line_kind(line: str) -> str:
    """a hash file line's kind: its first word, "content" for a data line"""
    word = line.split(" ", 1)[0]
    return "content" if word == "data" else word


def compare_hashes(held: dict[str, str], new: dict[str, str], *, generated: bool) -> str:
    """the first difference between a hash file's lines and a play's ("skip: ..." when the play is not of the
    recording or the data the hash file is for), or nothing"""
    for key in ("recording", "content"):
        if held.get(key) != new[key]:
            what = f"the {key} differs from the hash file's ({held.get(key)}; this play: {new[key]})"
            return what if generated else "skip: " + what
    if held.get("set") != new["set"]:
        return f"played with {new['set']}, the hash file with {held.get('set')}"
    if held.get("state") != new["state"]:
        return f"the state differs: {held.get('state')} in the hash file, {new['state']} now" + first_block(
            held.get("state", ""), new["state"]
        )
    if held.get("digest") != new["digest"]:
        return f"the renderer digest differs: {held.get('digest')} in the hash file, {new['digest']} now"
    if held.get("capture") != new.get("capture"):
        return f"the mixer's capture differs: {held.get('capture')} in the hash file, {new.get('capture')} now"
    return ""


def check_hashes(name: str, play: Path, recording: Path, game: str, hashes: Hashes, *, play_set: str = PLAY_SET) -> str:
    """checks (or blesses) a play's log against its hash file; returns "ok", "skip" or a failure. The recording is
    the demo, or the scene file."""
    log = cldiff.read_log(play / "clrec.txt")
    new = hash_lines(
        log,
        read_digest(play / "digest.txt"),
        recording,
        content_line(game, hashes.generated),
        play_set,
        capture=play / CAPTURE,
    )
    path = hashes.folder / f"{name}.clhash"
    old = path.read_text().splitlines() if path.is_file() else []
    if old and old[0] != CLHASH:
        return f"{path} is not a {CLHASH} file"
    held = {line_kind(line): line for line in old[1:] if not line.startswith("raw ")}
    raws = [line for line in old if line.startswith("raw ")]
    mine = next((r for r in raws if environment(r) == environment(new["raw"])), None)

    if hashes.bless:
        kept = all(held.get(k) == new.get(k) for k in ("state", "digest", "capture"))
        others = [r for r in raws if environment(r) != environment(new["raw"])] if kept else []
        reference = held.get("reference", reference_line(log.host))
        body = [CLHASH, new["recording"], new["content"], reference, new["set"], new["state"], new["digest"]]
        body += [new["capture"]] if "capture" in new else []
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("\n".join([*body, *sorted([*others, new["raw"]])]) + "\n")
        return "ok"
    if not old:
        what = f"no hash file {path} (bless it with --bless)"
        return what if hashes.generated else "skip: " + what
    differs = compare_hashes(held, new, generated=hashes.generated)
    if differs:
        return differs
    if mine and mine != new["raw"]:
        return f"the ticks or the renderer calls differ: {mine} in the hash file, {new['raw']} now"
    return "ok" if mine else f"ok (no raw line for {environment(log.host)} in the hash file)"


# ---- checking a demo ----


def play_demo(kphost: str, game: str, demo: Path, play: Path) -> int:
    """one play of the demo in a new home folder: the digest, the configstrings and the client-state log"""
    play.mkdir(parents=True, exist_ok=True)
    args = ["--demo", demo.name, "--configstrings", str((play / "configstrings.txt").resolve())]
    args += ["--clrec", str((play / "clrec.txt").resolve()), "+set", "null_digest", "digest.txt"]
    args += ["+set", "cl_kpnp", "0"]  # a demo of the original protocol, as it was recorded
    code = run_host(kphost, game, args, play, demo)
    written = play / "home" / ".kingpin" / "main" / "digest.txt"
    if written.is_file():
        written.replace(play / "digest.txt")
    return code


def same_plays(name: str, plays: list[Path]) -> bool:
    """the two plays gave the same digest and the same client-state log, and the same capture when they wrote one"""
    captured = any((p / CAPTURE).is_file() for p in plays)
    for f in ("digest.txt", "clrec.txt", *((CAPTURE,) if captured else ())):
        if not all((p / f).is_file() for p in plays) or (plays[0] / f).read_bytes() != (plays[1] / f).read_bytes():
            print(f"{name}: FAIL: the two plays give different {f} ({plays[0]}, {plays[1]})")
            if f == "clrec.txt":
                out: list[str] = []
                logs = [cldiff.read_log(p / f) for p in plays]
                cldiff.report(logs[0], logs[1], [], 10, out)
                print("\n".join("  " + line for line in out))
            return False
    return True


def check_demo(kphost: str, game: str, demo: Path, out: Path, hashes: Hashes | None) -> str:
    """plays the demo twice, each time in a new home folder: it must play to its end both times with the same digest
    and client-state log, the client's configstrings once it is active must be those the demo starts with, and the
    log's hashes must be its hash file's. Returns "ok", "skip" or "fail"."""
    plays = []
    for n in (1, 2):
        play = out / f"play{n}"
        code = play_demo(kphost, game, demo, play)
        if code:
            print(f"{demo.name}: FAIL: play {n} ended with {code} (see {play / 'console.log'})")
            return "fail"
        plays.append(play)
    if not same_plays(demo.name, plays):
        return "fail"

    held = (plays[0] / "configstrings.txt").read_text().splitlines()
    expected = configstring_lines(demo_configstrings(demo))
    if held != expected:
        missing = sorted(set(expected) - set(held))
        extra = sorted(set(held) - set(expected))
        print(f"{demo.name}: FAIL: the client's configstrings differ: {len(missing)} missing, {len(extra)} other")
        for line in missing[:10]:
            print(f"  demo:   {line}")
        for line in extra[:10]:
            print(f"  client: {line}")
        return "fail"

    result = check_hashes(demo.stem, plays[0], demo, game, hashes) if hashes else "ok"
    if result.startswith("skip"):
        print(f"{demo.name}: skipped: {result[6:]}")
        return "skip"
    if not result.startswith("ok"):
        print(f"{demo.name}: FAIL: {result}")
        print(f"  play.py explain --kphost KPHOST --game DIR --demo {demo} --hashes {hashes.folder if hashes else ''}")
        return "fail"
    frames = len((plays[0] / "digest.txt").read_text().splitlines()) - 1
    blessed = " (blessed)" if hashes and hashes.bless else ""
    print(
        f"{demo.name}: {result}{blessed}: played to its end twice, {frames} frames, same digest and log, "
        f"the demo's {len(held)} configstrings"
    )
    return "ok"


def cmd_generated(a: argparse.Namespace) -> int:
    """records a demo in a closed-loop session on the generated content (the stub game's server, the client connected
    through the packet queue), then checks it"""
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    rec = out / "record"
    rec.mkdir(parents=True)
    args = ["--at", str(RECORD_FROM), "record generated", "--at", str(SAY_AT), "say hello from the generated demo"]
    args += ["--at", str(RECORD_TO), "stop", "--at", str(RECORD_TO + 1), "quit"]
    args += ["+set", "cl_kpnp", "0", "+map", GENERATED_MAP]  # a demo of the original protocol
    code = run_host(a.kphost, a.game, args, rec)
    demo = rec / "home" / ".kingpin" / "main" / "demos" / "generated.dm2"
    if code or not demo.is_file():
        print(f"recording: FAIL: kphost ended with {code}, demo {'written' if demo.is_file() else 'missing'}")
        return 1
    hashes = Hashes(Path(a.hashes), generated=True, bless=a.bless) if a.hashes else None
    return 0 if check_demo(a.kphost, a.game, demo, out / "play", hashes) == "ok" else 1


def cmd_demos(a: argparse.Namespace) -> int:
    """checks every demo of a folder on a game folder; skipped without either"""
    if not a.game or not a.demos:
        print("skipped: no game folder (KP_GAME_DIR) or no demo folder (KP_DEMO_DIR)")
        return ALL_SKIPPED
    demos = sorted(Path(a.demos).glob("*.dm2"))
    if not demos:
        print(f"skipped: no .dm2 files in {a.demos}")
        return ALL_SKIPPED
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    hashes = Hashes(Path(a.hashes), generated=False, bless=a.bless) if a.hashes else None
    results = {d.name: check_demo(a.kphost, a.game, d, out / d.stem, hashes) for d in demos}
    failed = [n for n, r in results.items() if r == "fail"]
    skipped = [n for n, r in results.items() if r == "skip"]
    print(
        f"{len(demos) - len(failed) - len(skipped)} of {len(demos)} demos passed, {len(skipped)} skipped"
        + (f"; failed: {' '.join(failed)}" if failed else "")
    )
    if failed:
        return 1
    return ALL_SKIPPED if len(skipped) == len(demos) else 0


# ---- the client scenes ----


def write_scene(name: str, folder: Path) -> Path:
    """the scene's file (clscenes.py), written into folder"""
    path = folder / f"{name}.txt"
    folder.mkdir(parents=True, exist_ok=True)
    path.write_text(clscenes.SCENES[name]().text(), newline="\n")
    return path


def scene_settings(sc: clscenes.Scene, *, twin: bool = False) -> tuple[str, ...]:
    """the settings a scene is played with: the scene profile, and for a KPNP scene the server's (with the scene's own
    after them) and the client's. The twin of a KPNP scene is played over protocol 32 with the same settings but
    cl_kpnp 0."""
    if not sc.kpnp:
        return SCENE_PROFILE
    return (*SCENE_PROFILE, *KPNP_SERVER, *sc.settings, f"cl_kpnp {0 if twin else 1}")


def scene_set(sc: clscenes.Scene) -> str:
    """the hash file's set line of a scene: the frame time and the hash of its settings"""
    profile = hashlib.sha256(chr(10).join(scene_settings(sc)).encode()).hexdigest()[:16]
    return f"msec={MSEC} profile={profile}"


def play_scene(
    kphost: str,
    game: str,
    scene: Path,
    play: Path,
    *,
    twin: bool = False,
    extra: list[str] | None = None,
    home_files: dict[str, str | bytes] | None = None,
) -> tuple[int, float]:
    """one play of the scene in a new home folder with its settings (scene_settings): the digest and the client-state
    log; the exit code and the seconds it took. extra: more command line arguments; home_files: more files for the home
    folder's main folder, besides the scene's"""
    play.mkdir(parents=True, exist_ok=True)
    sc = clscenes.SCENES[scene.stem]()
    args = ["--scene", str(scene.resolve()), "--clrec", str((play / "clrec.txt").resolve())]
    args += ["+set", "null_digest", "digest.txt"]
    settings = scene_settings(sc, twin=twin)
    for setting in settings[: len(SCENE_PROFILE)]:
        args += ["+set", *setting.split()]
    if not sc.kpnp:
        args += ["+set", "cl_kpnp", "0"]  # the original protocol, which a client without the setting no longer asks for
    files: dict[str, str | bytes] = {**sc.home_files, **(home_files or {})}
    if sc.kpnp:
        kpnp = (*settings[len(SCENE_PROFILE) :], f"perf_window {KPNP_PERF_WINDOW}")
        files[KPNP_CFG] = "".join(f"set {setting}\n" for setting in kpnp)
        args += ["+exec", KPNP_CFG]
    if sc.capture and not twin:
        args += ["+set", "s_capture", CAPTURE]
    args += extra or []
    start = time.monotonic()
    code = run_host(kphost, game, args, play, downloaded=sc.downloaded, home_files=files, home_links=sc.home_links)
    seconds = time.monotonic() - start
    for name in ("digest.txt", CAPTURE):
        written = play / "home" / ".kingpin" / "main" / name
        if written.is_file():
            written.replace(play / name)
    errors = [line for line in (play / "console.log").read_text(errors="replace").splitlines() if "Game Error" in line]
    if errors and not code:
        print(f"{scene.stem}: {errors[0]}")
        code = 1
    return code, seconds


# ---- the KPNP scenes: the connection was KPNP, and what protocol 32 shows of the same scene ----


def has_kpkt(play: Path) -> bool:
    """the play's client-state log holds a kpkt line: the client spoke KPNP"""
    return any(x.startswith(KPKT) for x in (play / "clrec.txt").read_text(errors="replace").splitlines())


def no_kpnp(play: Path) -> bool:
    """a play with cl_kpnp 1 spoke no KPNP and logged no KPNP event: the engine has no libkpnp"""
    return not has_kpkt(play) and not any(" ev=kpnp." in x for x in twinstats.log_lines(play / "home") or [])


def netchan_datagram(line: str) -> bool:
    """a client-state log's line of a sequenced netchan datagram the client took or sent (protocol 32 was spoken; one
    the netchan refused, a KPNP datagram after the connection closed, was not)"""
    sequenced = line.startswith(("pkt ", "out ")) and not line.startswith(("pkt oob ", "out oob "))
    return sequenced and " refused=1" not in line


def kpnp_problem(play: Path, *, kpnp: bool, p32_accepts: int = 0) -> str:
    """what is wrong with a play's log of a KPNP scene: it must hold a kpkt line, so that the connection really was
    KPNP, and a netchan datagram only on a connection the server accepted over protocol 32, of which it holds
    p32_accepts; its twin's log must hold no kpkt line; "" when nothing"""
    lines = (play / "clrec.txt").read_text(errors="replace").splitlines()
    has = any(x.startswith(KPKT) for x in lines)
    if not kpnp:
        return "the log of the protocol 32 twin holds a kpkt line" if has else ""
    if not has:
        return "the log holds no kpkt line: the connection was not KPNP"
    accepts, p32 = 0, False
    for x in lines:
        if x.startswith(ACCEPT):
            p32 = x == P32_ACCEPT
            accepts += p32
        elif not p32 and netchan_datagram(x):
            return f"the log holds a netchan datagram outside a protocol 32 connection, {x!r}: protocol 32 was spoken"
    return f"the log holds {accepts} protocol 32 accepts, not {p32_accepts}" if accepts != p32_accepts else ""


def compare_twin(
    name: str, kpnp: Path, twin: Path, limit: int, *, strict: bool = True, more: Path | None = None
) -> bool:
    """the log of the KPNP play against its protocol 32 twin's, with kpnp.rules (and the rules of more): true when
    every difference is one the rules allow (cldiff.py's verdicts SAME, TINY and EXPECTED), or when strict is false, in
    which case the differences are shown and nothing fails"""
    logs = [cldiff.read_log(p / "clrec.txt") for p in (twin, kpnp)]
    out: list[str] = []
    rules = cldiff.read_rules(KPNP_RULES) + (cldiff.read_rules(more) if more else [])
    verdict = cldiff.report(logs[0], logs[1], rules, limit, out)
    if verdict in ("SAME", "TINY", "EXPECTED"):
        return True
    what = "FAIL" if strict else "note, not failed"
    print(f"{name}: {what}: the log differs from its protocol 32 twin's ({verdict}; A is the twin, B the KPNP play)")
    print("\n".join("  " + line for line in out))
    return not strict


def console_problem(scene: clscenes.Scene, play: Path) -> str:
    """what the play's console output lacks of the scene's prints, or holds of its never text; "" when nothing"""
    lines = (play / "console.log").read_text(errors="replace").splitlines()
    missing = [p for p in scene.prints if p not in lines]
    if missing:
        return f"the console does not show {missing[0]!r}"
    found = [line for line in lines for text in scene.never if text in line]
    return f"the console shows {found[0]!r}" if found else ""


def frame_problem(scene: clscenes.Scene, play: Path) -> str:
    """the first frame line of the play's client-state log that lacks the scene's frame text; "" when none does"""
    if not scene.frame_text:
        return ""
    frames = [x for x in (play / "clrec.txt").read_text().splitlines() if x.startswith("frame ")]
    if not frames:
        return "the client-state log holds no frame line"
    short = [x for x in frames if scene.frame_text not in x]
    return f"a frame line lacks {scene.frame_text!r}: {short[0][:100]!r}" if short else ""


def wall_clock_problem(log: Path) -> str:
    """the first line of a hashed log (a client-state log, or the server tests' svrec.txt) that holds a wall-clock
    figure; "" when none"""
    wall = next((x for x in log.read_text(errors="replace").splitlines() if WALL_CLOCK.search(x)), "")
    return f"the log that is hashed holds a wall-clock figure, {wall[:100]!r}" if wall else ""


def log_problem(sc: clscenes.Scene, play: Path) -> str:
    """what the play's structured log (last-run.log) lacks of the scene's lines, or holds of its never lines or counts;
    "" when nothing"""
    if not (sc.log or sc.log_never or sc.log_count):
        return ""
    lines = twinstats.log_lines(play / "home")
    if lines is None:
        return f"the play left no {twinstats.LOG}"
    for pattern in sc.log:
        if not any(re.search(pattern, x) for x in lines):
            return f"no event of the log matches {pattern!r}"
    for pattern in sc.log_never:
        hit = next((x for x in lines if re.search(pattern, x)), "")
        if hit:
            return f"an event of the log matches {pattern!r}: {hit[:200]!r}"
    for pattern, count in sc.log_count.items():
        n = sum(1 for x in lines if re.search(pattern, x))
        if n != count:
            return f"{n} events of the log match {pattern!r}, not {count}"
    return ""


HUDSTAT = re.compile(r" hudstat=(\d+),(\d+),(\d+)(?: |$)")


def hudstat_ticks(clrec: Path) -> list[re.Match[str] | None]:
    """each tick line of a client-state log: the match of its hudstat=<stat>,<value>,<level>, or None without one"""
    return [HUDSTAT.search(x) for x in clrec.read_text(errors="replace").splitlines() if x.startswith("tick ")]


def hudstat_problem(sc: clscenes.Scene, play: Path) -> str:
    """what the tick lines' hudstat=<stat>,<value>,<level> lack of the scene's hudstat checks: the number of runs of
    consecutive ticks that hold it, whether the last tick does, the stat it names, the picture of level 0 (value minus
    level) the same in every one, and the number of different levels; "" when nothing"""
    if sc.hudstat_runs < 0:
        return ""
    ticks = hudstat_ticks(play / "clrec.txt")
    runs = sum(1 for i, m in enumerate(ticks) if m and (i == 0 or not ticks[i - 1]))
    seen = [tuple(int(g) for g in m.groups()) for m in ticks if m]
    levels = {level for _, _, level in seen}
    if runs != sc.hudstat_runs or bool(ticks and ticks[-1]) != sc.hudstat_end:
        return f"the ticks hold hudstat= in {runs} runs, the last tick {'holds' if ticks and ticks[-1] else 'lacks'} it"
    if any(stat != sc.hudstat_stat for stat, _, _ in seen) or len({value - level for _, value, level in seen}) > 1:
        return "a hudstat= names another stat than the scene's, or the pictures do not all start from the same image"
    return (
        f"hudstat= shows {len(levels)} levels, fewer than {sc.hudstat_levels}"
        if len(levels) < sc.hudstat_levels
        else ""
    )


def state_problem(sc: clscenes.Scene, play: Path) -> str:
    """the first of the scene's state texts no line of the play's client-state log holds, or its first line that holds
    a state_never text; "" when neither"""
    if not (sc.state or sc.state_never):
        return ""
    lines = (play / "clrec.txt").read_text(errors="replace").splitlines()
    missing = [t for t in sc.state if not any(t in line for line in lines)]
    if missing:
        return f"no line of the client-state log holds {missing[0]!r}"
    found = [line for line in lines for t in sc.state_never if t in line]
    return f"the client-state log holds {found[0][:140]!r}" if found else ""


def once_problem(sc: clscenes.Scene, play: Path) -> str:
    """the first console line of the scene's once list that does not appear exactly once; "" when none"""
    if not sc.once:
        return ""
    lines = (play / "console.log").read_text(errors="replace").splitlines()
    for text in sc.once:
        n = lines.count(text)
        if n != 1:
            return f"the console shows {text!r} {n} times, not once"
    return ""


def frame_ends_problem(sc: clscenes.Scene, play: Path) -> str:
    """the last frame line of the client-state log lacks the scene's last_frame_text, or its gap check fails (see
    gap_problem); "" when nothing"""
    if not (sc.last_frame_text or sc.gap_ticks):
        return ""
    lines = (play / "clrec.txt").read_text(errors="replace").splitlines()
    frames = [x for x in lines if x.startswith("frame ")]
    if sc.last_frame_text and (not frames or sc.last_frame_text not in frames[-1]):
        return f"the last frame line lacks {sc.last_frame_text!r}: {frames[-1][:100] if frames else ''!r}"
    return gap_problem(sc.gap_ticks, lines) if sc.gap_ticks else ""


def gap_problem(gap_ticks: int, lines: list[str]) -> str:
    """the client-state log's longest stretch without a frame line (lines) is shorter than gap_ticks or has a tick that
    is not in the game or draws no entity; "" when not"""
    best: list[str] = []
    run: list[str] | None = None  # the ticks since the last frame line (none before the first)
    for line in lines:
        if line.startswith("frame "):
            if run is not None and len(run) > len(best):
                best = run
            run = []
        elif line.startswith("tick ") and run is not None:
            run.append(line)
    if len(best) < gap_ticks:
        return f"the longest stretch between two frame lines is {len(best)} ticks, fewer than {gap_ticks}"
    for tick in best:
        words = dict(w.split("=", 1) for w in tick.split() if "=" in w)
        if words.get("state") != str(CA_ACTIVE) or words.get("ents", "-") == "-":
            return f"a tick between two frame lines is not in the game with entities drawn: {tick[:140]!r}"
    return ""


def scene_checks_problem(sc: clscenes.Scene, play: Path) -> str:
    """what a play lacks of the scene's log, once, frame-end, status-bar stat and client-state checks; "" when nothing
    (or the scene has none)"""
    return (
        log_problem(sc, play)
        or once_problem(sc, play)
        or frame_ends_problem(sc, play)
        or hudstat_problem(sc, play)
        or state_problem(sc, play)
    )


def check_like(a: argparse.Namespace, name: str, like: str, play: Path, out: Path) -> bool:
    """plays the scene a QBSP scene repeats on the IBSP map and compares the two: the logs may differ only as
    qbsp.rules allows (cldiff.py's verdicts SAME, TINY and EXPECTED), and the digests in no frame outside the calls
    section, but for the 2D section before the first frame that draws the world (the console, which shows the level's
    name the client prints)"""
    code, _ = play_scene(a.kphost, a.game, write_scene(like, out), out)
    if code:
        print(f"{name}: FAIL: {like}, the scene it repeats, ended with {code} (see {out / 'console.log'})")
        return False
    logs = [cldiff.read_log(p / "clrec.txt") for p in (out, play)]
    lines: list[str] = []
    verdict = cldiff.report(logs[0], logs[1], cldiff.read_rules(QBSP_RULES), a.limit, lines)
    if verdict not in ("SAME", "TINY", "EXPECTED"):
        print(f"{name}: FAIL: the log differs from {like}'s ({verdict}; A is {like}, B {name})")
        print("\n".join("  " + line for line in lines))
        return False
    digests = [read_digest(p / "digest.txt") for p in (out, play)]
    world = digests[0].first  # the first frame that draws the world
    differ = {
        s: kept
        for s, f in differing_frames(*digests).items()
        if s != "calls" and (kept := [n for n in f if s != "2d" or n >= world])
    }
    if len(digests[0].frames) != len(digests[1].frames) or differ:
        print(f"{name}: FAIL: the digest differs from {like}'s: {differ or 'in its number of frames'}")
        return False
    return True


def show_twin_numbers(name: str, kpnp: Path, twin: Path, *, write: bool) -> None:
    """prints the numbers of a KPNP scene's play and its twin (twinstats.py), with write also into the scene's folder
    (the twin's parent). Reported, never checked: a table that cannot be made fails nothing"""
    try:
        lines = twinstats.report(name, twin.parent, kpnp, twin) if write else twinstats.table(name, twin, kpnp)
    except (OSError, ValueError, KeyError) as err:
        print(f"{name}: the twin's numbers were not reported: {err!r}")
        return
    print("\n".join(lines))


def check_twin(a: argparse.Namespace, name: str, scene: Path, kpnp: Path, twin: Path, *, strict: bool = True) -> bool:
    """plays a KPNP scene over protocol 32 (its twin: the same settings with cl_kpnp 0) and compares the two logs (with
    strict false, the differences are only shown); the numbers of the two plays are reported (twinstats.py), not
    checked"""
    code, _ = play_scene(a.kphost, a.game, scene, twin, twin=True)
    if code:
        print(f"{name}: FAIL: the protocol 32 twin ended with {code} (see {twin / 'console.log'})")
        return False
    problem = wall_clock_problem(twin / "clrec.txt") or kpnp_problem(twin, kpnp=False)
    if problem:
        print(f"{name}: FAIL: {problem} (see {twin / 'clrec.txt'})")
        return False
    same = compare_twin(name, kpnp, twin, a.limit, strict=strict)
    show_twin_numbers(name, kpnp, twin, write=True)
    return same


def checked_play(a: argparse.Namespace, name: str, scene: Path, play: Path) -> float | None:
    """one play of a scene: the seconds it took, or None (with the failure printed) when it ended with an error, its
    console lacks a line of the scene's prints or holds its never text, a frame line lacks its frame text, the hashed
    log holds a wall-clock figure, a KPNP scene's connection was not KPNP, or the play fails the scene's log, once or
    frame-end checks"""
    sc = clscenes.SCENES[name]()
    code, seconds = play_scene(a.kphost, a.game, scene, play)
    if code:
        print(f"{name}: FAIL: {play.name} ended with {code} (see {play / 'console.log'})")
        return None
    problem = console_problem(sc, play) or frame_problem(sc, play)
    if not problem and sc.capture and not (play / CAPTURE).is_file():
        problem = "the play wrote no capture"
    if problem:
        print(f"{name}: FAIL: {play.name}: {problem} (see {play / 'console.log'})")
        return None
    problem = wall_clock_problem(play / "clrec.txt") or (
        kpnp_problem(play, kpnp=True, p32_accepts=sc.p32_accepts) if sc.kpnp else ""
    )
    if problem:
        print(f"{name}: FAIL: {play.name}: {problem} (see {play / 'clrec.txt'})")
        return None
    problem = scene_checks_problem(sc, play)
    if problem:
        print(f"{name}: FAIL: {play.name}: {problem} (see {play})")
        return None
    return seconds


def check_scene(a: argparse.Namespace, name: str, out: Path, hashes: Hashes | None) -> str:
    """plays the scene twice, each time in a new home folder: both plays must end without an error, show the scene's
    prints and none of its never text, and give the same digest and client-state log, and the log's hashes must be
    its hash file's. A KPNP scene's logs must hold a kpkt line, and its log is compared with its protocol 32 twin's.
    Returns "ok" or "fail"."""
    scene = write_scene(name, out)
    sc = clscenes.SCENES[name]()
    plays, times = [], []
    for n in (1, 2):
        play = out / f"play{n}"
        seconds = checked_play(a, name, scene, play)
        if seconds is None:
            return "fail"
        plays.append(play)
        times.append(seconds)
    if not same_plays(name, plays) or (sc.like and not check_like(a, name, sc.like, plays[0], out / "like")):
        return "fail"
    if sc.kpnp and sc.twin and not check_twin(a, name, scene, plays[0], out / "twin", strict=not sc.report_twin):
        return "fail"
    result = check_hashes(name, plays[0], scene, a.game, hashes, play_set=scene_set(sc)) if hashes else "ok"
    if not result.startswith("ok"):
        print(f"{name}: FAIL: {result}")
        print(f"  play.py explain --kphost KPHOST --game DIR --scene {name} --hashes {a.hashes} --out DIR")
        return "fail"
    slow = [t for t in times if a.max_seconds and t > a.max_seconds]
    took = f"{max(times):.2f} s"
    if slow:
        print(f"{name}: FAIL: a play took {took}, more than {a.max_seconds} s")
        return "fail"
    frames = len((plays[0] / "digest.txt").read_text().splitlines()) - 1
    blessed = " (blessed)" if hashes and hashes.bless else ""
    print(f"{name}: {result}{blessed}: played twice, {frames} frames, same digest and log, {took} at most")
    return "ok"


def missing_link(name: str) -> bool:
    """true, with a skip line, when a link the scene makes in its home folder has a target the system does not have"""
    missing = [t for t in clscenes.SCENES[name]().home_links.values() if not Path(t).exists()]
    if missing:
        print(f"{name}: skip: the target of a link of its home folder, {missing[0]}, does not exist")
    return bool(missing)


def cmd_scenes(a: argparse.Namespace) -> int:
    """checks the client scenes (all, or those of --only); with --explain, a failed one is explained at once. Exits
    with 77 when every scene was skipped"""
    names = a.only.split(",") if a.only else list(clscenes.SCENES)
    unknown = [n for n in names if n not in clscenes.SCENES]
    if unknown:
        print(f"no such scene: {' '.join(unknown)}")
        return 2
    a.kphost = str(Path(a.kphost).resolve())  # it runs from the game folder
    out = Path(a.out)
    hashes = Hashes(Path(a.hashes), generated=True, bless=a.bless) if a.hashes else None
    failed, skipped = [], []
    for name in names:
        shutil.rmtree(out / name, ignore_errors=True)
        result = "skip" if missing_link(name) else check_scene(a, name, out / name, hashes)
        if result == "skip":
            skipped.append(name)
        elif result == "fail":
            failed.append(name)
            if a.explain and hashes and (hashes.folder / f"{name}.clhash").is_file():
                explain_scene(a, name, out / "explain" / name)
    print(
        f"{len(names) - len(failed) - len(skipped)} of {len(names)} scenes passed, {len(skipped)} skipped"
        + (f"; failed: {' '.join(failed)}" if failed else "")
    )
    if failed:
        return 1
    return ALL_SKIPPED if len(skipped) == len(names) else 0


def cmd_twins(a: argparse.Namespace) -> int:
    """prints the numbers of each KPNP scene's play and its twin that a run of the scenes left in --out
    (twinstats.py)"""
    out = Path(a.out)
    names = [n for n in clscenes.SCENES if (out / n / "play1").is_dir() and (out / n / "twin").is_dir()]
    for name in names:
        show_twin_numbers(name, out / name / "play1", out / name / "twin", write=False)
    if not names:
        print(f"no KPNP scene's twin in {out}")
    return 0


# ---- the local twin: a classic scene in its local game over protocol 32 and over KPNP ----


def local_twin_names(a: argparse.Namespace) -> list[str]:
    """the scenes the local twin plays: those of --only, LOCALTWIN_PR with --pr, else every classic scene that can be
    twinned"""
    if a.only:
        return str(a.only).split(",")
    if a.pr:
        return list(LOCALTWIN_PR)
    return [n for n in clscenes.SCENES if not n.startswith("kpnp_") and clscenes.SCENES[n]().localtwin]


def play_local(a: argparse.Namespace, scene: Path, play: Path, *, kpnp: bool) -> str:
    """one play of a classic scene in its local game with TWIN_SET and cl_kpnp 1 or 0: what is wrong, "" when
    nothing"""
    extra = [word for setting in (*TWIN_SET, f"cl_kpnp {int(kpnp)}") for word in ("+set", *setting.split())]
    code, _ = play_scene(a.kphost, a.game, scene, play, extra=extra)
    if code:
        return f"the {play.name} play ended with {code} (see {play / 'console.log'})"
    return wall_clock_problem(play / "clrec.txt")


def same_prints(name: str, p32: Path, kpnp: Path) -> bool:
    """the prints of the two plays' client-state logs, in order, whatever their frames: the KPNP play's must be the
    protocol 32 play's (RESTART_PRINTS left out of both), and may go on past them (text of the last frame, which
    protocol 32 would bring with the next); the first that differs is printed"""
    a, b = (
        [
            x
            for x in (p / "clrec.txt").read_text(errors="replace").splitlines()
            if x.startswith("print ") and x not in RESTART_PRINTS
        ]
        for p in (p32, kpnp)
    )
    same = next((i for i, (x, y) in enumerate(zip(a, b, strict=False)) if x != y), min(len(a), len(b)))
    if same < len(a):
        found = b[same] if same < len(b) else "none"
        print(f"{name}: FAIL: print {same + 1} differs: protocol 32 {a[same]!r}, KPNP {found!r}")
        return False
    return True


def check_local_twin(a: argparse.Namespace, name: str, out: Path) -> str:
    """plays the scene over protocol 32 and over KPNP and compares the two client-state logs with kpnp.rules and
    localtwin.rules: "ok", "fail", or "none" when the KPNP play spoke no KPNP and logged no KPNP event (an engine
    without libkpnp)"""
    scene = write_scene(name, out)
    p32, kpnp = out / "p32", out / "kpnp"
    for play, on in ((p32, False), (kpnp, True)):
        problem = play_local(a, scene, play, kpnp=on)
        if problem:
            print(f"{name}: FAIL: {problem}")
            return "fail"
    if no_kpnp(kpnp):
        return "none"
    if not has_kpkt(kpnp):
        print(f"{name}: FAIL: the KPNP play's log holds no kpkt line: its local game was not played over KPNP")
        return "fail"
    problem = kpnp_problem(p32, kpnp=False)
    if problem:
        print(f"{name}: FAIL: {problem}")
        return "fail"
    if not compare_twin(name, kpnp, p32, a.limit, more=LOCALTWIN_RULES) or not same_prints(name, p32, kpnp):
        return "fail"
    print(f"{name}: ok: the same over protocol 32 and over KPNP")
    return "ok"


def cmd_localtwin(a: argparse.Namespace) -> int:
    """the local twin of the classic scenes (local_twin_names): a line for each and a total; 1 when one differs or
    fails or a scene after the first spoke no KPNP, 77 when the first spoke none (the engine has no KPNP)"""
    names = local_twin_names(a)
    unknown = [n for n in names if n.startswith("kpnp_") or n not in clscenes.SCENES]
    if unknown:
        print(f"no classic scene: {' '.join(unknown)}")
        return 2
    a.kphost = str(Path(a.kphost).resolve())  # it runs from the game folder
    out = Path(a.out)
    failed = []
    for i, name in enumerate(names):
        shutil.rmtree(out / name, ignore_errors=True)
        result = check_local_twin(a, name, out / name)
        if result == "none" and i == 0:
            print("skipped: the engine has no KPNP (the local game spoke none and logged no KPNP event)")
            return ALL_SKIPPED
        if result == "none":
            print(f"{name}: spoke no KPNP: if it plays no game, set localtwin = False with the reason")
        if result in ("none", "fail"):
            failed.append(name)
    print(
        f"{len(names) - len(failed)} of {len(names)} scenes the same over protocol 32 and over KPNP"
        + (f"; differ or failed: {' '.join(failed)}" if failed else "")
    )
    return 1 if failed else 0


def explain_scene(a: argparse.Namespace, name: str, out: Path) -> None:
    """the field diff of a failed scene against kphost at its hash file's commit, printed and written to out.txt"""
    out.mkdir(parents=True, exist_ok=True)
    scene = write_scene(name, out)
    hash_file = Path(a.hashes) / f"{name}.clhash"
    configure = kpnp_configure(name)
    if configure is None:
        print(f"{name}: not explained: set KP_KPNP_DIR to the library, the reference build of a KPNP scene needs it")
        return
    lines, _ = explain(
        a.kphost,
        hash_file,
        out=out,
        cache=Path(a.out) / "cache",
        commit="",
        rules=[],
        limit=a.limit,
        play=lambda exe, play: play_scene(exe, a.game, scene, play)[0],
        configure=configure,
    )
    text = "\n".join([f"scene {name}", *lines]) + "\n"
    out.with_suffix(".txt").write_text(text)
    print(text, end="")


def cmd_scene(a: argparse.Namespace) -> int:
    """prints a scene's file, or with --names the scenes' names"""
    if a.names:
        print("\n".join(clscenes.SCENES))
        return 0
    if a.name not in clscenes.SCENES:
        print(f"no such scene: {a.name}")
        return 2
    print(clscenes.SCENES[a.name]().text(), end="")
    return 0


# ---- the real engine ----


def free_port() -> int:
    """a UDP port on 127.0.0.1 that nothing holds now, for a test's server: the system picks it, and the socket is
    closed before the port is handed on, so that tests run at once on one machine each have a port of their own"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        port: int = s.getsockname()[1]
        return port


def engine_into(root: Path, a: argparse.Namespace) -> Path:
    """copies the engine (a.kingpin), the null renderer (a.renderer) and SDL3 (a.sdl) into root, each under its own name
    (the build names the null renderer as the engine loads its renderer): the engine's path in root"""
    for f in (a.kingpin, a.renderer, a.sdl):
        shutil.copyfile(f, root / Path(f).name)
    return root / Path(a.kingpin).name


def run_engine(
    a: argparse.Namespace,
    cfg: str,
    play: Path,
    *,
    files: tuple[tuple[Path, str], ...] = (),
    settings: tuple[str, ...] = (),
    keep: tuple[str, ...] = (),
) -> int:
    """runs the console script cfg in the engine with the null renderer and SDL3 (engine_into), from a new folder in the
    system's temporary folder (the engine's basedir: it writes its files to its main folder) with the game folder
    (a.game) as cddir and ENGINE_SET and settings set. files are copied in first (a source and its path in the folder;
    a folder is copied whole). The renderer digest, the console log, the structured log, the folders of main named
    in keep and the engine's exit code (-1 when it took longer than ENGINE_TIMEOUT: an error box waits for an answer) go
    to play."""
    play.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kphost-engine-", ignore_cleanup_errors=True) as base:
        root = Path(base)
        (root / "main").mkdir()
        exe = engine_into(root, a)
        for source, to in files:
            (root / to).parent.mkdir(parents=True, exist_ok=True)
            if source.is_dir():
                shutil.copytree(source, root / to)
            else:
                shutil.copyfile(source, root / to)
        (root / "main" / "play.cfg").write_text(cfg)
        args = [str(exe), "+set", "cddir", str(Path(a.game).resolve())]
        for setting in (*ENGINE_SET, *settings, "null_digest digest.txt"):
            args += ["+set", *setting.split()]
        try:
            p = subprocess.run([*args, "+exec", "play.cfg"], cwd=root, timeout=ENGINE_TIMEOUT, check=False)  # noqa: S603
            code = p.returncode
        except subprocess.TimeoutExpired:
            code = -1
        for name, to in (("digest.txt", "digest.txt"), ("qconsole.log", "console.log")):
            if (root / "main" / name).is_file():
                shutil.copyfile(root / "main" / name, play / to)
        if (root / "last-run.log").is_file():  # the structured log, beside the executable
            shutil.copyfile(root / "last-run.log", play / "last-run.log")
        for name in keep:
            if (root / "main" / name).is_dir():
                shutil.rmtree(play / name, ignore_errors=True)
                shutil.copytree(root / "main" / name, play / name)
        return code


def read_engine_rules(path: Path) -> dict[str, set[str]]:
    """the sections in which the engine's digest of a demo is known to differ from kphost's: one line per demo,
    "DEMO SECTION... # reason" (a field of the digest line: a section, frames or from)"""
    rules: dict[str, set[str]] = {}
    for n, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        body, _, reason = line.partition("#")
        words = body.split()
        if len(words) < 2 or not reason.strip():  # noqa: PLR2004
            msg = f"{path}:{n}: a rule is 'DEMO SECTION... # reason'"
            raise SystemExit(msg)
        rules.setdefault(words[0], set()).update(words[1:])
    return rules


def engine_differences(held: dict[str, str], digest: Digest) -> dict[str, str]:
    """the hash file's digest line against an engine play's: the fields that differ"""
    want = dict(t.split("=", 1) for t in held.get("digest", "").split()[1:])
    have = dict(t.split("=", 1) for t in digest.line().split()[1:])
    return {k: f"{want.get(k)} in the hash file, {v} in the engine" for k, v in have.items() if want.get(k) != v}


def engine_plays(a: argparse.Namespace, demo: Path, out: Path) -> Digest | None:
    """plays the demo twice in the engine: the digest when both plays reach its end with the same digest from the
    first frame that draws the world"""
    digests = []
    for n in (1, 2):
        play = out / f"play{n}"
        # demomap clears nextserver, so it is set after it
        cfg = f"demomap {demo.name}\nset nextserver quit\n"
        code = run_engine(a, cfg, play, files=((demo, f"main/demos/{demo.name}"),))
        if code or not (play / "digest.txt").is_file():
            print(f"{demo.name}: FAIL: play {n} in the engine ended with {code} (see {play / 'console.log'})")
            return None
        digests.append(read_digest(play / "digest.txt"))
    if not same_drawn(*digests):
        print(f"{demo.name}: FAIL: the two plays in the engine give different digests ({out})")
        return None
    return digests[0]


def engine_hash_file(a: argparse.Namespace, demo: Path) -> tuple[list[str], str, str]:
    """the demo's hash file lines, and "skip" or "fail" with the reason when the engine cannot be checked against it
    (it must be a hash file of this recording, data and frame time, with a digest line)"""
    path = Path(a.hashes) / f"{demo.stem}.clhash"
    lines = path.read_text().splitlines() if path.is_file() else []
    if not lines or lines[0] != CLHASH:
        return lines, "skip", f"no {CLHASH} file {path}"
    held = {line_kind(line): line for line in lines[1:] if not line.startswith("raw ")}
    new = {"recording": f"recording sha256={sha256_file(demo)}", "content": content_line(a.game, a.generated)}
    for key in ("recording", "content"):
        if held.get(key) != new[key]:
            return lines, "skip", f"the {key} differs from the hash file's ({held.get(key)}; here: {new[key]})"
    if held.get("set") != f"set {PLAY_SET}":
        return lines, "fail", f"the hash file is played with {held.get('set')}, the engine with {PLAY_SET}"
    if "digest" not in held:
        return lines, "fail", f"{path} has no digest line (bless it with kphost)"
    return lines, "", ""


def check_engine_demo(a: argparse.Namespace, demo: Path, out: Path, rules: dict[str, set[str]]) -> str:
    """the engine's digest of the demo (engine_plays) must be kphost's for every section but calls (the hash file's
    digest line), but for the fields the rules name. Returns "ok", "skip" or "fail"."""
    lines, verdict, why = engine_hash_file(a, demo)
    if verdict:
        print(f"{demo.name}: {'skipped' if verdict == 'skip' else 'FAIL'}: {why}")
        return verdict
    digest = engine_plays(a, demo, out)
    if not digest:
        return "fail"
    held = {line_kind(line): line for line in lines[1:] if not line.startswith("raw ")}
    differs = engine_differences(held, digest)
    known = rules.get(demo.stem, set())
    unknown = {k: v for k, v in differs.items() if k not in known}
    for k, v in unknown.items():
        print(f"{demo.name}: FAIL: {k}: {v}")
    if unknown:
        return "fail"
    stale = sorted(known - set(differs))
    hosts = [environment(r) for r in lines if r.startswith("raw ") and f"calls={digest.hashes['calls']}" in r]
    calls = f"calls as kphost's ({'; '.join(hosts)})" if hosts else "calls unlike every kphost's"
    print(
        f"{demo.name}: ok: played to its end twice, {len(digest.frames)} frames, the digest kphost's"
        + (f" but {' '.join(sorted(differs))} (rules)" if differs else "")
        + f"; {calls}"
        + (f"; stale rule: {' '.join(stale)} agree now" if stale else "")
    )
    return "ok"


def cmd_engine(a: argparse.Namespace) -> int:
    """checks every demo of a folder in the engine against its hash file; skipped without a game or demo folder"""
    if not a.game or not a.demos:
        print("skipped: no game folder (KP_GAME_DIR) or no demo folder (KP_DEMO_DIR)")
        return ALL_SKIPPED
    demos = sorted(Path(a.demos).glob("*.dm2"))
    if not demos:
        print(f"skipped: no .dm2 files in {a.demos}")
        return ALL_SKIPPED
    if any(c.isspace() or not 32 < ord(c) < 127 for c in str(Path(a.game).resolve())):  # noqa: PLR2004
        print(f"{a.game}: the engine's command line takes no spaces or other characters outside ASCII in cddir")
        return 1
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    rules = read_engine_rules(Path(a.rules)) if a.rules else {}
    results = {d.name: check_engine_demo(a, d, out / d.stem, rules) for d in demos}
    failed = [n for n, r in results.items() if r == "fail"]
    skipped = [n for n, r in results.items() if r == "skip"]
    print(
        f"{len(demos) - len(failed) - len(skipped)} of {len(demos)} demos passed in the engine, {len(skipped)} skipped"
        + (f"; failed: {' '.join(failed)}" if failed else "")
    )
    if failed:
        return 1
    return ALL_SKIPPED if len(skipped) == len(demos) else 0


def cmd_digests(a: argparse.Namespace) -> int:
    """compares two renderer digests of the same demo section by section (kphost's and the engine's, made on
    different systems)"""
    da, db = (read_digest(Path(p)) for p in (a.a, a.b))
    print(f"A: {len(da.frames)} frames, the world from frame {da.first}; B: {len(db.frames)}, from {db.first}")
    if da.first != db.first or not da.first:
        print("the digests are not compared: they do not start to draw the world in the same frame")
        return 1
    for s, frames in differing_frames(da, db).items():
        drawn = [f for f in frames if f >= da.first]
        what = f"{len(drawn)} frames differ from frame {da.first}" if drawn else "same from the first world frame"
        before = f", {len(frames) - len(drawn)} before it" if len(frames) > len(drawn) else ""
        span = f" (frames {drawn[0]}..{drawn[-1]})" if drawn else ""
        print(f"{s}: {what}{span}{before}")
    return 0 if same_drawn(da, db) else 1


# ---- explaining a difference ----


def git(*args: str) -> str:
    p = subprocess.run(["git", "-C", str(REPO), *args], capture_output=True, text=True, check=True)  # noqa: S603, S607
    return p.stdout.strip()


def kpnp_configure(name: str) -> tuple[str, ...] | None:
    """the configure arguments the reference build of a scene needs: those of a KPNP scene name the library
    (KP_KPNP_DIR in the environment); None for a KPNP scene when it is not set"""
    if not clscenes.SCENES[name]().kpnp:
        return ()
    library = os.environ.get("KP_KPNP_DIR", "")
    return (f"-DKP_KPNP_DIR={library}",) if library else None


def reference_host(commit: str, preset: str, cache: Path, configure: tuple[str, ...] = ()) -> Path:
    """kphost built at the commit with the preset and the configure arguments (kept in cache for the next time)"""
    root = cache / f"{commit[:12]}-{preset}{'-kpnp' if configure else ''}"
    exe = root / "build" / "tests" / "host" / "kphost"
    if exe.is_file():
        return exe
    shutil.rmtree(root, ignore_errors=True)
    src, build = root / "src", root / "build"
    src.mkdir(parents=True)
    print(f"building kphost at {commit} ({preset}) in {root}")
    archive = subprocess.run(["git", "-C", str(REPO), "archive", commit], capture_output=True, check=True)  # noqa: S603, S607
    subprocess.run(["tar", "-x", "-C", str(src)], input=archive.stdout, check=True)  # noqa: S603, S607
    with (root / "build.log").open("w") as log:
        for step in (
            ["cmake", "--preset", preset, "-S", str(src), "-B", str(build), "-DKP_BUILD_TESTS=ON", *configure],
            ["cmake", "--build", str(build), "--target", "kphost"],
        ):
            subprocess.run(step, stdout=log, stderr=subprocess.STDOUT, check=True)  # noqa: S603
    return exe


def explain(
    kphost: str,
    path: Path,
    *,
    out: Path,
    cache: Path,
    commit: str,
    rules: list[cldiff.Rule],
    limit: int,
    play: Callable[[str, Path], int],
    configure: tuple[str, ...] = (),
    log: str = "clrec.txt",
    prepare: Callable[[cldiff.Log], cldiff.Log] | None = None,
) -> tuple[list[str], str]:
    """plays (play (kphost, folder)) in kphost built at the commit the hash file at path was last changed in (with its
    preset) and in the given kphost, and compares the two logs (log, in each play's folder, each passed through
    prepare if given) field by field: the report's lines and the verdict ("" when a play could not be made). The plays
    go to out, the reference build to cache."""
    reference = next((x for x in path.read_text().splitlines() if x.startswith("reference ")), "reference")
    preset = dict(t.split("=", 1) for t in reference.split()[1:]).get("preset", "linux-gcc")
    commit = commit or git("log", "-1", "--format=%H", "--", str(path.resolve()))
    if not commit:
        return [f"{path} is in no commit: name the commit its hashes were blessed at with --commit"], ""
    lines = [f"A: {commit} ({preset})", f"B: {kphost}"]
    if git("status", "--porcelain", "--", str(path.resolve())):
        lines.insert(0, f"{path} has changes that are not committed: the reference is {commit}, the last commit of it")
    plays = {"reference": reference_host(commit, preset, cache, configure), "new": Path(kphost)}
    for which, exe in plays.items():
        code = play(str(exe.resolve()), out / which)
        if code:
            return [*lines, f"{which}: kphost ended with {code} (see {out / which / 'console.log'})"], ""
    logs = [cldiff.read_log(out / which / log) for which in plays]
    if prepare:
        logs = [prepare(x) for x in logs]
    verdict = cldiff.report(logs[0], logs[1], rules, limit, lines)
    return lines, verdict


def cmd_explain(a: argparse.Namespace) -> int:
    """plays a demo or a scene in kphost built at the commit its hash file was last changed in and in the given
    kphost, and compares the two client-state logs field by field"""
    out = Path(a.out)
    rules = cldiff.read_rules(Path(a.rules)) if a.rules else []
    if a.scene:
        if a.scene not in clscenes.SCENES:
            print(f"no such scene: {a.scene}")
            return 2
        scene = write_scene(a.scene, out)
        name = a.scene
        configure = kpnp_configure(name)
        if configure is None:
            print("set KP_KPNP_DIR to the library: the reference build of a KPNP scene needs it")
            return 2

        def play(exe: str, folder: Path) -> int:
            return play_scene(exe, a.game, scene, folder)[0]
    else:
        demo = Path(a.demo)
        name = demo.stem
        configure = ()

        def play(exe: str, folder: Path) -> int:
            return play_demo(exe, a.game, demo, folder)

    hash_file = Path(a.hashes) / f"{name}.clhash"
    lines, verdict = explain(
        a.kphost,
        hash_file,
        out=out,
        cache=out / "cache",
        commit=a.commit,
        rules=rules,
        limit=a.limit,
        play=play,
        configure=configure,
    )
    print("\n".join(lines))
    return 0 if verdict in ("SAME", "TINY", "EXPECTED") else 1


def cmd_configstrings(a: argparse.Namespace) -> int:
    for line in configstring_lines(demo_configstrings(Path(a.demo))):
        print(line)
    return 0


def add_scene_commands(sub: "argparse._SubParsersAction[argparse.ArgumentParser]") -> None:
    sc = sub.add_parser("scenes", help="check the client scenes")
    sc.add_argument("--kphost", required=True)
    sc.add_argument("--game", required=True, help="the generated game folder (with main/)")
    sc.add_argument("--out", required=True, help="where the plays' files go")
    sc.add_argument("--hashes", default="", help="the folder of the hash files (none: no hashes are checked)")
    sc.add_argument("--bless", action="store_true", help="write the hash files")
    sc.add_argument("--only", default="", help="the scenes to play, separated by commas (default: all)")
    sc.add_argument("--explain", action="store_true", help="explain a failed scene (play.py explain) at once")
    sc.add_argument("--max-seconds", type=float, default=0, help="fail a scene a play of which takes longer")
    sc.add_argument("--limit", type=int, default=20, help="differences shown of each kind when explaining")
    sc.set_defaults(run=cmd_scenes)
    so = sub.add_parser("scene", help="print a scene's file")
    so.add_argument("name", nargs="?", default="")
    so.add_argument("--names", action="store_true", help="print the scenes' names instead")
    so.set_defaults(run=cmd_scene)
    tw = sub.add_parser("twins", help="print each KPNP scene's numbers against its protocol 32 twin's")
    tw.add_argument("--out", required=True, help="the --out of a run of the scenes")
    tw.set_defaults(run=cmd_twins)
    lt = sub.add_parser("localtwin", help="play classic scenes in their local game over protocol 32 and over KPNP")
    lt.add_argument("--kphost", required=True)
    lt.add_argument("--game", required=True, help="the generated game folder (with main/)")
    lt.add_argument("--out", required=True, help="where the plays' files go")
    which = lt.add_mutually_exclusive_group()
    which.add_argument("--only", default="", help="the scenes to play, separated by commas (default: all)")
    which.add_argument("--pr", action="store_true", help="the scenes of a pull request (LOCALTWIN_PR)")
    lt.add_argument("--limit", type=int, default=20, help="differences shown of each kind")
    lt.set_defaults(run=cmd_localtwin)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    g = sub.add_parser("generated", help="record a demo on the generated content and check it")
    d = sub.add_parser("demos", help="check every demo of a folder")
    for s in (g, d):
        s.add_argument("--kphost", required=True)
        s.add_argument("--game", required=s is g, default="", help="the game folder (with main/)")
        s.add_argument("--out", required=True, help="where the plays' files go")
        s.add_argument("--hashes", default="", help="the folder of the hash files (none: no hashes are checked)")
        s.add_argument("--bless", action="store_true", help="write the hash files")
    d.add_argument("--demos", default="", help="a folder of .dm2 files")
    g.set_defaults(run=cmd_generated)
    d.set_defaults(run=cmd_demos)
    e = sub.add_parser("explain", help="compare a demo's play at its hash file's commit with this kphost")
    e.add_argument("--kphost", required=True)
    e.add_argument("--game", required=True, help="the game folder (with main/)")
    w = e.add_mutually_exclusive_group(required=True)
    w.add_argument("--demo", help="the .dm2 file")
    w.add_argument("--scene", help="the scene's name (clscenes.py)")
    e.add_argument("--hashes", required=True, help="the folder of its hash file")
    e.add_argument("--out", required=True, help="where the plays and the reference build go")
    e.add_argument("--commit", default="", help="the reference (default: the last commit of the hash file)")
    e.add_argument("--rules", default="", help="the intended differences (cldiff.py)")
    e.add_argument("--limit", type=int, default=20, help="differences shown of each kind")
    e.set_defaults(run=cmd_explain)
    add_scene_commands(sub)
    n = sub.add_parser("engine", help="check every demo of a folder in the engine (Windows)")
    n.add_argument("--kingpin", required=True, help="the engine")
    n.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    n.add_argument("--sdl", required=True, help="the SDL3 library the engine loads")
    n.add_argument("--game", default="", help="the game folder (with main/)")
    n.add_argument("--demos", default="", help="a folder of .dm2 files")
    n.add_argument("--out", required=True, help="where the plays' files go")
    n.add_argument("--hashes", required=True, help="the folder of the hash files")
    n.add_argument("--rules", default="", help="the differences the demos are known to have")
    n.add_argument("--generated", action="store_true", help="the game folder is the generated content")
    n.set_defaults(run=cmd_engine)
    g2 = sub.add_parser("digests", help="compare two renderer digests section by section")
    g2.add_argument("a")
    g2.add_argument("b")
    g2.set_defaults(run=cmd_digests)
    c = sub.add_parser("configstrings", help="print the configstrings a demo starts with")
    c.add_argument("demo")
    c.set_defaults(run=cmd_configstrings)
    a = p.parse_args()
    code: int = a.run(a)
    return code


if __name__ == "__main__":
    sys.exit(main())
