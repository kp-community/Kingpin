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
"""modules.py: the calls of the downstream modules (cmake/downstream.cmake), as the example downstream records them
(tests/downstream/README.md): each call prints a "downstream: <module> <call>" line, and the order of those lines is
checked. --modules names the modules the build has, in the order of its build input (none: a build without them, which
must make no call and know none of their commands).

  modules.py dedicated --kingpin EXE --game DIR --out DIR [--modules a,b]
      Linux: a dedicated server (tests/host/dedicated.py's console) whose default.cfg runs a module's command; then a
      game-folder change, the command again and quit. Start-up, the command from the config file, game folder,
      shutdown in reverse order; with the example's identity, its name and version suffix on the start-up line.
  modules.py engine --kingpin EXE --renderer DLL --sdl DLL --game DIR --out DIR [--gl-driver DLL] [--modules a,b]
      Windows: the engine with the null renderer (tests/host/play.py's engine runs): the renderer's first load, the
      command, vid_restart, a map registered (a demo of one map, demo()), a game-folder change and quit, read from
      qconsole.log (start-up comes before the log file is open, and is the dedicated test's). With --gl-driver, the
      renderer is the real one on that OpenGL library (Mesa's llvmpipe): its parts' calls come in too, and with them
      the order between the two programs' calls (KP-RFC 0001 section 8.2).
  modules.py renderer --kpreplay EXE --renderer DLL --scenes DIR --game DIR --out DIR [--gl-driver DLL] [--modules a,b]
                     [--bless]
      Windows: the renderer played through the recorded video restart (the replay scene state_vid_restart): the
      renderer parts' start-up and MapRegistering (the scene registers a map), shutdown in reverse order, and both
      again; after each start, what the example's post passes did. The frame after the restart is shot and compared
      with example.refhash (with --bless, written to it). Then a cinematic frame (the replay scene
      twod_stretchraw_palette), shot and compared with example_cinematic.refhash in the same way.

Every engine process runs with noudp 1 and ip 127.0.0.1."""

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "host"))
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "replay"))

TAG = "downstream: "
DEBUG = "log_level debug"  # the structured log (last-run.log) holds upstream's developer lines
LOG = "last-run.log"
REMOVED = (
    "frame events: ",
    "asset sources: ",
)  # upstream's developer lines for what a module left at its Shutdown call
# upstream's line (developer 1) for what the second module leaves: its layer, its menu entry and its control
LAYER_REMOVED = "screen layers: 1 layers, 1 menu entries, 1 controls of module 1 removed"
COMMAND = "example_hello"  # the example module's command
HELLO_CFG = "example_hello.cfg"  # the first module's source supplies it, as a local asset: echoes a line, runs one
SECOND_CFG = "example_second.cfg"  # the second module's source supplies it, as a server's asset: runs example_origin
ASSETS = "example_assets"  # the first module's command: the length, origin and first pixel of its two images
REASSEMBLE = "example_reassemble"  # the first module's command: KP_AssetSourcesReassemble; says what it returned
REFUSE = "example_refuse"  # the first module's command: asks for a reassembly once from each place it names
REFUSED = "example refused "  # the module's line for a reassembly it asked for from one of those places
POSE = "example pose "  # the module's lines about the entity pose data: not calls
IMAGE = "example image "  # the module's line about the picture it makes from pixels at each renderer load: not a call
POST = "example r_pass "  # the renderer part's lines about its post passes: not calls
LIGHT = "example light "  # the module's line when its light first joins a scene: not a call (no scene here, so never)
# what the renderer part says after each start of the renderer: its three refused passes, then the first draw of its
# view pass and of its screen pass, in the order a frame runs the two stages
POST_START = ["refused 3", "view", "screen"]
# upstream's line for a pass whose program does not build: only the renderer part's broken pass, once for each start
NOT_BUILT = re.compile(r"post pass (\S+): its program did not build; removed")
# upstream's line for each pass it refuses: the renderer part's three, once for each start
PASS_REFUSED = re.compile(r"post pass (\S+ )?refused: ")
SHOT_FRAME = 2  # the restart scene's frame after the video restart: the passes added at the second start draw in it
REFHASH = Path(__file__).resolve().parent / "example.refhash"  # that frame's hash, with the example's passes
# a scene whose first frame draws a cinematic frame, which the renderer loads into texture 0: the example's screen pass
# reads an image slot that names no image, which must read black, not that frame
CINEMATIC_SCENE = "twod_stretchraw_palette"
CINEMATIC_REFHASH = Path(__file__).resolve().parent / "example_cinematic.refhash"  # its frame 1, with the passes
# what the example does in a map registration: a binding for the model as the renderer says it is, which is kept, and
# one for another handle, which is refused (its scene calls are a link check: the demo builds no scene)
POSE_MAP = ["binding 1", "stale 0"]
# upstream's line for each refusal: the state the call was made in
REFUSAL = {
    "mapregistering": "asset sources: a reassembly is refused during a map registration",
    "hud": "asset sources: a reassembly is refused while a frame is being drawn",
    "sourceschanged": "asset sources: a reassembly is refused while the modules are told of a change of the sources",
    "gamefolder": "asset sources: a reassembly is refused while the modules are told of a change of the sources",
    # a change of the game folder asked for from those calls
    "setgame_sourceschanged": "Not a usable game directory: the asset sources are being assembled, asked or changed",
    "setgame_gamefolder": "Not a usable game directory: the asset sources are being assembled, asked or changed",
}
# the calls a change of the game folder makes, in order, from which the module asks for a reassembly and for a
# game-folder change: both are refused
CHANGE_PLACES = ["sourceschanged", "setgame_sourceschanged", "gamefolder", "setgame_gamefolder"]
# What exec of the two scripts and the command print (calls): the line the first script echoes and the command run as
# the player's text; the command run as the server's text (the second's script is a server's, found only by exec); the
# first module's own image (a local asset, 26 bytes, first byte 16); the image it makes from the second's (a server's
# asset of a type the game downloads): the second's bytes, and the lesser origin of the two, the server's.
ASSET_CALLS = [
    "example asset",
    "example origin local",
    "example origin server",
    "example logo 26 local 16",
    "example made 26 server 32",
]
IDENTITY = ("Example Kingpin: Kingpin release", " example 0.1+")  # the example's identity on the start-up line
UPSTREAM = "Kingpin release"
RESTART_SCENE = "state_vid_restart"
GREETING = "example_greeting"  # the example module's console variable
DEFAULTS = ("example_default.cfg", f"set {GREETING} 7\n")  # its defaults file and what it sets
PLAYER = 9  # what the player's config.cfg sets, which wins over the defaults file
DEMO = "kpdm.dm2"  # a demo that only registers a map (demo())
DEMO_ENDED = "kpdm: the demo has ended"  # echoed by kpdm.cfg, which the demo's end runs
ENGINE_RUN_TIMEOUT = 120  # seconds, inside the tests' CTest timeout: the engine is stopped before this script
DEMO_MAP = "maps/gen_rooms.bsp"  # a map of the replay tests' content
# the calls each module leaves out (a member may be NULL; example_second is built as a module made before
# AssetSourcesChanged was added, so that call is not made for it)
# the line the second module's AssetSourcesChanged prints: the member lies past its size, so it is never called
OLDER = "example_second sourceschanged"
LEFT_OUT = {"example_second": {"renderer", "mapregistering", "r_assetsources", "r_mapregistering", "sourceschanged"}}


def greeting(lines: list[str]) -> str | None:
    """the value the engine printed for the example's variable, None when it printed none"""
    for line in lines:
        if line.startswith(f'"{GREETING}" is "'):
            return line.split('"')[3]
    return None


def no_asset(lines: list[str]) -> bool:
    """the engine could not exec the example's asset: no source supplies it"""
    return any(f"couldn't exec {HELLO_CFG}" in line for line in lines)


def unknown(lines: list[str]) -> bool:
    """the engine refused the example's command as unknown"""
    return any("Unknown command" in line and COMMAND in line for line in lines)


def tagged(lines: list[str]) -> list[str]:
    """what the modules printed after the tag, in order"""
    return [line[line.index(TAG) + len(TAG) :].strip() for line in lines if TAG in line]


def calls(lines: list[str]) -> list[str]:
    """the recorded calls, in order (the module's lines about what a call did are not calls)"""
    return [c for c in tagged(lines) if not c.startswith((REFUSED, POSE, IMAGE, POST, LIGHT))]


def said(lines: list[str], prefix: str) -> list[str]:
    """the module's lines that begin with prefix, in order, without it"""
    return [c[len(prefix) :] for c in tagged(lines) if c.startswith(prefix)]


def image_problem(lines: list[str], *, gl: bool) -> str | None:
    """None when the first module printed, once for each of its RendererLoaded calls, that its picture was made (the
    real renderer) or that the slot is not offered (the null renderer)"""
    loads = calls(lines).count("example renderer")
    want = ["made" if gl else "not offered"] * loads
    got = said(lines, IMAGE)
    return None if got == want else f"image lines: want {' | '.join(want)}, got {' | '.join(got)}"


def pass_problem(lines: list[str]) -> str | None:
    """None when the renderer part printed its post pass lines once for each start of the renderer, upstream refused
    its three bad passes each time, and the only pass upstream removed each time is the broken one"""
    starts = calls(lines).count("example r_startup")
    want = POST_START * starts
    got = said(lines, POST)
    if got != want:
        return f"post pass lines: want {' | '.join(want)}, got {' | '.join(got)}"
    removed = [m.group(1) for line in lines if (m := NOT_BUILT.search(line))]
    if removed != ["example_broken"] * starts:
        return f"passes removed for their program: want example_broken x {starts}, got {' | '.join(removed)}"
    refused = sum(bool(PASS_REFUSED.search(line)) for line in lines)
    return None if refused == 3 * starts else f"{refused} refused-pass lines, not {3 * starts}"


def pose_problem(lines: list[str], modules: list[str]) -> str | None:
    """None when the example module's lines about the entity pose data are those of a map registered once (its binding
    kept, a stale one refused); a build without modules prints none"""
    got = said(lines, POSE)
    if not modules:
        return None if not got else "a build without modules printed " + " | ".join(got)
    if got != POSE_MAP:
        return f"entity pose lines: want {' | '.join(POSE_MAP)}, got " + " | ".join(got)
    return None


def refusals(lines: list[str]) -> list[str]:
    """the places the first module asked for a reassembly from, each with what the call returned, in order"""
    return said(lines, REFUSED)


def refusal_problem(lines: list[str], places: list[str]) -> str | None:
    """None when the module was refused (0 returned) from each place in order, and upstream printed one line for each,
    naming the state; a build without modules asks from none"""
    want = [f"{p} 0" for p in places]
    if refusals(lines) != want:
        return f"reassemblies refused: want {' | '.join(want)}, got {' | '.join(refusals(lines))}"
    text = [line.rstrip().rstrip('"') for line in lines]
    for place in dict.fromkeys(places):
        have = sum(line.endswith(REFUSAL[place]) for line in text)
        need = sum(REFUSAL[p] == REFUSAL[place] for p in places)
        if have != need:
            return f"the line {REFUSAL[place]!r} is printed {have} times, not {need}"
    return None


def shutdown_lines(lines: list[str]) -> list[str]:
    """each module's Shutdown call and upstream's developer line about the registrations it removed, in order"""
    out = []
    for raw in lines:
        line = raw.rstrip().rstrip('"')  # the log quotes its text
        point = next((r for r in REMOVED if r in line), "")
        if TAG in line and line.endswith(" shutdown"):
            out.append(line[line.index(TAG) + len(TAG) :].strip())
        elif point and line.endswith(" removed"):
            out.append(line[line.index(point) + len(point) :].strip())
    return out


# the fs.sources events a run makes, in order (why, result and the fields after them, as sources_problem takes them):
# the two assemblies of start-up, a reassembly asked for before the second (taken in by it), the ones asked for from
# AssetSourcesChanged and GameFolderChanged during the change of game folder (refused), the change, and a reassembly
# carried out
TAIL = r"server=\d warnings=\d+ errors=0"
CHANGE_REFUSED = 'reassemble refused problem="while the modules are told of a change of the sources" ' + TAIL
DEDICATED_SOURCES = [
    "startup done",
    r"reassemble later server=\d warnings=0 errors=0",
    "config done",
    CHANGE_REFUSED,
    CHANGE_REFUSED,
    "gamedir done",
    r"reassemble done server=\d",
]
# the demo's map registration asks for one (refused), the demo's end has one carried out
ENGINE_SOURCES = [
    "startup done",
    "config done",
    'reassemble refused problem="during a map registration" ' + TAIL,
    r"reassemble done server=\d",
    CHANGE_REFUSED,
    CHANGE_REFUSED,
    "gamedir done",
]


def frame_problem(lines: list[str], modules: list[str]) -> str | None:
    """None when upstream removed the registrations each module left (a frame event, asset sources), right after that
    module's Shutdown call (the server runs with developer and verbose set); a build without modules prints no such
    line"""
    want = []
    for m in reversed(modules):
        want += [f"{m} shutdown", *[f"1 registrations of module {modules.index(m)} removed"] * len(REMOVED)]
    got = shutdown_lines(lines)
    if got == want:
        return None
    return "Shutdown calls and what was removed after them: want " + " | ".join(want) + ", got " + " | ".join(got)


def layer_problem(lines: list[str], modules: list[str]) -> str | None:
    """None when upstream removed the second module's screen layer right after its Shutdown call (the line comes between
    the second module's Shutdown line and the first's); a build without modules prints no such line"""
    got = [i for i, line in enumerate(lines) if LAYER_REMOVED in line]
    if not modules:
        return None if not got else "a build without modules removed a screen layer"
    shut = [i for i, line in enumerate(lines) if TAG + "example_second shutdown" in line]
    first = [i for i, line in enumerate(lines) if TAG + "example shutdown" in line]
    if len(got) == 1 and shut and first and shut[0] < got[0] < first[0]:
        return None
    return f"the screen layer's removal ({LAYER_REMOVED!r}) is not between the modules' Shutdown lines"


def sources_events(lines: list[str]) -> list[str]:
    """the fs.sources events of the structured log, in order, with their times (ms, assemble_ms, sounds_ms) left out"""
    out = []
    for line in lines:
        _, found, text = line.partition(" ev=fs.sources ")
        if found:
            out.append(" ".join(f for f in text.split(" ") if not f.partition("=")[0].endswith("ms")))
    return out


def sources_problem(lines: list[str], modules: list[str], want: list[str]) -> str | None:
    """None when the log holds one fs.sources event for each assembly that did something, as want says (why result, and
    for a refusal its problem; each a regular expression of the event's fields after those): a build without modules has
    no registration, so no list and no event"""
    got = sources_events(lines)
    if not modules:
        return None if not got else "a build without modules logged fs.sources: " + " | ".join(got)
    n = len(modules)
    done = rf"entries=\d+ modules=\d+ folders=0 packs=0 registrations={n} refused=\d+ warnings=\d+ errors=0"
    pats = []
    for w in want:
        why, result, extra = [*w.split(" ", 2), ""][:3]
        if result == "done":
            extra = f"{extra} {done}".strip()
        pats.append(rf"why={why} result={result} {extra}".rstrip())
    if len(got) == len(pats) and all(re.fullmatch(p, g) for p, g in zip(pats, got, strict=True)):
        return None
    return "fs.sources events: want " + " | ".join(pats) + ", got " + " | ".join(got)


def each(modules: list[str], call: str, *, reverse: bool = False) -> list[str]:
    """call in every module that has it, in list order or reversed"""
    order = list(reversed(modules)) if reverse else modules
    return [f"{m} {call}" for m in order if call not in LEFT_OUT.get(m, set())]


def demo() -> bytes:
    """a demo that registers a map and nothing else: the server data, the map's configstring and the old precache
    command, on which the client registers the map (CL_Precache_f); then empty messages, so that the demo ends (and
    nextserver runs) only after the client has read the first. A demo's server needs no game library."""
    from play import SVC_CONFIGSTRING, SVC_NOP, SVC_SERVERDATA, SVC_STUFFTEXT  # noqa: PLC0415

    protocol, cs_models = 32, 32  # qcommon/qcommon.h PROTOCOL_VERSION, game/q_shared.h CS_MODELS
    msg = b"".join(
        (
            bytes((SVC_SERVERDATA,)),
            struct.pack("<iiB", protocol, 1, 1),  # protocol, server count, attract loop
            b"\0",  # the game folder: the base one
            struct.pack("<h", 0),  # the player number
            b"kpdm\0",  # the level's name
            bytes((SVC_CONFIGSTRING,)),
            struct.pack("<h", cs_models + 1),
            DEMO_MAP.encode() + b"\0",
            bytes((SVC_STUFFTEXT,)),
            b"precache\n\0",
        )
    )
    messages = [msg] + [bytes((SVC_NOP,))] * 10  # a second of the demo's time: 100 frames of the engine's fixedtime
    return b"".join(struct.pack("<i", len(m)) + m for m in messages) + struct.pack("<i", -1)


def compare(what: str, got: list[str], want: list[str], log: Path) -> int:
    if OLDER in got:
        print(f"modules {what}: FAIL: example_second, built before AssetSourcesChanged, was called for it (see {log})")
        return 1
    if got == want:
        print(f"modules {what}: ok ({len(got)} calls in order)")
        return 0
    print(f"modules {what}: FAIL (see {log})")
    print("  want: " + " | ".join(want))
    print("  got:  " + " | ".join(got))
    return 1


def dedicated_problem(output: list[str], log: list[str], modules: list[str]) -> str | None:
    """what is wrong with the dedicated server's output besides the order of the calls, None when nothing"""
    start = next(line for line in output if UPSTREAM in line)
    named = all(text in start for text in IDENTITY)
    if modules and not named:
        return f"no identity on the start-up line: {start}"
    if not modules and named:
        return f"a build without modules shows the example's identity: {start}"
    if not modules and not (unknown(output) and no_asset(output)):
        return f"a build without modules knows {COMMAND} or has {HELLO_CFG}"
    if modules and greeting(output) != str(PLAYER):
        return f"{GREETING} is {greeting(output)!r}: the player's config.cfg must win over the defaults file"
    return frame_problem(log, modules) or layer_problem(log, modules)


def dedicated(a: argparse.Namespace, modules: list[str]) -> int:
    from dedicated import Console  # noqa: PLC0415  (Linux only: it reads the server's standard output)

    out = Path(a.out)
    with tempfile.TemporaryDirectory(prefix="kpdm-") as t:
        game, home = Path(t) / "game", Path(t) / "home"
        shutil.copytree(a.game, game)
        home.mkdir()
        # runs after the modules' start-up, between the two assemblies of the asset sources: the first lets a source
        # supply it
        # the early command asks for a reassembly before start-up's second assembly: the call returns 1, and the second
        # assembly takes it in
        (game / "main" / "default.cfg").write_text(
            f"{COMMAND}\nexec {HELLO_CFG}\nexec {SECOND_CFG}\n{ASSETS}\n{REASSEMBLE}\n"
        )
        (game / "main" / DEFAULTS[0]).write_text(DEFAULTS[1])
        (game / "main" / "config.cfg").write_text(f"set {GREETING} {PLAYER}\n")  # the player's own
        c = Console(a.kingpin, game, home, (DEBUG,))  # dedicated 1, noudp 1, ip 127.0.0.1, public 0
        if not c.wait_for(UPSTREAM):
            c.finish(0)
            c.save(out / "dedicated.log")
            print("modules dedicated: FAIL: no start-up line")
            return 1
        # the game-folder change asks for a reassembly from AssetSourcesChanged and GameFolderChanged, which refuse it;
        # then a reassembly of the list as it stands, which the module asks for from a command
        for line in (
            GREETING,
            f"{REFUSE} {' '.join(CHANGE_PLACES)}",
            "game kpdm_other",
            COMMAND,
            f"exec {HELLO_CFG}",
            f"exec {SECOND_CFG}",
            ASSETS,
            REASSEMBLE,
            "quit",
        ):
            c.send(line)
        code = c.finish()
        c.save(out / "dedicated.log")
        found = sorted(home.rglob(LOG))  # the structured log, in the home folder
        log = found[0].read_text(errors="replace").splitlines() if found else []
    if code != 0:
        print(f"modules dedicated: FAIL: the server ended with {code!r}, not 0")
        return 1
    problem = dedicated_problem(c.output, log, modules) or sources_problem(log, modules, DEDICATED_SOURCES)
    if problem:
        print(f"modules dedicated: FAIL: {problem}")
        return 1
    hello = ["example hello", *ASSET_CALLS] if modules else []
    again = ["example reassemble 1"] if modules else []
    # the sources are laid at start-up, again after the configuration files have run, and at the change of game folder,
    # the first module's before the second's, then each module's AssetSourcesChanged (the second was built before it
    # existed and has none), and the last before the modules' GameFolderChanged calls. A reassembly asked for before
    # start-up's second assembly returns 1 and makes no call; one asked for later lays the sources again and tells each
    # module's AssetSourcesChanged, and no GameFolderChanged
    want = [
        *each(modules, "startup"),
        *each(modules, "assetsources"),
        *hello,
        *again,
        *each(modules, "assetsources"),
        *each(modules, "assetsources"),
        *each(modules, "sourceschanged"),
        *each(modules, "gamefolder"),
        *hello,
        *each(modules, "assetsources"),
        *each(modules, "sourceschanged"),
        *again,
        *each(modules, "shutdown", reverse=True),
    ]
    problem = refusal_problem(c.output, CHANGE_PLACES if modules else [])
    if problem:
        print(f"modules dedicated: FAIL: {problem}")
        return 1
    return compare("dedicated", calls(c.output), want, out / "dedicated.log")


def engine(a: argparse.Namespace, modules: list[str]) -> int:
    import play  # noqa: PLC0415

    play.ENGINE_TIMEOUT = ENGINE_RUN_TIMEOUT  # run_engine kills the engine after this, before CTest kills this script
    out = Path(a.out)
    gl = bool(a.gl_driver)  # the real renderer on Mesa, with the renderer parts, or the null renderer, without them
    if gl:
        from run import LLVMPIPE  # noqa: PLC0415  (the replay suite's runner)

        os.environ.update({**LLVMPIPE, **os.environ})  # the engine inherits this process's environment
        os.environ["PATH"] = str(Path(a.gl_driver).resolve().parent) + os.pathsep + os.environ.get("PATH", "")
    # the demo registers a map; at its end (nextserver) the server stops, the game folder changes and the engine quits
    execs = f"exec {HELLO_CFG}\nexec {SECOND_CFG}\n{ASSETS}\n"
    # the module asks for a reassembly from MapRegistering as the demo's map is registered, which upstream refuses
    cfg = (
        f"{COMMAND}\n{GREETING}\n{execs}vid_restart\nwait\nwait\n{REFUSE} mapregistering\ndemomap {DEMO}\n"
        'set nextserver "exec kpdm.cfg"\n'
    )
    defaults = out / DEFAULTS[0]  # no config.cfg: the defaults file's value holds
    defaults.write_text(DEFAULTS[1])
    (out / DEMO).write_bytes(demo())
    # at the demo's end the command asks for a reassembly, which is carried out; the game-folder change asks for one
    # from AssetSourcesChanged and GameFolderChanged, which refuse it
    (out / "kpdm.cfg").write_text(
        f"echo {DEMO_ENDED}\n{REASSEMBLE}\nkillserver\n"
        f"{REFUSE} {' '.join(CHANGE_PLACES)}\ngame kpdm_other\nwait\nquit\n"
    )
    files = ((defaults, f"main/{DEFAULTS[0]}"), (out / DEMO, f"main/demos/{DEMO}"), (out / "kpdm.cfg", "main/kpdm.cfg"))
    settings = ("ip 127.0.0.1", DEBUG)
    if gl:
        settings += (f"gl_driver {Path(a.gl_driver).resolve().as_posix()}", "vid_fullscreen 0", "gl_mode 3")
    log = out / "console.log"
    log.unlink(missing_ok=True)  # run_engine copies the engine's log here only when there is one
    code = play.run_engine(a, cfg, out, files=files, settings=settings)
    lines = log.read_text(errors="replace").splitlines() if log.is_file() else []
    if code != 0:
        print(f"modules engine: FAIL: the engine ended with {code} (see {log})")
        return 1
    if not any(DEMO_ENDED in line for line in lines):
        print(f"modules engine: FAIL: the demo did not reach its end, so no map was registered (see {log})")
        return 1
    if not modules and not (unknown(lines) and no_asset(lines)):
        print(f"modules engine: FAIL: a build without modules knows {COMMAND} or has {HELLO_CFG} (see {log})")
        return 1
    if modules and greeting(lines) != "7":
        print(f"modules engine: FAIL: {GREETING} is {greeting(lines)!r}, not the defaults file's 7 (see {log})")
        return 1
    structured = out / LOG
    log_lines = structured.read_text(errors="replace").splitlines() if structured.is_file() else []
    places = ["mapregistering", *CHANGE_PLACES] if modules else []
    problem = (
        frame_problem(log_lines, modules)
        or layer_problem(log_lines, modules)
        or pose_problem(lines, modules)
        or image_problem(lines, gl=gl)
        or refusal_problem(lines, places)
        or sources_problem(log_lines, modules, ENGINE_SOURCES)
    )
    if problem:
        print(f"modules engine: FAIL: {problem} (see {structured} and {log})")
        return 1

    def ref(call: str, *, reverse: bool = False) -> list[str]:
        return each(modules, call, reverse=reverse) if gl else []

    loaded = [*ref("r_startup"), *each(modules, "renderer")]
    hello = ["example hello", *ASSET_CALLS] if modules else []
    again = ["example reassemble 1"] if modules else []
    want = [
        *loaded,
        *hello,
        *ref("r_shutdown", reverse=True),
        *loaded,
        # KP-RFC 0001 section 8.2: the engine parts register a map before the renderer parts, and the renderer parts
        # hear of the change of the asset sources before the engine parts, whose GameFolderChanged follows their
        # AssetSourcesChanged (the second module was built before that call existed and has none); the asset sources
        # are laid again for the new folder before any of them (the start-up's two assemblies come before the log
        # file is open)
        *each(modules, "mapregistering"),
        *ref("r_mapregistering"),
        # a reassembly at the demo's end (its map is registered, and a demo's map is not checked): the sources are laid
        # again, the renderer parts hear first, then the engine parts, no GameFolderChanged, and the call returns 1
        *each(modules, "assetsources"),
        *ref("r_assetsources"),
        *each(modules, "sourceschanged"),
        *again,
        *each(modules, "assetsources"),
        *ref("r_assetsources"),
        *each(modules, "sourceschanged"),
        *each(modules, "gamefolder"),
        *each(modules, "shutdown", reverse=True),
        *ref("r_shutdown", reverse=True),
    ]
    return compare("engine" + (" (ref_gl)" if gl else ""), calls(lines), want, log)


def renderer(a: argparse.Namespace, modules: list[str]) -> int:
    restart = play_scene(a, RESTART_SCENE, SHOT_FRAME, Path(a.out), count_all=True)
    if isinstance(restart, int):
        return restart
    out, lines = restart
    # the recording registers a map after each start
    starts = [*each(modules, "r_startup"), *each(modules, "r_mapregistering")]
    want = [*starts, *each(modules, "r_shutdown", reverse=True), *starts]
    if compare("renderer", calls(lines), want, out / "replay.log") or pass_failed(lines, out):
        return 1
    if picture(out, modules, SHOT_FRAME, REFHASH, bless=a.bless):
        return 1
    cinematic = play_scene(a, CINEMATIC_SCENE, 1, Path(f"{a.out}_cinematic"), count_all=False)
    if isinstance(cinematic, int):
        return cinematic
    out, lines = cinematic
    if compare("renderer (cinematic)", calls(lines), starts, out / "replay.log") or pass_failed(lines, out):
        return 1
    return picture(out, modules, 1, CINEMATIC_REFHASH, bless=a.bless)


def play_scene(
    a: argparse.Namespace, scene: str, frame: int, out: Path, *, count_all: bool
) -> tuple[Path, list[str]] | int:
    """plays the scene's recording with kpreplay and keeps the shot of frame. count_all counts frames over every
    EndFrame, for a scene with a restart, where the count of world frames starts again. Returns the folder it played
    in and its log's lines, or 1 when kpreplay failed"""
    from run import LLVMPIPE, PATH_MAX, SHOT_PATH  # noqa: PLC0415  (the replay suite's runner, Windows only here)

    # the renderer cuts a long screenshot path, so a deep folder plays in a short one under the temporary folder, as
    # the replay suite's runner does
    if len(str(out / SHOT_PATH)) > PATH_MAX:
        out = Path(tempfile.gettempdir()) / f"kpd{zlib.crc32(str(out).encode()):08x}"
    shutil.rmtree(out, ignore_errors=True)
    args = [
        a.kpreplay,
        "--out",
        str(out),
        "--renderer",
        a.renderer,
        "--recording",
        str(Path(a.scenes) / f"{scene}.refrec"),
        "--game",
        a.game,
        *(["--count-all"] if count_all else []),
        "--frames",
        str(frame),
        "--pictures",  # the shot is kept, to be looked at before a bless
    ]
    env = {**LLVMPIPE, **os.environ}  # Mesa as the replay suite runs it: llvmpipe, never a hardware driver
    if a.gl_driver:
        args += ["--gl-driver", a.gl_driver]
        env["PATH"] = str(Path(a.gl_driver).resolve().parent) + os.pathsep + env.get("PATH", "")
    p = subprocess.run(args, capture_output=True, text=True, errors="replace", env=env, check=False)  # noqa: S603
    if p.returncode != 0:
        print(f"modules renderer: FAIL: kpreplay ended with {p.returncode} on {scene}: {(p.stdout + p.stderr)[-400:]}")
        return 1
    log = out / "replay.log"
    return out, log.read_text(errors="replace").splitlines() if log.is_file() else []


def pass_failed(lines: list[str], out: Path) -> bool:
    """prints the problem pass_problem finds in the lines, with the log's path; true when there is one"""
    problem = pass_problem(lines)
    if problem:
        print(f"modules renderer: FAIL: {problem} (see {out / 'replay.log'})")
    return problem is not None


def picture(out: Path, modules: list[str], frame: int, refhash: Path, *, bless: bool) -> int:
    """the shot of frame with the example's passes against refhash, or written to it with bless; a build without
    modules draws no pass, so its shot is not compared"""
    from run import compare as compare_shots  # noqa: PLC0415
    from run import read_hashes, read_text  # noqa: PLC0415

    if not modules:
        if bless:
            print(f"modules renderer: nothing to bless in {refhash.name}: the build has no modules")
        return 0
    shots = read_text(out / "shots.txt")
    play, tga = read_hashes(shots), out / f"kpshot_{frame}.tga"
    if sorted(play.shots) != [frame]:
        print(f"modules renderer: FAIL: frames {sorted(play.shots)} shot, not {frame} (see {out})")
        return 1
    if bless:
        refhash.write_text("refhash 1\n" + shots, newline="\n")
        print(f"modules renderer: blessed {refhash.name} from {tga}")
        return 0
    ref = read_hashes(read_text(refhash))
    lines, fails = compare_shots(ref, play)
    print(f"modules renderer: picture {'FAIL' if fails else 'ok'}: " + "; ".join(lines) + f" (see {tga})")
    return 1 if fails else 0


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("run", choices=("dedicated", "engine", "renderer"))
    p.add_argument("--kingpin")
    p.add_argument("--renderer")
    p.add_argument("--sdl")
    p.add_argument("--kpreplay")
    p.add_argument("--scenes")
    p.add_argument("--gl-driver")
    p.add_argument("--game", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--modules", default="", help="the build's modules, in order, comma-separated")
    p.add_argument("--bless", action="store_true", help="renderer: write the .refhash files from this run's shots")
    a = p.parse_args()
    Path(a.out).mkdir(parents=True, exist_ok=True)
    modules = [m for m in a.modules.split(",") if m]
    return {"dedicated": dedicated, "engine": engine, "renderer": renderer}[a.run](a, modules)


if __name__ == "__main__":
    sys.exit(main())
