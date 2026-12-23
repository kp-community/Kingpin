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
"""kpnpcontent.py: the generated content of the KPNP fetch test (kpnpdl.py --generated), as loose files.

The server's game folder: the two-room map in the QBSP layout (MAP), made longer than its lumps by zero bytes after
them so that its fetch takes some seconds at the connection's rate; its textures; the stub game's picture; a model
(MODEL) with a skin, a glTF replacement (GLB) and its .frames (FRAMES) beside it, whose frame counts agree (one each);
a sound (SOUND); a file of length zero (EMPTY); a sound whose path is 64 bytes long (LONG); a sound changed in place
after the level began (CHANGED); a model that is only a glTF file, with its .frames (NEW_GLB, NEW_FRAMES); and the
two-room map in the IBSP layout (P32_MAP), the one protocol 32 can play. The stub game names the models and sounds in
its configuration strings by the scene SCENE (the scene the stub game library reads from KP_GAME_SCENE).

The client's game folder: its own MODEL and SOUND (other bytes than the server's: the server's are fetched and used
for the server's level only) and its own MAP (the two-room map without the padding: likewise). A local game on MAP
then reads the client's files again.
"""

import sys
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[1] / "replay"))
from clscenes import wav
from gen import bsp, content, formats

MAP = "gen_rooms_q"  # the map the KPNP server plays
P32_MAP = "gen_p32"  # the map the protocol 32 server plays
MAP_BYTES = 256 * 1024  # the server's map file, padded to this length
MODEL = "models/gen/kpnp.mdx"
SKIN = "models/gen/kpnp.tga"
GLB = "models/gen/kpnp.glb"
FRAMES = "models/gen/kpnp.frames"
NEW_GLB = "models/gen/kpnpnew.glb"
NEW_FRAMES = "models/gen/kpnpnew.frames"
SOUND = "sound/gen/kpnp.wav"
EMPTY = "sound/gen/empty.wav"
CHANGED = "sound/gen/changed.wav"
HUGE = "sound/gen/huge.wav"  # the file above the client's total (written by kpnpdl.py, sparse)
HUGE_BYTES = (1 << 30) + 1
LONG = "sound/gen/" + "l" * (64 - len("sound/gen/") - len(".wav")) + ".wav"  # 64 bytes: never offered
ONE_FRAME = b"# one state over the model's one frame\nstate idle 0 1 loop\n"


def cs_sound(n: int, path: str) -> str:
    """a scene line that names a sound file in the n-th sound configuration string"""
    return f"sv 0 cs sound {n} {path.removeprefix('sound/')}"


# the stub game's scene: the model and the sounds, named while the level loads
SCENE = [
    f"sv 0 model {MODEL}",
    cs_sound(1, SOUND),
    cs_sound(2, EMPTY),
    cs_sound(3, LONG),
    cs_sound(4, CHANGED),
]
HOSTILE_SCENE = [*SCENE, cs_sound(5, HUGE)]
P32_SCENE = [f"sv 0 model {MODEL}", f"sv 0 model {NEW_GLB}"]


def scene_text(lines: list[str]) -> str:
    return "".join(line + "\n" for line in lines)


def server_map() -> bytes:
    data = bsp.two_rooms(**content.ROOMS["gen_rooms"], qbsp=True)
    return data + bytes(MAP_BYTES - len(data))


def _box(height: int) -> bytes:
    mesh = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, height))], [[(0, 0, 0)]])
    return formats.mdx(mesh, [SKIN])


def server_game(root: Path) -> dict[str, bytes]:
    """writes the server's game folder (root/main): the files the checks name, by path"""
    png = formats.png(16, 16, formats.checker(16, 16, (250, 180, 40), (40, 40, 200), cell=4))
    files = {
        f"maps/{MAP}.bsp": server_map(),
        f"maps/{P32_MAP}.bsp": bsp.two_rooms(**content.ROOMS["gen_rooms"]),
        "pics/gen_icon.tga": content.texture((250, 200, 40), (60, 40, 20), 32, 32),
        MODEL: _box(24),
        SKIN: content.texture((200, 60, 60), (240, 220, 220)),
        GLB: formats.glb_box((-14, -14, 0), (14, 14, 28), png),
        FRAMES: ONE_FRAME,
        NEW_GLB: formats.glb_box((-16, -8, 0), (16, 8, 40), png),
        NEW_FRAMES: ONE_FRAME,
        SOUND: wav(40),
        EMPTY: b"",
        LONG: wav(20),
        CHANGED: wav(30),
    }
    for ts in ("wall", "floor", "ceil", "door", "water", "glass", "fence", "fenceb", "sky"):
        files[f"textures/gen/{ts}.tga"] = content.texture((150, 120, 100), (110, 90, 80))
    for rel, data in files.items():
        content.write(root, rel, data)
    return files


def client_game(root: Path) -> dict[str, bytes]:
    """writes the client's own game folder (root/main): the files the checks name, by path"""
    files = {
        f"maps/{MAP}.bsp": bsp.two_rooms(**content.ROOMS["gen_rooms"], qbsp=True),
        MODEL: _box(40),
        SKIN: content.texture((60, 60, 200), (220, 220, 240)),
        SOUND: wav(60),
    }
    for rel, data in files.items():
        content.write(root, rel, data)
    return files
