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
"""mksave121.py: makes a save with the original Kingpin 1.21 (its kingpin.exe and gamex86.dll, from the retail game
folder) for saveplay.py --original: tests/README.md, "The save test".

The engine runs from a new folder (the retail folder is only its cddir, so nothing in it changes) with this tree's
ref_gl.dll as the renderer and Mesa's software OpenGL: the stock renderer does not start on a current OpenGL library.
This relies on our renderer loading in Kingpin 1.21's kingpin.exe, which it keeps doing for the project's own test tools
only (it is not supported for players). Make the save once and keep it. It opens a window on the desktop for a minute;
1.21 has no in_script, so nothing may be typed in that window while it plays (the mouse is not started). It plays sr1
as saveplay.py's first session does (saveplay.sr1_save), saves the game as orig1 and quits.
The result, in --out: save/orig1 (the save folder) and place.txt (where the player was when it saved).
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import play
import saveplay

sys.path.append(str(Path(__file__).resolve().parents[1] / "replay"))
from run import LLVMPIPE

NAME = "orig1"


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--game", required=True, help="the retail game folder (kingpin.exe 1.21, gamex86.dll, the data)")
    p.add_argument("--renderer", required=True, help="this tree's 32-bit renderer, copied in as ref_gl.dll")
    p.add_argument("--mesa", required=True, help="Mesa's 32-bit OpenGL (opengl32.dll and what it loads)")
    p.add_argument("--out", required=True)
    a = p.parse_args()
    out = Path(a.out)
    with tempfile.TemporaryDirectory(prefix="kpsave121-", ignore_cleanup_errors=True) as base:
        root = Path(base)
        (root / "main").mkdir()
        shutil.copyfile(Path(a.game) / "kingpin.exe", root / "kingpin.exe")
        shutil.copyfile(a.renderer, root / "ref_gl.dll")
        for f in Path(a.mesa).glob("*.dll"):
            shutil.copyfile(f, root / f.name)
        (root / "main" / "t.cfg").write_text(saveplay.script(*saveplay.sr1_save(NAME)))
        args = [
            str(root / "kingpin.exe"),
            "+set",
            "cddir",
            str(Path(a.game).resolve()),
            "+set",
            "gl_driver",
            "opengl32",
        ]
        for setting in (
            "vid_fullscreen 0",
            "gl_mode 3",
            f"fixedtime {play.MSEC}",
            "r_maxfps 0",
            "s_initsound 0",
            "in_initmouse 0",
            "cd_nocd 1",
            "ip 127.0.0.1",
            "deathmatch 0",
            "logfile 2",
        ):
            args += ["+set", *setting.split()]
        env = {**LLVMPIPE, **os.environ}
        code = subprocess.run(  # noqa: S603
            [*args, "+exec", "t.cfg"], cwd=root, env=env, timeout=play.ENGINE_TIMEOUT, check=False
        ).returncode
        places, problems = saveplay.read_log(root / "main" / "qconsole.log")
        if code or problems or "save1" not in places or not (root / "main" / "save" / NAME).is_dir():
            print(f"the engine ended with {code}: {problems[:3]}")
            return 1
        shutil.rmtree(out, ignore_errors=True)
        (out / "save").mkdir(parents=True)
        shutil.copytree(root / "main" / "save" / NAME, out / "save" / NAME)
        (out / "place.txt").write_text(places["save1"] + "\n")
    print(f"made {out / 'save' / NAME}: saved at {places['save1']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
