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
"""cmquery.py: the query lines of the collision tests (cmquery.c, tests/README.md, "The loader tests") and the words the
answers are written in: a float is the eight hex digits of its IEEE single, a vector three of them with commas."""

import re
import struct
from collections.abc import Sequence

from loaders.formats.common import FormatError


def single(x: float) -> float:
    """x, which must be exactly a float: a decimal the C library reads to the same value on every platform"""
    if struct.unpack("<f", struct.pack("<f", x))[0] != x:
        msg = f"{x!r} is not exactly a float"
        raise FormatError(msg)
    return x


def num(x: float) -> str:
    """a number of a query line"""
    return repr(single(float(x)))


def vec(x: float, y: float, z: float) -> str:
    """a vector of a query line"""
    return f"{num(x)},{num(y)},{num(z)}"


def bits(x: float) -> str:
    """the answer's word for a float: its bits"""
    return f"{struct.unpack('<I', struct.pack('<f', single(float(x))))[0]:08x}"


def vbits(x: float, y: float, z: float) -> str:
    """the answer's word for a vector"""
    return ",".join(bits(v) for v in (x, y, z))


def trace(
    start: Sequence[float],
    end: Sequence[float],
    mins: Sequence[float] = (0, 0, 0),
    maxs: Sequence[float] = (0, 0, 0),
    *,
    head: str = "world",
    mask: int = -1,
    org: Sequence[float] | None = None,
    ang: Sequence[float] | None = None,
) -> str:
    """a trace (ttrace when an origin or angles are given)"""
    line = f"{'trace' if org is None and ang is None else 'ttrace'} {vec(*start)} {vec(*end)} {vec(*mins)} {vec(*maxs)}"
    line += f" head={head} mask={mask}"
    if org is not None or ang is not None:
        line += f" org={vec(*(org or (0, 0, 0)))} ang={vec(*(ang or (0, 0, 0)))}"
    return line


def otrace(
    start: Sequence[float],
    end: Sequence[float],
    mins: Sequence[float],
    maxs: Sequence[float],
    axes: Sequence[Sequence[float]],
    *,
    head: str = "world",
    mask: int = -1,
    org: Sequence[float] | None = None,
    ang: Sequence[float] | None = None,
) -> str:
    """an oriented trace: the box mins..maxs along its three axes (totrace when an origin or angles are given)"""
    turned = org is not None or ang is not None
    line = f"{'totrace' if turned else 'otrace'} {vec(*start)} {vec(*end)} {vec(*mins)} {vec(*maxs)}"
    line += " " + " ".join(vec(*a) for a in axes) + f" head={head} mask={mask}"
    if turned:
        line += f" org={vec(*(org or (0, 0, 0)))} ang={vec(*(ang or (0, 0, 0)))}"
    return line


def strace(
    start: Sequence[float],
    end: Sequence[float],
    radius: float,
    *,
    head: str = "world",
    mask: int = -1,
    org: Sequence[float] | None = None,
    ang: Sequence[float] | None = None,
) -> str:
    """a sphere trace: the sphere of the radius (tstrace when an origin or angles are given)"""
    turned = org is not None or ang is not None
    line = f"{'tstrace' if turned else 'strace'} {vec(*start)} {vec(*end)} {num(radius)} head={head} mask={mask}"
    if turned:
        line += f" org={vec(*(org or (0, 0, 0)))} ang={vec(*(ang or (0, 0, 0)))}"
    return line


def point_mover() -> str:
    """the words of a point swept against an entity's shape (etrace)"""
    return "point"


def box_mover(mins: Sequence[float], maxs: Sequence[float]) -> str:
    """the words of an upright box mins..maxs swept against an entity's shape"""
    return f"box {vec(*mins)} {vec(*maxs)}"


def obox_mover(mins: Sequence[float], maxs: Sequence[float], axes: Sequence[Sequence[float]]) -> str:
    """the words of a box mins..maxs along its three axes swept against an entity's shape"""
    return f"obox {vec(*mins)} {vec(*maxs)} " + " ".join(vec(*a) for a in axes)


def sphere_mover(radius: float) -> str:
    """the words of a sphere of the radius swept against an entity's shape"""
    return f"sphere {num(radius)}"


def etrace(
    start: Sequence[float],
    end: Sequence[float],
    mover: str,
    shape: tuple[str, Sequence[float], Sequence[float]],
    *,
    org: Sequence[float],
    ang: Sequence[float],
    mask: int = -1,
) -> str:
    """an entity's shape trace: the mover's words (point_mover, box_mover, obox_mover, sphere_mover) against the shape
    (its kind, box or ball, and its mins and maxs in the frame of an entity at org turned by ang)"""
    kind, mins, maxs = shape
    return (
        f"etrace {vec(*start)} {vec(*end)} {mover} kind={kind} {vec(*mins)} {vec(*maxs)} org={vec(*org)} "
        f"ang={vec(*ang)} mask={mask}"
    )


def point(p: Sequence[float], *, head: str = "world") -> str:
    return f"point {vec(*p)} head={head}"


def leaf(p: Sequence[float]) -> str:
    return f"leaf {vec(*p)}"


def leafs(mins: Sequence[float], maxs: Sequence[float], *, n: int, top: bool = True) -> str:
    return f"leafs {vec(*mins)} {vec(*maxs)} n={n} top={int(top)}"


def row(kind: str, cluster: int) -> str:
    """a cluster's visibility row (kind pvs or phs)"""
    return f"{kind} {cluster}"


def box(mins: Sequence[float], maxs: Sequence[float]) -> str:
    return f"box {vec(*mins)} {vec(*maxs)}"


def nohit(end: Sequence[float]) -> dict[str, str]:
    """the answer of a trace that hits nothing: fraction 1, the end point, no plane, the null surface, no contents"""
    return {
        "ss": "0",
        "as": "0",
        "fr": bits(1.0),
        "end": vbits(*end),
        "pn": vbits(0, 0, 0),
        "pd": bits(0.0),
        "pt": "0",
        "ps": "0",
        "pr": "0000:0:0:0000",
        "sn": "",
        "sf": "0",
        "sv": "0",
        "ct": "0",
        "ent": "0",
    }


def parse_answer(line: str) -> tuple[str, dict[str, str]]:
    """an answer line "KIND key=value ..." (a quoted value loses its quotes): the kind and the fields"""
    kind, _, rest = line.partition(" ")
    return kind, {k: v.strip('"') for k, v in re.findall(r'(\w+)=("[^"]*"|\S+)', rest)}


def words_floats(value: str | None) -> list[float] | None:
    """the floats of an answer's word or comma-separated vector of bit words; None when the value is not that"""
    if value is None or not re.fullmatch(r"[0-9a-f]{8}(,[0-9a-f]{8})*", value):
        return None
    return [struct.unpack("<f", bytes.fromhex(w)[::-1])[0] for w in value.split(",")]


def decimal(value: str) -> str:
    """a value of an answer for a person: the floats of a word or a vector of bit words as decimals beside the bits"""
    floats = words_floats(value)
    return value if floats is None else f"{value} ({', '.join(f'{f:g}' for f in floats)})"


def differences(pinned: str, now: str) -> str:
    """the fields in which two answer lines differ, each as pinned -> now"""
    a, b = parse_answer(pinned)[1], parse_answer(now)[1]
    keys = [k for k in {**a, **b} if a.get(k) != b.get(k)]
    return "; ".join(f"{k}: {decimal(a.get(k, '-'))} -> {decimal(b.get(k, '-'))}" for k in keys)


def far_from(word: str | None, floats: Sequence[float], tolerance: float) -> str:
    """the empty string when the answer's float word (or vector of words) is within `tolerance` of each of `floats`,
    else what is wrong"""
    got = words_floats(word)
    if got is None:
        return f"is {word}, not a float or a vector"
    if len(got) != len(floats):
        return f"has {len(got)} components, expected {len(floats)}"
    worst = max(abs(g - f) for g, f in zip(got, floats, strict=True))
    if worst > tolerance:
        have, want = (", ".join(f"{v:g}" for v in vs) for vs in (got, floats))
        return f"is {have}, {worst:g} from {want} (tolerance {tolerance:g})"
    return ""


def f32(x: float) -> float:
    """x rounded to the nearest float, for an input that is not exact in a float"""
    return float(struct.unpack("<f", struct.pack("<f", x))[0])
