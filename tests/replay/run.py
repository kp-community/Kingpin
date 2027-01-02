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
"""run.py: generates the replay scenes and their game folder, plays them with kpreplay and checks each scene."""

import argparse
import contextlib
import csv
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zlib
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

from gen import content
from scenes import TILE, Rect, SceneSpec, build, differ_parts, load, same_parts

if sys.platform == "win32":
    import ctypes
    import winreg

LLVMPIPE = {
    "GALLIUM_DRIVER": "llvmpipe",
    "LIBGL_ALWAYS_SOFTWARE": "1",
    "LP_NUM_THREADS": "4",
    "LP_NATIVE_VECTOR_WIDTH": "128",
    "GALLIUM_OVERRIDE_CPU_CAPS": "avx",
}

TGA_HEADER = 18
FLAT_SHARE = 0.98  # a frame with more of its pixels in one colour is not blessed (a broken picture)

# what the renderer says when it does not use a file, or a line of one
REFUSAL = re.compile(
    r"^.*(?:refused|rejected|NOT USED|neither is used|none is read|is not read|is not applied|can't decode|\bignored\b)"
    r".*$",
    re.MULTILINE,
)
REPLAY_SKIPPED = 7  # kpreplay: the game folder is not the data the recording was made on
ALL_SKIPPED = 77  # run.py: every scene was skipped (CTest's SKIP_RETURN_CODE)
OK, FAIL, SKIP = "ok", "FAIL", "skip"

# the frame-trace counters a scene's counts= can name (the renderer's r_frametrace columns)
COUNTERS = {
    "batched": "n_world_surfs_batched",  # surfaces drawn through the world vertex buffer
    "draws": "n_world_draws",  # glDrawElements calls of that path
    "immediate": "n_world_surfs_immediate",  # surfaces drawn one at a time
    "style": "n_surfs_style_rebuilt",  # surfaces rebuilt on the CPU for a changed light style
    "uploads": "n_lightmap_uploads",  # uploads of dynamic lightmap texels
    "rounds": "n_dynamic_page_rounds",  # rounds of the deferred draws with an upload into the dynamic page
    "shader": "n_surfs_via_world_shader",  # surfaces drawn through the world shader
    "shader_entity": "n___of_them_brush_entity_surfs",  # ... of them surfaces of brush entities
    "overlay": "n_map_overlay_surfs_drawn",
    "light_passes": "n_light_passes",  # the frame's scene light passes (each at most 16 lights and 7 cookies)
    "light_cells": "n_light_shadow_cells",  # shadow cells drawn
    "sprites": "n_sprites_visited",  # sprite effects alive in the frame
}
# the renderer cuts a path at 127 characters, and the trace file's name with it
TRACE_FILE = re.compile(r"kplag_ref(\.\w*)?")
TRACE_PATH = Path("gamedir") / "kplag_ref.csv"
# the screenshot command's file: the longest path the renderer writes in a scene's folder (its path buffers hold 127
# characters)
SHOT_PATH = Path("gamedir") / "scrnshot" / "kingpin000.tga"
PATH_MAX = 120

# the GL checks build (KP_GL_CHECKS, gl_debug.c and gl_core.h): the line it opens its log with, and what it reports
CHECKS_LINE = "gl checks build, context: "
AUDIT_LINE = re.compile(r"^.*\bgl audit:.*$", re.MULTILINE)
GL_ERROR_LINE = re.compile(r"^.*\bgl debug: type=error \S.*$", re.MULTILINE)
CLEAN_LIST = Path(__file__).with_name("gl-core-clean.txt")

# IsProcessorFeaturePresent's numbers for the features llvmpipe compiles for
CPU_FEATURES = {"SSE4.1": 37, "SSE4.2": 38, "AVX": 39, "AVX2": 40, "AVX-512F": 41}


def cmd_scenes(outdir: str) -> None:
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)
    specs = load()
    for spec in specs:
        s = build(spec)
        (out / f"{spec.name}.refrec").write_text(s.text(), newline="\n")
        if s.blob:
            (out / f"{spec.name}.refrec.blob").write_bytes(s.blob)
        (out / f"{spec.name}.shots").write_text(",".join(str(n) for n in s.marks))
    print(f"{len(specs)} scenes written to {outdir}")


def expectation(spec: SceneSpec) -> tuple[str, str]:
    """the scene's expectation and its text ("" for picture and survive)"""
    e = spec.expect
    return (e, "") if isinstance(e, str) else e


# ---- hash files ----


@dataclass(frozen=True)
class Shot:
    size: str
    frame: str
    tiles: str

    def tile(self, k: int) -> str:
        """the k-th tile's hash (rows from the bottom)"""
        return self.tiles[4 * k : 4 * k + 4]


@dataclass
class Hashes:
    env: str | None = None
    shots: dict[int, Shot] = field(default_factory=dict)
    results: list[str] = field(default_factory=list)  # what a scene's calls gave, as text (entity pose calls)


def read_hashes(text: str) -> Hashes:
    """the env line, the shots and the result lines of a hash file (or of a play's shots.txt)"""
    out = Hashes()
    for line in text.splitlines():
        if line.startswith("env "):
            out.env = line
        elif line.startswith("result "):
            out.results.append(line)
        m = re.match(r"shot (\d+) (\d+x\d+) frame=(\S+) tiles=(\S+)", line)
        if m:
            out.shots[int(m.group(1))] = Shot(size=m.group(2), frame=m.group(3), tiles=m.group(4))
    return out


def tiles_differing(x: Shot, y: Shot) -> int:
    """the tiles of two shots of one size that differ"""
    return sum(x.tile(k) != y.tile(k) for k in range(len(x.tiles) // 4))


def changed_tiles(ref: Hashes, play: Hashes) -> tuple[int, int]:
    """the tiles of the reference's frames that the play's differ in, and the tiles compared (a frame the play lacks or
    has at another size counts whole)"""
    changed = total = 0
    for n, x in ref.shots.items():
        count = len(x.tiles) // 4
        y = play.shots.get(n)
        total += count
        changed += tiles_differing(x, y) if y and y.size == x.size else count
    return changed, total


def compare(ref: Hashes, play: Hashes) -> tuple[list[str], int]:
    """the play's frames against the reference's; returns the report lines and the number of failed frames"""
    lines, fails = [], 0
    if not ref.shots:
        return ["the hash file has no frames"], 1
    if play.env != ref.env:
        lines.append(f"the hash file's environment: {ref.env}")
        lines.append(f"this play's environment:     {play.env}")
    if play.results != ref.results:
        lines.append("the results of the calls differ:")
        lines += [f"  hash file: {r}" for r in ref.results]
        lines += [f"  this play:  {r}" for r in play.results]
        fails += 1
    for n in sorted(play.shots.keys() - ref.shots.keys()):
        lines.append(f"frame {n}: not in the hash file")
        fails += 1
    for n, x in sorted(ref.shots.items()):
        y = play.shots.get(n)
        if not y:
            lines.append(f"frame {n}: MISSING")
            fails += 1
        elif y.size != x.size:
            lines.append(f"frame {n}: {y.size}, the hash file's is {x.size}")
            fails += 1
        elif y.frame != x.frame:
            lines.append(f"frame {n}: DIFFERENT: {tiles_differing(x, y)} of {len(x.tiles) // 4} tiles")
            fails += 1
        else:
            lines.append(f"frame {n}: same (frame={x.frame})")
    return lines, fails


def read_text(path: Path) -> str:
    try:
        return path.read_text(errors="replace")
    except OSError:
        return ""


# ---- playing ----


@dataclass(frozen=True)
class Play:
    """what every play of a run shares"""

    kpreplay: str
    renderer: str
    game: str
    retail_game: str | None
    scenes: Path
    hashes: Path
    retail_hashes: Path
    out: Path
    bless: bool
    options: list[str]
    env: dict[str, str]
    twins: bool = False  # the retail game is the scratch copy whose pak1.pak holds the maps' QBSP twins
    played: dict[str, Path] = field(default_factory=dict)  # the scenes played and passed so far, in their folders
    gl_audit: bool = False  # a "gl audit:" line in a scene's log fails it (a KP_GL_CHECKS renderer)
    gl_core: bool = False  # the core run: GL errors counted, changed tiles reported (a KP_GL_CHECKS renderer)
    clean: frozenset[str] = frozenset()  # the scenes that must draw with no GL error in the core run
    tiles: dict[str, tuple[int, int]] = field(default_factory=dict)  # a clean scene's changed and compared tiles


def kpreplay(play: Play, args: list[str], out: Path) -> tuple[int, str, str]:
    """one play in a fresh process and an empty output folder; returns its exit code, its output and its log"""
    shutil.rmtree(out, ignore_errors=True)
    p = subprocess.run(  # noqa: S603
        [play.kpreplay, "--out", str(out), *args],
        capture_output=True,
        text=True,
        errors="replace",
        env=play.env,
        check=False,
    )
    return p.returncode, p.stdout + p.stderr, read_text(out / "replay.log")


def replay_again(play: Play, args: list[str], out: Path, first: Hashes) -> tuple[list[str], int]:
    """one more play of the scene, compared with the first; returns the report lines and the number of failures"""
    code, text, _ = kpreplay(play, args, out)
    lines, fails = compare(first, read_hashes(read_text(out / "shots.txt")))
    return ([f"exit {code}", text, *lines], fails + 1) if code != 0 else (lines, fails)


def dominant_share(tga: Path) -> float:
    """the share of a picture's pixels that have its most common colour (kpreplay's TGA: 24-bit, uncompressed)"""
    rgb = tga.read_bytes()[TGA_HEADER:]
    if not rgb:
        return 1.0
    colours = Counter(rgb[k : k + 3] for k in range(0, len(rgb), 3))
    return colours.most_common(1)[0][1] * 3 / len(rgb)


def bless(play: Play, args: list[str], out: Path, hashfile: Path, frames: list[int]) -> tuple[bool, str, str]:
    """writes the hash file from the play in out when the play can be blessed; returns ok, why and the report"""
    shots = read_text(out / "shots.txt")
    first = read_hashes(shots)
    if sorted(first.shots) != frames:
        return False, f"not blessed: frames {sorted(first.shots)} played, the scene asks for {frames}", ""
    flat = [n for n in frames if dominant_share(out / f"kpshot_{n}.tga") > FLAT_SHARE]
    if flat:
        return False, f"not blessed: frames {flat} are one colour over more than {FLAT_SHARE:.0%} of the picture", ""
    lines, fails = replay_again(play, args, out.with_name(out.name + ".play2"), first)
    if fails:
        return False, "not blessed: two plays differ", "\n".join(lines)
    lines, fails = replay_again(play, [*args, "--mark-undrawn"], out.with_name(out.name + ".marked"), first)
    if fails:
        return False, "not blessed: the frames differ with --mark-undrawn (pixels left undrawn)", "\n".join(lines)
    hashfile.parent.mkdir(parents=True, exist_ok=True)
    hashfile.write_text("refhash 1\n" + shots, newline="\n")
    return True, "blessed", ""


def refusals(log: str, expected: str) -> str:
    """what is wrong with the refusals in a picture scene's log: one the scene does not name in refuses=, or the one it
    names missing ("" when neither). A picture of what the renderer refused shows the fallback, and its hash proves
    nothing"""
    for m in REFUSAL.finditer(log):
        if not expected or expected not in m.group(0):
            return f"the renderer refused something: {m.group(0).strip()} (a scene that expects it names it)"
    if expected and expected not in log:
        return f"'{expected}' not in the log"
    return ""


def read_trace(out: Path) -> dict[int, dict[str, int]]:
    """the frame trace's counters of every world frame, by the frame's number (counted from 1 after each
    BeginRegistration, as the scene's shots are)"""
    names = [p for p in (out / "gamedir").glob("kplag_ref*") if TRACE_FILE.fullmatch(p.name)]
    if not names:
        msg = f"{out}: the frame trace was not written"
        raise FileNotFoundError(msg)
    trace: dict[int, dict[str, int]] = {}
    for row in csv.DictReader(read_text(names[0]).splitlines()):
        frame = int(row["wframe"])
        if frame:
            if frame in trace:
                msg = f"world frame {frame} twice in the frame trace (a scene with counts= registers one map)"
                raise ValueError(msg)
            trace[frame] = {k: int(v) for k, v in row.items() if k.startswith("n_")}
    return trace


def check_counts(spec: SceneSpec, out: Path) -> str:
    """the first counter of the scene's counts= that the frame trace does not show ("" when all do)"""
    if not spec.counts:
        return ""
    trace = read_trace(out)
    for frame, want in sorted(spec.counts.items()):
        if frame not in trace:
            return f"frame {frame}: not in the frame trace"
        for name, value in want.items():
            if trace[frame][COUNTERS[name]] != value:
                return f"frame {frame}: {name} is {trace[frame][COUNTERS[name]]}, the scene expects {value}"
    return ""


def check_logs(spec: SceneSpec, log: str) -> str:
    """the first of the scene's logs= lines that the log does not hold after the one before it ("" when all are)"""
    at = 0
    for text in spec.logs:
        at = log.find(text, at)
        if at < 0:
            return f"'{text}' not in the log (in this order)"
    return ""


def whole_tiles(size: str, rect: Rect | None) -> list[int]:
    """the indexes in a shot's tiles string (rows from the bottom) of the whole tiles inside rect (x0, y0, x1, y1 in
    pixels from the top left; None: the whole frame) of a shot of that size; ValueError for a rect outside the frame or
    with no whole tile in it"""
    w, h = (int(n) for n in size.split("x"))
    x0, y0, x1, y1 = rect or (0, 0, w, h)
    if not (0 <= x0 < x1 <= w and 0 <= y0 < y1 <= h):
        msg = f"the region {rect} is not inside the {size} frame"
        raise ValueError(msg)
    cols = -(-w // TILE)
    found = [
        row * cols + col
        for row in range(h // TILE)
        for col in range(w // TILE)
        if x0 <= col * TILE and (col + 1) * TILE <= x1 and y0 <= h - (row + 1) * TILE and h - row * TILE <= y1
    ]
    if not found:
        msg = f"the region {rect} holds no whole {TILE} x {TILE} tile"
        raise ValueError(msg)
    return found


def tiles_equal(a: Shot, b: Shot, rect: Rect | None) -> bool:
    """whether two shots are equal in every whole tile of rect, or the whole frame (rect None)"""
    if a.size != b.size:
        msg = f"the shots are {a.size} and {b.size}: shots of different sizes cannot be compared"
        raise ValueError(msg)
    if rect is None:
        return a.frame == b.frame
    tiles = whole_tiles(a.size, rect)
    return all(a.tile(k) == b.tile(k) for k in tiles)


def shot_pair(shots: Hashes, a: int, b: int) -> tuple[Shot, Shot]:
    """shots a and b of a play; ValueError when one was not played, or when they are one shot"""
    if a == b:
        msg = f"shots {a} and {b} are one shot"
        raise ValueError(msg)
    if a not in shots.shots or b not in shots.shots:
        msg = f"shots {a} and {b} were not both played"
        raise ValueError(msg)
    return shots.shots[a], shots.shots[b]


def known_marks(spec: SceneSpec) -> list[str]:
    """the public issues of the scene's known failures (differ= pairs with an issue)"""
    return sorted({issue for pair in spec.differ if (issue := differ_parts(pair)[3])})


def check_shots(spec: SceneSpec, shots: Hashes) -> str:
    """what is wrong with the scene's same= and differ= pairs: the first same pair that differs, differ pair that is
    equal, or known failure that is now fixed ("" when all hold)"""
    try:
        for same in spec.same:
            a, b, rect = same_parts(same)
            where = f" in {rect}" if rect else ""
            if not tiles_equal(*shot_pair(shots, a, b), rect):
                return f"shots {a} and {b} differ{where}, the scene expects them equal"
        for pair in spec.differ:
            a, b, rect, issue = differ_parts(pair)
            where = f" in {rect}" if rect else ""
            equal = tiles_equal(*shot_pair(shots, a, b), rect)
            if equal and not issue:
                return f"shots {a} and {b} are equal{where}, the scene expects them to differ"
            if issue and not equal:
                return f"shots {a} and {b} differ{where}: fixed: remove the issue mark {issue}"
    except ValueError as e:
        return f"{spec.name}: {e}"
    return ""


def scene_checks(spec: SceneSpec, out: Path, log: str) -> str:
    """what is wrong with a played picture scene besides its hashes: counts, logs, and shots that must be equal or
    differ ("" when nothing)"""
    try:
        counts = check_counts(spec, out)
    except FileNotFoundError as e:
        return str(e)
    return check_logs(spec, log) or counts or check_shots(spec, read_hashes(read_text(out / "shots.txt")))


def same_frames(play: Play, frames: Hashes, hashfile: Path, other: str) -> str:
    """what differs between a play's frames and those of the scene they must equal ("" when nothing): the frames of
    that scene's play in this run, else of its hash file"""
    if other in play.played:
        text = read_text(play.played[other] / "shots.txt")
    else:
        text = read_text(hashfile.with_name(f"{other}.refhash"))
    ref = read_hashes(text).shots
    if not ref:
        return f"no frames of {other} to compare with"
    if sorted(ref) != sorted(frames.shots):
        return f"frames {sorted(frames.shots)}, {other} has {sorted(ref)}"
    for n, x in sorted(frames.shots.items()):
        if (x.size, x.frame) != (ref[n].size, ref[n].frame):
            return f"frame {n} differs from {other}'s"
    return ""


def play_picture(
    play: Play, args: list[str], out: Path, hashfile: Path, frames: list[int], *, spec: SceneSpec
) -> tuple[str, str, str]:
    """checks or blesses a picture scene; returns its status, why and the output"""
    if play.bless and "--pictures" not in args:
        args = [*args, "--pictures"]
    code, text, log = kpreplay(play, args, out)
    if code == REPLAY_SKIPPED:
        return SKIP, "other game data", text
    if code != 0:
        return FAIL, f"exit {code}", text
    why = checks_problem(play, log) or refusals(log, spec.refuses) or scene_checks(spec, out, log)
    if not why and spec.game == "retail":
        why = twins_pak_unread(play, log)
    if not why and spec.same_as:
        why = same_frames(play, read_hashes(read_text(out / "shots.txt")), hashfile, spec.same_as)
        why = f"{'not blessed: ' if play.bless else ''}{why}" if why else ""
    if why:
        return FAIL, why, text
    marks = known_marks(spec)
    known = f" known: {', '.join(marks)}" if marks else ""
    if play.bless:
        ok, why, report = bless(play, args, out, hashfile, frames)
        return (OK, why + known, text + report) if ok else (FAIL, why, text + report)
    ref = read_text(hashfile)
    if not ref:
        return FAIL, f"no hash file {hashfile}", text
    lines, fails = compare(read_hashes(ref), read_hashes(read_text(out / "shots.txt")))
    return FAIL if fails else OK, f"{fails} differences" if fails else known.strip(), text + "\n".join(lines)


def checks_problem(play: Play, log: str) -> str:
    """what the GL checks runs find wrong in a scene's log ("" when nothing): a renderer that is not the checks
    build, or its "gl audit:" lines"""
    if not (play.gl_audit or play.gl_core):
        return ""
    if CHECKS_LINE not in log:
        return f"no '{CHECKS_LINE.strip()}' line in the log (needs a KP_GL_CHECKS renderer)"
    audit = AUDIT_LINE.findall(log)
    return f"{len(audit)} audit lines, the first: {audit[0].strip()}" if play.gl_audit and audit else ""


def core_report(play: Play, spec: SceneSpec, shots: Hashes, hashfile: Path) -> list[str]:
    """a picture scene's changed tiles against its hash file, for the core run (kept in play.tiles for a clean scene)"""
    ref = read_hashes(read_text(hashfile))
    if not ref.shots:
        return [f"no hash file {hashfile}"]
    changed, total = changed_tiles(ref, shots)
    if spec.name in play.clean:
        play.tiles[spec.name] = (changed, total)
    return [f"tiles changed: {changed} of {total}", *compare(ref, shots)[0]]


def core_scene(play: Play, spec: SceneSpec, args: list[str], out: Path, hashfile: Path) -> tuple[str, str, str]:
    """plays a scene in the core run: one in gl-core-clean.txt fails on a GL error or when its play exits with an
    error, any other is reported with its error count; changed tiles are reported, never failed"""
    code, text, log = kpreplay(play, args, out)
    if code == REPLAY_SKIPPED:
        return SKIP, "other game data", text
    errors = GL_ERROR_LINE.findall(log)
    problems = [f"{len(errors)} GL errors"] if errors else []
    if code != 0:
        problems.append(f"exit {code}")
    no_core = f"{CHECKS_LINE}core" not in log
    if no_core:
        problems.append(f"no '{CHECKS_LINE}core' line in the log (needs a KP_GL_CHECKS renderer)")
    report: list[str] = []
    if expectation(spec)[0] == "picture" and code == 0:
        report = core_report(play, spec, read_hashes(read_text(out / "shots.txt")), hashfile)
    status = FAIL if no_core or (problems and spec.name in play.clean) else OK
    why = "; ".join(problems) or (report[0] if report else "")
    return status, why, "\n".join([text, *errors[:5], *report])


def saved_frames(play: Play, spec: SceneSpec) -> tuple[list[int], list[str]]:
    """the frames the scene saves and the kpreplay options that ask for them"""
    if isinstance(spec.shots, str):
        frames = [int(n) for n in read_text(play.scenes / f"{spec.name}.shots").split(",") if n]
        options = ["--count-all"]
    else:
        frames, options = list(spec.shots), []
    if frames:
        options += ["--frames", ",".join(str(n) for n in frames)]
    return frames, options


def scene_out(play: Play, spec: SceneSpec) -> Path:
    """the folder a scene plays in: its own under the run's, or, where the renderer's files (the screenshot, the frame
    trace) would have a path it cuts, one with a short path in the temporary folder"""
    out = play.out / spec.name
    if len(str(out / SHOT_PATH)) <= PATH_MAX:
        return out
    short = Path(tempfile.gettempdir()) / f"kpr{zlib.crc32(str(play.out).encode()):08x}"
    if len(str(short / spec.name / SHOT_PATH)) <= PATH_MAX:
        return short / spec.name
    return short / f"{zlib.crc32(spec.name.encode()):08x}"


def keep_relocated(play: Play, spec: SceneSpec, status: str) -> None:
    """copies the folders of a scene played in a short path (and of its bless's other plays) to the run's folder, where
    a failed scene and the pictures of a bless or of --pictures are looked for"""
    out = scene_out(play, spec)
    if out.parent == play.out or not (status == FAIL or play.bless or "--pictures" in play.options):
        return
    for suffix in ("", ".play2", ".marked"):
        src = out.with_name(out.name + suffix)
        if src.is_dir():
            shutil.copytree(src, play.out / (spec.name + suffix), dirs_exist_ok=True)


def drop_relocated(play: Play, outs: list[Path]) -> None:
    """removes the short-path folders the scenes played in (keep_relocated has copied back what is looked at)"""
    for out in outs:
        if out.parent == play.out:
            continue
        for suffix in ("", ".play2", ".marked"):
            shutil.rmtree(out.with_name(out.name + suffix), ignore_errors=True)
        with contextlib.suppress(OSError):
            out.parent.rmdir()  # not while another run still has a scene in it


def play_scene(play: Play, spec: SceneSpec) -> tuple[str, str, str]:
    """plays a scene and checks its expectation; returns its status, why and the output"""
    out = scene_out(play, spec)
    recording = play.scenes / f"{spec.name}.refrec"
    game, hashes = play.game, play.hashes
    if spec.game == "retail":
        if not play.retail_game:
            return SKIP, "no Kingpin 1.21 folder (--retail-game; CMake: KP_GAME_DIR)", ""
        game, hashes = play.retail_game, play.retail_hashes
    elif spec.game == "effects":
        game = str(content.effects_folder(Path(play.game)))
    args = ["--renderer", play.renderer, "--recording", str(recording), "--game", game, *play.options]
    if spec.api == "retail":
        args.append("--guard")
    frames, frame_options = saved_frames(play, spec)
    args += frame_options
    if play.gl_core:
        return core_scene(play, spec, args, out, hashes / f"{spec.name}.refhash")
    if expectation(spec)[0] == "picture":
        return play_picture(play, args, out, hashes / f"{spec.name}.refhash", frames, spec=spec)
    return play_other(play, spec, args, out)


def play_other(play: Play, spec: SceneSpec, args: list[str], out: Path) -> tuple[str, str, str]:
    """plays a scene that has no picture and checks its expectation; returns its status, why and the output"""
    kind, text = expectation(spec)
    code, text_out, log = kpreplay(play, args, out)
    if code == REPLAY_SKIPPED:
        return SKIP, "other game data", text_out
    ok, why = code == 0, f"exit {code}"
    if ok and (problem := checks_problem(play, log)):
        ok, why = False, problem
    if kind == "refuse" and text not in log:
        ok, why = False, f"{why}; '{text}' not in the log"
    elif kind == "drop" and not ("(as recorded)" in text_out and text in text_out):
        ok, why = False, f"{why}; no recorded drop followed"
    return (OK, "", text_out) if ok else (FAIL, why, text_out)


def cpu() -> str:
    """the CPU llvmpipe compiles for: its name, logical processors and (on Windows) the features that change its code"""
    count = f"{os.cpu_count()} logical processors"
    if sys.platform == "win32":
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
            name = str(winreg.QueryValueEx(key, "ProcessorNameString")[0]).strip()
        present = ctypes.windll.kernel32.IsProcessorFeaturePresent
        features = " ".join(f"{k}={'yes' if present(v) else 'no'}" for k, v in CPU_FEATURES.items())
        return f"{name}, {count}, {features}"
    return f"{platform.processor() or platform.machine()}, {count}"


def kpreplay_options(a: argparse.Namespace) -> list[str]:
    """the kpreplay options every play of the run takes"""
    options = [x for k, v in a.set or [] for x in ("--set", k, v)]
    if a.pictures:
        options.append("--pictures")
    if a.show_window:
        options.append("--show-window")
    if a.data == "any":
        options += ["--data", "any"]
    if a.gl_driver:
        options += ["--gl-driver", a.gl_driver]
    return options


TWINS_PAK_LINE = "pak1.pak: 4 files"  # kpreplay's log line for the twins' pak (the four maps of loaders.retail.MAPS)
copied: list[str] = []


def link_or_copy(src: str, dst: str) -> str:
    """a hard link to src where the volume allows it, else a copy (said once: it can be a gigabyte)"""
    try:
        os.link(src, dst)
    except OSError:
        if not copied:
            print(f"the game folder is copied, not linked: {src}", flush=True)
        copied.append(src)
        shutil.copy2(src, dst)
    return dst


def qbsp_twin_game(retail_game: str, out: Path) -> str:
    """a scratch copy of the Kingpin 1.21 folder, in OUT/qbsp-twins-game, in which each map the retail scenes play is
    its QBSP twin: a pak1.pak that holds them, which is searched before pak0.pak. The given folder is not written"""
    tests = str(Path(__file__).resolve().parent.parent)
    if tests not in sys.path:
        sys.path.insert(0, tests)
    from loaders import retail  # noqa: PLC0415 (the loader tests' module needs Construct; only this option does)
    from loaders.formats import bsp, pak  # noqa: PLC0415

    data, why = retail.read_pak(Path(retail_game))
    if why:
        sys.exit(why)
    files = retail.pak_files(data)
    game = out / "qbsp-twins-game"
    shutil.rmtree(game, ignore_errors=True)
    shutil.copytree(retail_game, game, copy_function=link_or_copy)
    twins = game / "main" / "pak1.pak"  # searched before pak0.pak
    if twins.exists():  # the copy, after copytree: a link to the folder's own file is never written through
        sys.exit(f"{retail_game} has a pak1.pak: the twins' pak needs that name")
    entries = [pak.Entry(f"maps/{name}.bsp", bsp.twin(files[f"maps/{name}.bsp"])) for name in retail.MAPS]
    twins.write_bytes(pak.Pak(entries).build())
    return str(game)


def twins_pak_unread(play: Play, log: str) -> str:
    """what is wrong when a retail play of the twins run did not read the twins' pak ("" when it did)"""
    if play.twins and TWINS_PAK_LINE not in log:
        return "the log has no line for the twins' pak (pak1.pak): the maps played are the retail ones"
    return ""


def read_clean_list() -> frozenset[str]:
    """the scenes gl-core-clean.txt lists (one a line; # starts a comment), each of them a scene of the run"""
    names = frozenset(x for x in (y.split("#")[0].strip() for y in read_text(CLEAN_LIST).splitlines()) if x)
    unknown = names - {spec.name for spec in load()}
    if unknown:
        sys.exit(f"{CLEAN_LIST.name} names scenes that do not exist: {', '.join(sorted(unknown))}")
    return names


def core_summary(play: Play) -> str:
    """the core run's tile report, for the scenes that are clean"""
    changed = {name: c for name, (c, _) in play.tiles.items() if c}
    return (
        f"gl core: {len(play.tiles)} clean picture scenes, {len(changed)} with changed tiles "
        f"({sum(changed.values())} of {sum(t for _, t in play.tiles.values())} tiles)"
    )


def new_play(a: argparse.Namespace) -> Play:
    """what every play of the run shares, from the command line"""
    env = {**LLVMPIPE, **os.environ}
    if a.gl_core:
        env["KP_GL_CORE"] = "1"
    if a.gl_driver:
        env["PATH"] = str(Path(a.gl_driver).resolve().parent) + os.pathsep + env.get("PATH", "")
    return Play(
        kpreplay=str(Path(a.kpreplay).resolve()),
        renderer=a.renderer,
        game=a.game,
        retail_game=qbsp_twin_game(a.retail_game, Path(a.out)) if a.qbsp_twins else a.retail_game,
        scenes=Path(a.scenes),
        hashes=Path(a.hashes),
        retail_hashes=Path(a.retail_hashes),
        out=Path(a.out),
        bless=a.bless,
        options=kpreplay_options(a),
        env=env,
        twins=a.qbsp_twins,
        gl_audit=a.gl_audit,
        gl_core=a.gl_core,
        clean=read_clean_list() if a.gl_core else frozenset(),
    )


def cmd_play(a: argparse.Namespace) -> int:
    only = set(a.only.split(",")) if a.only else None
    play = new_play(a)
    print(f"cpu: {cpu()}", flush=True)
    results, outs, t_all = [], [], time.time()
    for spec in load():
        if (only and spec.name not in only) or (a.qbsp_twins and spec.game != "retail"):
            continue
        t = time.time()
        status, why, text_out = play_scene(play, spec)
        results.append(status)
        if status == OK:
            play.played[spec.name] = scene_out(play, spec)
        keep_relocated(play, spec, status)
        outs.append(scene_out(play, spec))
        kind, text = expectation(spec)
        label = f"{kind} {text}" if text else kind
        print(f"{status:<4} {spec.group:<10} {spec.name:<38} {label:<22} {time.time() - t:5.2f} s  {why}", flush=True)
        if status != OK or a.only:
            for line in [x for x in text_out.splitlines() if x.strip()][-12:]:
                print("        " + line)
    if only and not results:
        print(f"no scene named {a.only}")
        return 1
    drop_relocated(play, outs)
    if a.gl_core:
        print(core_summary(play))
    fails, skips = results.count(FAIL), results.count(SKIP)
    print(f"{len(results)} scenes, {fails} failed, {skips} skipped, {time.time() - t_all:.1f} s")
    if fails:
        return 1
    return ALL_SKIPPED if skips == len(results) else 0


def cmd_list(*, names: bool) -> None:
    for spec in load():
        kind, text = expectation(spec)
        if names:
            print(spec.name, kind, spec.game)
        else:
            label = kind + (" " + text if text else "")
            print(f"{spec.group:<10} {spec.name:<38} {label:<24} {' '.join(spec.doc.split())}")


def main() -> int:
    p = argparse.ArgumentParser(description="The renderer replay tests (tests/README.md).")
    sub = p.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("content", help="write the generated game folder (DIR/main)")
    c.add_argument("dir")
    s = sub.add_parser("scenes", help="write the recordings")
    s.add_argument("outdir")
    y = sub.add_parser("play", help="play the scenes and check them")
    y.add_argument("--kpreplay", required=True, help="the kpreplay executable")
    y.add_argument("--renderer", required=True, help="the renderer library")
    y.add_argument("--game", required=True, help="the generated game folder")
    y.add_argument("--scenes", required=True, help="the recordings' folder")
    y.add_argument("--hashes", required=True, help="the hash files' folder")
    y.add_argument("--out", default="replay-out", help="the plays' output folder")
    y.add_argument("--bless", action="store_true", help="write the hash files")
    y.add_argument("--only", help="the scenes to play, A,B,...")
    y.add_argument("--set", nargs=2, action="append", metavar=("NAME", "VALUE"), help="give a cvar another value")
    y.add_argument("--gl-driver", help="the OpenGL library the renderer loads")
    y.add_argument("--pictures", action="store_true", help="also write the saved frames as TGA")
    y.add_argument("--show-window", action="store_true", help="show the renderer's window")
    y.add_argument("--retail-game", help="a Kingpin 1.21 folder, for the retail scenes")
    y.add_argument("--retail-hashes", default="", help="the retail scenes' hash files' folder")
    y.add_argument("--data", choices=["any"], help="play the retail scenes on any game data")
    y.add_argument(
        "--qbsp-twins",
        action="store_true",
        help="play the retail scenes with each map replaced by its QBSP twin, in a scratch copy of --retail-game "
        "(the hashes are the same; implies --data any)",
    )
    y.add_argument(
        "--gl-audit", action="store_true", help="fail a scene on a 'gl audit:' line (a KP_GL_CHECKS renderer)"
    )
    y.add_argument(
        "--gl-core",
        action="store_true",
        help="the core run: an OpenGL 3.3 core context, GL errors counted, the clean scenes' changed tiles reported "
        "(a KP_GL_CHECKS renderer; does not bless)",
    )
    li = sub.add_parser("list", help="list the scenes")
    li.add_argument("--names", action="store_true", help="name, expectation and data only")
    a = p.parse_args()
    if a.cmd == "play" and a.retail_game and not a.retail_hashes:
        p.error("--retail-game needs --retail-hashes")
    if a.cmd == "play" and a.bless and (a.gl_audit or a.gl_core):
        p.error("--gl-audit and --gl-core do not bless")
    if a.cmd == "play" and a.gl_audit and a.gl_core:
        p.error("--gl-audit and --gl-core are separate runs")
    if a.cmd == "play" and a.qbsp_twins and not (a.retail_game and not a.bless):
        p.error("--qbsp-twins needs --retail-game, and does not bless")
    if a.cmd == "play" and a.qbsp_twins:
        a.data = "any"  # pak1.pak is not in the recordings' data
    if a.cmd == "content":
        content.build(Path(a.dir))
        content.build_effects(Path(a.dir))
    elif a.cmd == "scenes":
        cmd_scenes(a.outdir)
    elif a.cmd == "play":
        return cmd_play(a)
    else:
        cmd_list(names=a.names)
    return 0


if __name__ == "__main__":
    sys.exit(main())
