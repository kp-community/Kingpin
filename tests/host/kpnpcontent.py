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
(MODEL) with a skin, and a glTF file (GLB) and its .frames (FRAMES) beside it, which a server never offers beside an
original; a sound (SOUND); a file of length zero (EMPTY), which a server does not list; a sound whose path is 64 bytes
long (LONG); a sound changed in place after the level began (CHANGED); a model that is only a glTF file, with its
.frames and .eject (NEW_GLB, NEW_FRAMES, NEW_EJECT), and one the client has an original of (OWN_GLB beside the
client's OWN); an MD3 model of its own (NEW_MD3) whose two surfaces name an image with no type (NEW_MD3_TGA, asked as
a .tga) and a .png (NEW_MD3_PNG); the many small sounds of the "many" run (MANY); and the two-room map in the IBSP
layout (P32_MAP), the one protocol 32 can play. The stub game names the models and sounds in its configuration strings
by a scene (SCENE, and the others below: the scene the stub game library reads from KP_GAME_SCENE).

The nine textures have the same bytes, so one hash is fetched once and the store's commit of each other entry is a
commit onto content already stored: on Linux this is the system's run of that case (the Windows rename's is a unit
case of the store).

The client's game folder: its own MODEL and SOUND (other bytes than the server's: the server's are fetched and used
for the server's level only), its own MAP (the two-room map without the padding: likewise), and OWN, the original of
OWN_GLB. A local game on MAP then reads the client's files again.
"""

import struct
import sys
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[1] / "replay"))
from clscenes import wav
from gen import bsp, content, formats

RATE = 25000  # a client's default rate, in bytes a second: the fetches below take their time from it
MAP = "gen_rooms_q"  # the map the KPNP server plays
P32_MAP = "gen_p32"  # the map the protocol 32 server plays
MAP_BYTES = 10 * RATE  # the server's map file, padded to this length: ten seconds of fetch
MODEL = "models/gen/kpnp.mdx"
SKIN = "models/gen/kpnp.tga"
GLB = "models/gen/kpnp.glb"
FRAMES = "models/gen/kpnp.frames"
NEW_GLB = "models/gen/kpnpnew.glb"
NEW_FRAMES = "models/gen/kpnpnew.frames"
NEW_EJECT = "models/gen/kpnpnew.eject"
OWN = "models/gen/own.mdx"  # the client's own original
OWN_GLB = "models/gen/own.glb"  # the server's, a model of its own there
NEW_MD3 = "models/gen/kpnpq3.md3"
NEW_MD3_TGA = "models/gen/q3skin"  # named without a type: the image is a .tga
NEW_MD3_PNG = "models/gen/q3eyes.png"
SOUND = "sound/gen/kpnp.wav"
EMPTY = "sound/gen/empty.wav"
CHANGED = "sound/gen/changed.wav"
HUGE = "sound/gen/huge.wav"  # the file above the client's total (written by kpnpdl.py, sparse)
HUGE_BYTES = (1 << 30) + 1
LONG = "sound/gen/" + "l" * (64 - len("sound/gen/") - len(".wav")) + ".wav"  # 64 bytes: never offered
MANY = [f"sound/gen/many/{i:03}.wav" for i in range(1, 241)]  # the "many" run's sounds, in configuration strings 1-240
ONE_FRAME = b"# one state over the model's one frame\nstate idle 0 1 loop\n"
NEW_ONE_FRAME = b"# the glTF-only model's one frame\nstate idle 0 1 loop\n"


def cs_sound(n: int, path: str) -> str:
    """a scene line that names a sound file in the n-th sound configuration string"""
    return f"sv 0 cs sound {n} {path.removeprefix('sound/')}"


# the stub game's scene: the models and the sounds, named while the level loads
SCENE = [
    f"sv 0 model {MODEL}",
    f"sv 0 model {NEW_GLB}",
    f"sv 0 model {OWN_GLB}",
    cs_sound(1, SOUND),
    cs_sound(2, EMPTY),
    cs_sound(3, LONG),
    cs_sound(4, CHANGED),
]
HOSTILE_SCENE = [*SCENE, cs_sound(5, HUGE)]
MANY_SCENE = [cs_sound(i, path) for i, path in enumerate(MANY, 1)]
# protocol 32: a model the client has (with a glTF file named directly, which it must not ask for), and two models of
# their own: a glTF file with both sidecars, an MD3 with its two images
P32_SCENE = [f"sv 0 model {MODEL}", f"sv 0 model {GLB}", f"sv 0 model {NEW_GLB}", f"sv 0 model {NEW_MD3}"]


def scene_text(lines: list[str]) -> str:
    return "".join(line + "\n" for line in lines)


def server_map() -> bytes:
    data = bsp.two_rooms(**content.ROOMS["gen_rooms"], qbsp=True)
    return data + bytes(MAP_BYTES - len(data))


def _mesh(height: int) -> formats.AliasMesh:
    return formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, height))], [[(0, 0, 0)]])


def _box(height: int) -> bytes:
    return formats.mdx(_mesh(height), [SKIN])


def md3_two_images(first: str, second: str) -> bytes:
    """an MD3 of two surfaces, each naming its own image (formats.md3 makes one: its surface is taken twice)"""
    mesh = _mesh(32)
    a, b = formats.md3(mesh, first), formats.md3(mesh, second)
    surf_at = 108 + 56 * len(mesh.frames)  # the header, then the frames, then the surface
    head = bytearray(a[:surf_at])
    surfaces = a[surf_at:] + b[surf_at:]
    struct.pack_into("<i", head, 84, 2)  # the surfaces
    struct.pack_into("<i", head, 104, surf_at + len(surfaces))  # the file's end
    return bytes(head) + surfaces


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
        NEW_FRAMES: NEW_ONE_FRAME,
        NEW_EJECT: b"# the glTF-only model's casing\neject 0 0 4\n",
        OWN_GLB: formats.glb_box((-10, -10, 0), (10, 10, 30), png),
        NEW_MD3: md3_two_images(NEW_MD3_TGA, NEW_MD3_PNG),
        f"{NEW_MD3_TGA}.tga": content.texture((90, 200, 90), (20, 60, 20)),
        NEW_MD3_PNG: formats.png(8, 8, formats.checker(8, 8, (240, 240, 240), (20, 20, 20), cell=2)),
        SOUND: wav(40),
        EMPTY: b"",
        LONG: wav(20),
        CHANGED: wav(30),
        **{path: f"RIFF generated sound {i}".encode() for i, path in enumerate(MANY, 1)},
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
        OWN: _box(30),
    }
    for rel, data in files.items():
        content.write(root, rel, data)
    return files
