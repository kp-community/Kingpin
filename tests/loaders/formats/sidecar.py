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
# ruff: noqa: E501
"""sidecar.py: this project's own text files (.props, .frames, .eject, sound sets): the writers of expected values in the
form kploader writes the parsed definitions (names as %XX where a byte is not a letter, a digit or one of _ . / -, lists
joined with ';', the parts of an item with ':'), the numbers the parser keeps for a `.props` key, and the small files
(sounds, a model) that a text names."""

import re
from collections.abc import Sequence
from dataclasses import dataclass

from loaders.formats import alias, wav
from loaders.formats.alias import quote
from loaders.formats.common import f32

# the keys of a .props file by the number the parser gives them (the RMK_* enum of gl_rmprops.c, in its order)
PROPS_KEYS = (
    "(none)",
    "lighting",
    "lighting directional",
    "lighting rgb",
    "lighting ambient",
    "lighting min",
    "lighting point scale",
    "lighting lights",
    "lighting fullbright",
    "lighting dim",
    "glow",
    "dlight response",
    "normals",
    "shadow",
    "shell normals",
    "shell offset",
    "reflection los",
    "(model last)",
    "skin",
    "skin N",
    "alpha",
    "reflection",
    "reflection strength",
    "specular",
    "metallic",
    "roughness",
    "specular floor",
    "env",
    "env strength",
    "env gain",
    "mr texture",
    "shading",
    "texture scale",
    "texture max size",
    "flow speed",
    "dlight",
    "blend",
    "color",
    "intensity",
    "size",
    "lifetime",
    "fade near",
    "fade far",
    "fog",
    "soft",
    "texture",
    "frames",
    "flip",
    "ramp",
    "width",
    "texture wrap",
    "texture clarity",
    "texture clarity radius",
    "texture sharpen",
)
KINDS = {"model": 0, "image": 1, "effects": 2, "sprite": 3}


def key(name: str) -> int:
    """the number the parser keeps for a key"""
    return PROPS_KEYS.index(name)


def keys(*items: tuple[str, int]) -> str:
    """the `keys` value: each accepted line as number@line"""
    return ";".join(f"{key(name)}@{line}" for name, line in items) or "-"


def g(x: float) -> str:
    """a number as C's %g writes a float"""
    return f"{f32(x):g}"


def pline(
    name: str,
    line: int,
    *,
    ival: int = 0,
    f: Sequence[float] = (),
    path: str = "",
    block: int = 0,
    mat: int = -1,
    matname: str = "",
) -> str:
    """one accepted line as kploader writes it (the `lines` value is these joined with ;)"""
    numbers = ",".join(g(v) for v in f) or "-"
    return f"{key(name)}:{ival}:{len(f)}:{numbers}:{quote(path)}:{line}:{block}:{mat}:{quote(matname)}"


def plines(*items: str) -> str:
    return ";".join(items) or "-"


@dataclass
class Found:
    """a finding the parser reports: the line (0: the whole file), a regular expression its text matches from the start
    (to its end when full), and for the parsers that have them, whether it is a warning"""

    line: int
    text: str
    warn: int | None = None
    full: bool = False


def findings(items: Sequence[Found]) -> str:
    """the `findings` value to match: the items in order, each `line:text` (props) or `line:warn:text` (the others)"""
    if not items:
        return "-"
    parts = []
    for it in items:
        head = f"{it.line}:" if it.warn is None else f"{it.line}:{it.warn}:"
        parts.append(head + re.escape(it.text) + ("" if it.full else "[^;]*"))
    return "re:^" + ";".join(parts) + "$"


def state(name: str, first: int, count: int, flags: int = 0, period: float = 0.0) -> str:
    return f"{quote(name)}:{first}:{count}:{flags}:{g(period)}"


def blend(frm: int, to: int, seconds: float, curve: int = 0) -> str:
    return f"{frm}:{to}:{g(seconds)}:{curve}"


def layer(
    name: str,
    *,
    control: int = 1,
    trigger: int = 0,
    enter: int = 0,
    frames: str = "-",
    io: str = "0.1,0.1,0",
    curve: int = 0,
    mx: int = 4,
    mask: str = "1",
    off: str = "0,0,0",
    ang: str = "0,0,0",
) -> str:
    """one rigid layer as kploader writes it (name:payload:control:offset:angles:trigger:enter:frames:in,out,jitter:curve:
    max:first word of the state mask); the defaults are a hold layer's"""
    return f"{quote(name)}:1:{control}:{off}:{ang}:{trigger}:{enter}:{frames}:{io}:{curve}:{mx}:{mask}"


def shot(
    name: str,
    trigger: int,
    *,
    enter: int = 0,
    frames: str = "-",
    io: str = "0.02,0.1,0",
    mx: int = 4,
    mask: str = "ffffffff",
) -> str:
    """a shot layer, with the shot's defaults (in 0.02 s, out 0.1 s, every state)"""
    return layer(name, control=2, trigger=trigger, enter=enter, frames=frames, io=io, mx=mx, mask=mask)


def event(
    pos: float,
    vol: float,
    sound: str,
    *,
    clip: str = "",
    seconds: float = 0.0,
    line: int = 1,
    kind: int = 0,
    file: str = "",
) -> str:
    """one event as kploader writes it: position:volume:sound:clip:seconds:line:kind:file"""
    return f"{g(pos)}:{g(vol)}:{quote(sound)}:{quote(clip)}:{g(seconds)}:{line}:{kind}:{quote(file)}"


def names_arg(names: Sequence[str]) -> str:
    """the frame names of a model as the `names` argument (separated by |; at most 16 characters each)"""
    return "|".join(names)


# ---- the files a text names ----


def fixtures() -> dict[str, bytes]:
    """the sounds and the model the texts name: sound/gen/a.wav, b.wav, mono and stereo and looped and long ones, an
    .ogg, a file that is not a sound, and models/gen/m.md2"""
    return {
        "sound/gen/a.wav": wav.simple(8),
        "sound/gen/b.wav": wav.simple(8, 1, 11025, 8),
        "sound/gen/c.wav": wav.simple(8),
        "sound/gen/d.wav": wav.simple(8),
        "sound/gen/stereo.wav": wav.simple(8, 2),
        "sound/gen/loop.wav": wav.simple(16, 1, 22050, 16, extra=[wav.cue(4)]),
        "sound/gen/long.wav": wav.simple(31 * 8000, 1, 8000, 8),
        "sound/gen/edge.wav": wav.simple(30 * 8000, 1, 8000, 8),
        "sound/gen/bad.wav": b"this is not a sound",
        "sound/gen/e.ogg": b"OggS not decoded here",
        "sound/gen/only.ogg": b"OggS not decoded here",
        "models/gen/m.md2": alias.minimal().build(),
        "models/gen/m.mdx": alias.minimal(mdx=True).build(),
        "models/gen/m.glb": b"glTF",
        "models/gen/m.md3": b"IDP3",
        "models/gen/m.sp2": b"IDS2",
    }


__all__ = ["KINDS", "PROPS_KEYS", "Found", "fixtures"]
