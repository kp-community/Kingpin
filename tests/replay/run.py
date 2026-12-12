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
"""run.py: generates the content and the synthetic scenes, plays them with kpreplay and checks each scene's
expectation.

    run.py content DIR                                   the generated game folder (DIR/main)
    run.py scenes OUTDIR                                 the recordings (OUTDIR/NAME.refrec, .refrec.blob, .shots)
    run.py play --kpreplay EXE --renderer LIB --game DIR --scenes OUTDIR --hashes DIR [--bless] [--only A,B]
               [--out DIR] [--set NAME VALUE]... [--gl-driver LIB] [--pictures] [--show-window]
               [--retail-game DIR --retail-hashes DIR [--data any]]
    run.py list [--names]                                the scenes (--names: one "name expectation game" per line)

play: picture scenes are checked against DIR/NAME.refhash, or blessed into it (--bless: the play must give every frame
the scene asks for, none of them one colour over more than 98% of the picture, a second play
in a fresh process must give the same frames, and a third play with gl_clear 1 must give them too, so no pixel is left
undrawn); survive scenes must end with exit 0; refuse scenes must print their text; drop scenes must have the recorded
ERR_DROP followed. --gl-driver: the OpenGL library the renderer loads (its folder goes on PATH, for the libraries beside
it). --pictures: the saved frames are also written as OUT/NAME/kpshot_N.tga (a bless always writes them).
--show-window: the renderer's window is shown (it is hidden and takes no focus by default).

The retail scenes (game="retail") draw the Kingpin 1.21 data of --retail-game DIR (the game's folder, with main/)
and are checked against --retail-hashes DIR. Without --retail-game they are skipped; kpreplay skips one when the
folder is not the data the scene lists (another pak0.pak, another pak, a loose file it reads that differs or that the
list does not hold), and lists those files; --data any plays them anyway. A scene with api="retail" is played with
kpreplay --guard. Exit 0 when every scene passed or was skipped, 77 when every one was skipped, 1 when one failed.

A picture scene passes when it gives the hash file's frames, each with the hash file's hash. A frame that differs is
reported with the number of 32x32 tiles that differ, and with both env lines (system, GL renderer and version, llvmpipe
threads, vector width and CPU features) when the play's is not the hash file's. A hash file without frames fails.

llvmpipe runs with LP_NUM_THREADS=4, LP_NATIVE_VECTOR_WIDTH=128 and GALLIUM_OVERRIDE_CPU_CAPS=avx (no AVX-512, so CPUs
with and without it compile the same code) unless the environment sets them. play first prints the CPU (on Windows with
the features that change the code llvmpipe compiles).
Standard library only.
"""

import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

from gen import content
from scenes import SceneSpec, build, load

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

REPLAY_SKIPPED = 7  # kpreplay: the game folder is not the data the recording was made on
ALL_SKIPPED = 77  # run.py: every scene was skipped (CTest's SKIP_RETURN_CODE)
OK, FAIL, SKIP = "ok", "FAIL", "skip"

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


@dataclass
class Hashes:
    env: str | None = None
    shots: dict[int, Shot] = field(default_factory=dict)


def read_hashes(text: str) -> Hashes:
    """the env line and the shots of a hash file (or of a play's shots.txt)"""
    out = Hashes()
    for line in text.splitlines():
        if line.startswith("env "):
            out.env = line
        m = re.match(r"shot (\d+) (\d+x\d+) frame=(\S+) tiles=(\S+)", line)
        if m:
            out.shots[int(m.group(1))] = Shot(size=m.group(2), frame=m.group(3), tiles=m.group(4))
    return out


def compare(ref: Hashes, play: Hashes) -> tuple[list[str], int]:
    """the play's frames against the reference's; returns the report lines and the number of failed frames"""
    lines, fails = [], 0
    if not ref.shots:
        return ["the hash file has no frames"], 1
    if play.env != ref.env:
        lines.append(f"the hash file's environment: {ref.env}")
        lines.append(f"this play's environment:     {play.env}")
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
            tiles = sum(x.tiles[k : k + 4] != y.tiles[k : k + 4] for k in range(0, len(x.tiles), 4))
            lines.append(f"frame {n}: DIFFERENT: {tiles} of {len(x.tiles) // 4} tiles")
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
    """writes the hash file from the play in out (with its pictures) when every frame the scene asks for is there,
    none is one colour almost everywhere, a second play gives the same frames and a third with gl_clear 1 (which
    clears the screen before each frame) does too; returns ok, why and the report"""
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
    lines, fails = replay_again(play, [*args, "--set", "gl_clear", "1"], out.with_name(out.name + ".clear"), first)
    if fails:
        return False, "not blessed: the frames differ with gl_clear 1 (pixels left undrawn)", "\n".join(lines)
    hashfile.parent.mkdir(parents=True, exist_ok=True)
    hashfile.write_text("refhash 1\n" + shots, newline="\n")
    return True, "blessed", ""


def play_picture(play: Play, args: list[str], out: Path, hashfile: Path, frames: list[int]) -> tuple[str, str, str]:
    """checks or blesses a picture scene; returns its status, why and the output"""
    if play.bless and "--pictures" not in args:
        args = [*args, "--pictures"]
    code, text, _ = kpreplay(play, args, out)
    if code == REPLAY_SKIPPED:
        return SKIP, "other game data", text
    if code != 0:
        return FAIL, f"exit {code}", text
    if play.bless:
        ok, why, report = bless(play, args, out, hashfile, frames)
        return OK if ok else FAIL, why, text + report
    ref = read_text(hashfile)
    if not ref:
        return FAIL, f"no hash file {hashfile}", text
    lines, fails = compare(read_hashes(ref), read_hashes(read_text(out / "shots.txt")))
    return FAIL if fails else OK, f"{fails} differences" if fails else "", text + "\n".join(lines)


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


def play_scene(play: Play, spec: SceneSpec) -> tuple[str, str, str]:
    """plays a scene and checks its expectation; returns its status, why and the output"""
    kind, text = expectation(spec)
    out = play.out / spec.name
    recording = play.scenes / f"{spec.name}.refrec"
    game, hashes = play.game, play.hashes
    if spec.game == "retail":
        if not play.retail_game:
            return SKIP, "no Kingpin 1.21 folder (--retail-game; CMake: KP_GAME_DIR)", ""
        game, hashes = play.retail_game, play.retail_hashes
    args = ["--renderer", play.renderer, "--recording", str(recording), "--game", game, *play.options]
    if spec.api == "retail":
        args.append("--guard")
    frames, frame_options = saved_frames(play, spec)
    args += frame_options
    if kind == "picture":
        return play_picture(play, args, out, hashes / f"{spec.name}.refhash", frames)

    code, text_out, log = kpreplay(play, args, out)
    if code == REPLAY_SKIPPED:
        return SKIP, "other game data", text_out
    ok, why = code == 0, f"exit {code}"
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


def cmd_play(a: argparse.Namespace) -> int:
    only = set(a.only.split(",")) if a.only else None
    env = {**LLVMPIPE, **os.environ}
    if a.gl_driver:
        env["PATH"] = str(Path(a.gl_driver).resolve().parent) + os.pathsep + env.get("PATH", "")
    play = Play(
        kpreplay=str(Path(a.kpreplay).resolve()),
        renderer=a.renderer,
        game=a.game,
        retail_game=a.retail_game,
        scenes=Path(a.scenes),
        hashes=Path(a.hashes),
        retail_hashes=Path(a.retail_hashes),
        out=Path(a.out),
        bless=a.bless,
        options=kpreplay_options(a),
        env=env,
    )
    print(f"cpu: {cpu()}", flush=True)
    results, t_all = [], time.time()
    for spec in load():
        if only and spec.name not in only:
            continue
        t = time.time()
        status, why, text_out = play_scene(play, spec)
        results.append(status)
        kind, text = expectation(spec)
        label = f"{kind} {text}" if text else kind
        print(f"{status:<4} {spec.group:<10} {spec.name:<38} {label:<22} {time.time() - t:5.2f} s  {why}", flush=True)
        if status != OK or a.only:
            for line in [x for x in text_out.splitlines() if x.strip()][-12:]:
                print("        " + line)
    if only and not results:
        print(f"no scene named {a.only}")
        return 1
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
    p = argparse.ArgumentParser()
    sub = p.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("content")
    c.add_argument("dir")
    s = sub.add_parser("scenes")
    s.add_argument("outdir")
    y = sub.add_parser("play")
    y.add_argument("--kpreplay", required=True)
    y.add_argument("--renderer", required=True)
    y.add_argument("--game", required=True)
    y.add_argument("--scenes", required=True)
    y.add_argument("--hashes", required=True)
    y.add_argument("--out", default="replay-out")
    y.add_argument("--bless", action="store_true")
    y.add_argument("--only")
    y.add_argument("--set", nargs=2, action="append")
    y.add_argument("--gl-driver")
    y.add_argument("--pictures", action="store_true")
    y.add_argument("--show-window", action="store_true")
    y.add_argument("--retail-game")
    y.add_argument("--retail-hashes", default="")
    y.add_argument("--data", choices=["any"])
    li = sub.add_parser("list")
    li.add_argument("--names", action="store_true")
    a = p.parse_args()
    if a.cmd == "play" and a.retail_game and not a.retail_hashes:
        p.error("--retail-game needs --retail-hashes")
    if a.cmd == "content":
        content.build(Path(a.dir))
    elif a.cmd == "scenes":
        cmd_scenes(a.outdir)
    elif a.cmd == "play":
        return cmd_play(a)
    else:
        cmd_list(names=a.names)
    return 0


if __name__ == "__main__":
    sys.exit(main())
