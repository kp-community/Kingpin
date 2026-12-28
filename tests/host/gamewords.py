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
"""gamewords.py: a game's stuffed text run by a real client over KPNP and over protocol 32 (tests/README.md,
"host.game_words").

  gamewords.py --generated --kingpin EXE --renderer LIB --game-library LIB --out DIR

Two engine programs on 127.0.0.1 for each run, started as kpnpdl.py --generated starts them: a dedicated server with the
stub game library on the generated content, and a client with the null renderer as its renderer library (SDL's dummy
video and audio drivers), which has the server's map and needs no file. Linux only: it exits 77 (skipped) on Windows,
and with an engine program built without libkpnp.

The stub game stuffs the words of clscenes.game_text_words (the words of the scene kpnp_game_text) to the client from
its ClientBegin, in one message (KP_GAME_SCENE: a real client's time of entry is not known, so no later server frame
can name it), followed by waits that let the client's answers come back and then `error kptest_end`. The client's
settings before the text are the scene's cl lines of frame 1, and its kpgame.cfg is the scene's. The runs:
  kpnp  cl_kpnp 1 against sv_kpnp 1: the connection is KPNP (the client's log has a kpnp.open event)
  p32   cl_kpnp 0: the connection is protocol 32 (it has none)
Each run must have the client print every line of the scene's expected prints (the answers of the stub game's check
words with the values the words set, the lines of the bind and the refusal) and none of its never text; its program
must end with a non-zero status and kptest_end on its output (the server's `error` ran). The check answers the two runs
print must be the same, in the same order. Every program is stopped at the end. The logs of every program go to --out.
The last line gives the seconds the test took."""

import argparse
import re
import shutil
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import clscenes
import kpnpcontent as kc
import kpnpdl

SKIP = 77  # ctest's skip code: Windows, or an engine built without libkpnp
WAITS = 100  # the waits the stuffed text holds before it ends the client: frames in which the answers arrive
END = "kptest_end"
CHECK = "check name=["  # the start of the stub game's answer to a check word
KPNP_MARK = b"kpnp.level"  # text only an engine built with libkpnp holds (the event its client logs)


@dataclass
class Run:
    """one run: its name and the client's output (the console it printed and its log)"""

    name: str
    output: str


def game_scene() -> clscenes.Scene:
    """the stub game's scene for a real client: the words of kpnp_game_text in one message, ending the client"""
    s = clscenes.Scene("a game's stuffed text for a real client")
    clscenes.game_text_words(s, tail="wait;" * WAITS + f"error {END}\n")
    return s


def present(text: str, output: str) -> bool:
    """text is a line of the output, or the end of a line of the log, whole"""
    return re.search(r"(?m)(^|[\s\"=])" + re.escape(text) + r"(?=$|[\s\"])", output) is not None


def answers(output: str) -> list[str]:
    """the stub game's answers the client printed, each once, in order"""
    seen = (x.strip() for x in output.splitlines() if x.strip().startswith(CHECK))
    return list(dict.fromkeys(seen))


def start_client(
    s: kpnpdl.Setup, m: kpnpdl.Generated, name: str, *, over_kpnp: bool, sc: clscenes.Scene
) -> kpnpdl.Engine:
    """a client that has the server's map, its settings before the game's text (the scene's cl lines of frame 1), the
    scene's home files, and connects"""
    root = m.client_root(f"client-{name}")
    game = root / "main"
    (game / "maps").mkdir(parents=True, exist_ok=True)
    (game / "maps" / f"{kc.P32_MAP}.bsp").write_bytes(s.server_files[f"maps/{kc.P32_MAP}.bsp"])
    for rel, data in sc.home_files.items():
        (game / rel).write_text(str(data), newline="\n")
    settings = (*(kpnpdl.KPNP if over_kpnp else (*kpnpdl.CLIENT, "cl_kpnp 0")), "s_initsound 0")
    presets = "".join(line.split(" ", 2)[2] + "\n" for line in sc.cl_lines)  # ("cl FRAME COMMAND")
    return s.start(name, root, settings, presets + s.connect(), [])


def play(s: kpnpdl.Setup, m: kpnpdl.Generated, name: str, *, over_kpnp: bool, sc: clscenes.Scene) -> Run:
    """a server and a client: the client connects, the stuffed text runs and its `error` ends the program"""
    server = m.server(f"server-{name}", ("allow_download 1",), sc.server_lines(), kc.P32_MAP)
    try:
        s.check(name, server.wait_event("kpnp.manifest", kpnpdl.LEVEL_WAIT), "the server logged no kpnp.manifest")
        c = start_client(s, m, name, over_kpnp=over_kpnp, sc=sc)
        c.wait_for(lambda: c.proc.poll() is not None, kpnpdl.WAIT)
    finally:
        s.stop(server)
    code = c.proc.poll()
    s.stop(c)
    output = (Path(s.a.out) / f"{name}.stdout.txt").read_text(errors="replace") + "\n" + c.log()
    s.check(name, code not in (None, 0), f"the client ended with status {code}, not a failure")
    s.check(name, END in output, f"the client's output does not hold {END}")
    spoke = bool(c.events("kpnp.open"))
    s.check(name, spoke == over_kpnp, f"the client {'did not speak' if over_kpnp else 'spoke'} KPNP")
    return Run(name, output)


def check_run(s: kpnpdl.Setup, run: Run, sc: clscenes.Scene) -> None:
    """every expected line is in the run's output, and no never text"""
    for text in sc.prints:
        s.check(run.name, present(text, run.output), f"the client did not print {text!r}")
    for text in sc.never:
        s.check(run.name, text not in run.output, f"the client printed {text!r}")
    s.check(run.name, bool(answers(run.output)), "the client printed no answer of the stub game")


def run_all(s: kpnpdl.Setup, m: kpnpdl.Generated) -> None:
    """the KPNP run, the protocol 32 run, and the answers of the two equal"""
    sc = game_scene()
    runs = [play(s, m, name, over_kpnp=name == "kpnp", sc=sc) for name in ("kpnp", "p32")]
    for run in runs:
        check_run(s, run, sc)
    first, second = (answers(r.output) for r in runs)
    s.check("compare", first == second, f"the answers differ: KPNP {first}, protocol 32 {second}")


def has_kpnp(kingpin: str) -> bool:
    """the engine program holds the KPNP client (a build without libkpnp has none of its event names)"""
    return KPNP_MARK in Path(kingpin).read_bytes()


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--generated", action="store_true", required=True, help="generated content (Linux)")
    p.add_argument("--kingpin", required=True, help="the engine program")
    p.add_argument("--renderer", required=True, help="the null renderer, named as the engine's renderer")
    p.add_argument("--game-library", required=True, help="the stub game library")
    p.add_argument("--out", required=True, help="the programs' logs")
    a = p.parse_args()
    if not kpnpdl.LINUX:
        print("gamewords: Linux only: skipped")
        return SKIP
    if not has_kpnp(a.kingpin):
        print("gamewords: the engine program has no KPNP client: skipped")
        return SKIP
    a.game, a.sdl = None, None
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    start = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="gamewords-", ignore_cleanup_errors=True) as t:
        s = kpnpdl.generated_setup(a, Path(t))
        try:
            run_all(s, kpnpdl.Generated(s))
        finally:
            s.stop(*list(s.engines))
    seconds = time.monotonic() - start
    if s.fails:
        print(f"gamewords: {len(s.fails)} checks failed (the programs' logs are in {out}) in {seconds:.0f} seconds")
        return 1
    print(f"gamewords: ok in {seconds:.0f} seconds")
    return 0


if __name__ == "__main__":
    sys.exit(main())
