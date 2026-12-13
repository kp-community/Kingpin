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
"""play.py: plays demos in the headless test host (kphost) and checks each one."""

import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

import cldiff

ALL_SKIPPED = 77  # CTest's SKIP_RETURN_CODE
# the server messages a demo holds before its first frame (qcommon/qcommon.h): the ones read here, and the frame
SVC_LAYOUT, SVC_INVENTORY, SVC_HUD, SVC_NOP = 5, 6, 7, 8
SVC_PRINT, SVC_STUFFTEXT, SVC_SERVERDATA, SVC_CONFIGSTRING, SVC_CENTERPRINT = 12, 13, 14, 15, 17
SVC_SPAWNBASELINE, SVC_FRAME = 16, 22
MAX_ITEMS = 256
CS_MODELSKINS, MAX_MODELS = 928, 256  # game/q_shared.h
GENERATED_MAP = "gen_rooms"
RECORD_FROM, RECORD_TO = 100, 400  # the frames of the closed-loop session the generated demo holds
REPO = Path(__file__).resolve().parents[2]
CLHASH = "clhash 1"
PLAY_SET = "msec=10"  # how the demos are played (kphost's defaults)


def run_host(kphost: str, game: str, args: list[str], out: Path, demo: Path | None = None) -> int:
    """runs kphost from the game folder (the engine's basedir), its output in out/console.log, with a new home folder
    (holding the demo, if one is given) in the system's temporary folder: the engine cuts its paths at 128
    characters, so a home folder in out would make what it finds depend on where out is. The home folder is moved to
    out/home after the run."""
    with tempfile.TemporaryDirectory(prefix="kphost-") as home:
        if demo:
            demos = Path(home) / ".kingpin" / "main" / "demos"
            demos.mkdir(parents=True)
            shutil.copyfile(demo, demos / demo.name)
        with (out / "console.log").open("w") as f:
            p = subprocess.run(  # noqa: S603
                [kphost, "--home", home, *args], cwd=game, stdout=f, stderr=subprocess.STDOUT, check=False
            )
        shutil.rmtree(out / "home", ignore_errors=True)
        shutil.copytree(home, out / "home")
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
    """the host line's os, arch and cc: what a raw line is good for"""
    return " ".join(t for t in host.split()[1:] if t.split("=")[0] in ("os", "arch", "cc"))


def hash_lines(log: cldiff.Log, recording: Path, content: str) -> dict[str, str]:
    """a play's hash file lines by their first word ("raw" is the environment's)"""
    h = cldiff.state_hashes(log)
    return {
        "recording": f"recording sha256={sha256_file(recording)}",
        "content": content,
        "set": f"set {PLAY_SET}",
        "state": f"state frames={h['frames']} q={h['q']} ev={h['ev']} blocks={h['blocks']}",
        "raw": f"raw {environment(log.host)} ticks={h['ticks']}",
    }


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
    return ""


def check_hashes(name: str, play: Path, demo: Path, game: str, hashes: Hashes) -> str:
    """checks (or blesses) a play's log against its hash file; returns "ok", "skip" or a failure"""
    log = cldiff.read_log(play / "clrec.txt")
    new = hash_lines(log, demo, content_line(game, hashes.generated))
    path = hashes.folder / f"{name}.clhash"
    old = path.read_text().splitlines() if path.is_file() else []
    if old and old[0] != CLHASH:
        return f"{path} is not a {CLHASH} file"
    held = {line_kind(line): line for line in old[1:] if not line.startswith("raw ")}
    raws = [line for line in old if line.startswith("raw ")]
    mine = next((r for r in raws if r.rsplit(" ", 1)[0] == new["raw"].rsplit(" ", 1)[0]), None)

    if hashes.bless:
        others = [r for r in raws if r is not mine] if held.get("state") == new["state"] else []
        reference = held.get("reference", reference_line(log.host))
        body = [CLHASH, new["recording"], new["content"], reference, new["set"], new["state"]]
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
        return f"the ticks differ: {mine} in the hash file, {new['raw']} now"
    return "ok" if mine else f"ok (no raw line for {environment(log.host)} in the hash file)"


# ---- checking a demo ----


def play_demo(kphost: str, game: str, demo: Path, play: Path) -> int:
    """one play of the demo in a new home folder: the digest, the configstrings and the client-state log"""
    play.mkdir(parents=True, exist_ok=True)
    args = ["--demo", demo.name, "--digest", str((play / "digest.txt").resolve())]
    args += ["--configstrings", str((play / "configstrings.txt").resolve())]
    args += ["--clrec", str((play / "clrec.txt").resolve())]
    return run_host(kphost, game, args, play, demo)


def same_plays(name: str, plays: list[Path]) -> bool:
    """the two plays gave the same digest and the same client-state log"""
    for f in ("digest.txt", "clrec.txt"):
        if (plays[0] / f).read_bytes() != (plays[1] / f).read_bytes():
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
    args = ["--at", str(RECORD_FROM), "record generated"]
    args += ["--at", str(RECORD_TO), "stop", "--at", str(RECORD_TO + 1), "quit", "+map", GENERATED_MAP]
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


# ---- explaining a difference ----


def git(*args: str) -> str:
    p = subprocess.run(["git", "-C", str(REPO), *args], capture_output=True, text=True, check=True)  # noqa: S603, S607
    return p.stdout.strip()


def reference_host(commit: str, preset: str, cache: Path) -> Path:
    """kphost built at the commit with the preset (kept in cache for the next time)"""
    root = cache / f"{commit[:12]}-{preset}"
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
            ["cmake", "--preset", preset, "-S", str(src), "-B", str(build), "-DKP_BUILD_TESTS=ON"],
            ["cmake", "--build", str(build), "--target", "kphost"],
        ):
            subprocess.run(step, stdout=log, stderr=subprocess.STDOUT, check=True)  # noqa: S603
    return exe


def cmd_explain(a: argparse.Namespace) -> int:
    """plays a demo in kphost built at the commit its hash file was last changed in (with the hash file's preset) and
    in the given kphost, and compares the two client-state logs field by field"""
    demo = Path(a.demo)
    path = Path(a.hashes) / f"{demo.stem}.clhash"
    reference = next((x for x in path.read_text().splitlines() if x.startswith("reference ")), "reference")
    preset = dict(t.split("=", 1) for t in reference.split()[1:]).get("preset", "linux-gcc")
    commit = a.commit or git("log", "-1", "--format=%H", "--", str(path.resolve()))
    if not commit:
        print(f"{path} is in no commit: name the commit its hashes were blessed at with --commit")
        return 1
    if git("status", "--porcelain", "--", str(path.resolve())):
        print(f"{path} has changes that are not committed: the reference is {commit}, the last commit of it")
    out = Path(a.out)
    plays = {"reference": reference_host(commit, preset, out / "cache"), "new": Path(a.kphost)}
    for which, exe in plays.items():
        code = play_demo(str(exe.resolve()), a.game, demo, out / which)
        if code:
            print(f"{which}: kphost ended with {code} (see {out / which / 'console.log'})")
            return 1
    lines: list[str] = []
    rules = cldiff.read_rules(Path(a.rules)) if a.rules else []
    logs = [cldiff.read_log(out / which / "clrec.txt") for which in plays]
    verdict = cldiff.report(logs[0], logs[1], rules, a.limit, lines)
    print(f"A: {commit} ({preset})")
    print(f"B: {a.kphost}")
    print("\n".join(lines))
    return 0 if verdict in ("SAME", "TINY", "EXPECTED") else 1


def cmd_configstrings(a: argparse.Namespace) -> int:
    for line in configstring_lines(demo_configstrings(Path(a.demo))):
        print(line)
    return 0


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
    e.add_argument("--demo", required=True, help="the .dm2 file")
    e.add_argument("--hashes", required=True, help="the folder of its hash file")
    e.add_argument("--out", required=True, help="where the plays and the reference build go")
    e.add_argument("--commit", default="", help="the reference (default: the last commit of the hash file)")
    e.add_argument("--rules", default="", help="the intended differences (cldiff.py)")
    e.add_argument("--limit", type=int, default=20, help="differences shown of each kind")
    e.set_defaults(run=cmd_explain)
    c = sub.add_parser("configstrings", help="print the configstrings a demo starts with")
    c.add_argument("demo")
    c.set_defaults(run=cmd_configstrings)
    a = p.parse_args()
    code: int = a.run(a)
    return code


if __name__ == "__main__":
    sys.exit(main())
