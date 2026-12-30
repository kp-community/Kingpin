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
"""refsource.py: facts about the renderer read from its sources as text: the surface and entity flags it reads, the
cvars it registers and where it takes a face's picture. The draw-path check (drawpaths_check.py) holds them against the
draw-path map."""

import re
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

HEADERS = ("game/q_shared.h", "ref_gl/gl_model.h")  # where the surface flags are defined
SOURCES = "ref_gl"  # the renderer's sources: every .c file of the folder

# a comment, or a string or character literal (kept, so that a comment's text inside one is not taken as a comment)
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.DOTALL)
DEFINE = re.compile(r"^\s*#\s*define\s+(\w+)\b(?!\()[ \t]*(.*)$", re.MULTILINE)
CVAR_GET = re.compile(r'Cvar_Get\s*\(\s*"([^"]*)"\s*,\s*"([^"]*)"')
# a row of r_cvars: { &var, "name", "value", flags }
CVAR_ROW = re.compile(r'\{\s*&\s*\w+\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"')
TEXINFO_DECL = re.compile(r"\bmtexinfo_t\b([^;(){}]*)")  # an mtexinfo_t declaration's declarators
POINTER = re.compile(r"\*\s*(\w+)")
WRITE = re.compile(r"\s*=(?!=)")


@dataclass(frozen=True)
class Define:
    name: str
    value: str  # the define's text
    header: str
    members: tuple[str, ...]  # the flags a composite define is made of (empty for a flag of its own)


@dataclass(frozen=True)
class Site:
    file: str  # the file's name in ref_gl
    function: str  # the function (or the variable a file-scope initializer sets)


@dataclass(frozen=True)
class Registration:
    name: str
    default: str
    file: str


def without_comments(text: str, *, keep_strings: bool = True) -> str:
    """the text with its comments taken out (a comment becomes a space, keeping the line count), and its string and
    character literals emptied unless keep_strings is True"""

    def replacement(m: re.Match[str]) -> str:
        t = m.group(0)
        if t.startswith("/"):
            return " " + "\n" * t.count("\n")
        return t if keep_strings else t[0] * 2

    return TOKEN.sub(replacement, text)


def top_level_blocks(text: str) -> list[tuple[str, str]]:
    """each top-level brace block of a C text without comments or strings, as (name, its text from the end of the block
    before): a function, or the variable an initializer sets ("" for a struct or enum)"""
    out: list[tuple[str, str]] = []
    depth, start, opened = 0, 0, 0
    for k, c in enumerate(text):
        if c == "{":
            if depth == 0:
                opened = k
            depth += 1
        elif c == "}" and depth:
            depth -= 1
            if depth == 0:
                head = text[start:opened]
                out.append((block_name(head), text[start : k + 1]))
                start = k + 1
        elif c == ";" and depth == 0:
            start = k + 1
    return out


def block_name(head: str) -> str:
    """the name of a top-level block from the text before its brace: the function it defines, or the variable an
    initializer sets ("" when neither: a struct or enum)"""
    head = re.sub(r"^\s*#.*$", "", head, flags=re.MULTILINE)
    m = re.search(r"(\w+)\s*\([^()]*(?:\([^()]*\)[^()]*)*\)\s*$", head)
    if m and "=" not in head:
        return m.group(1)
    m = re.search(r"(\w+)\s*(?:\[[^\]]*\]\s*)*=\s*$", head)
    return m.group(1) if m else ""


def sources(root: Path) -> list[Path]:
    return sorted((root / SOURCES).glob("*.c"))


def defines(root: Path, prefix: str, files: list[Path]) -> dict[str, Define]:
    """every #define of a name with the prefix in the files, with the flags each composite one is made of"""
    pattern = re.compile(rf"\b{prefix}\w*")
    found: dict[str, Define] = {}
    for path in files:
        for m in DEFINE.finditer(without_comments(path.read_text(errors="replace"))):
            name, body = m.group(1), m.group(2).strip()
            if pattern.fullmatch(name):
                found[name] = Define(name, body, path.relative_to(root).as_posix(), tuple(pattern.findall(body)))
    for name, d in list(found.items()):  # members of members (a composite of composites)
        flat = expand(d.members, found)
        found[name] = Define(d.name, d.value, d.header, tuple(flat))
    return found


def expand(names: Sequence[str], known: dict[str, Define], seen: frozenset[str] = frozenset()) -> list[str]:
    """the flags the names stand for: a composite define's members, a flag itself"""
    out: list[str] = []
    for n in names:
        d = known.get(n)
        if d and d.members and n not in seen:
            out += expand(d.members, known, seen | {n})
        elif n not in out:
            out.append(n)
    return sorted(set(out))


def surf_flags(root: Path) -> dict[str, Define]:
    """the SURF_ defines of the two headers that hold them (the map's texinfo flags, the renderer's face flags)"""
    return defines(root, "SURF_", [root / h for h in HEADERS])


def flag_reads(root: Path, prefix: str) -> dict[str, set[Site]]:
    """every flag with the prefix ("SURF_" or "RF") that a renderer .c file names outside a #define, with the functions
    that name it; a composite define stands for its members"""
    pattern = r"RF2?_" if prefix == "RF" else prefix
    files = sources(root)
    known = defines(root, pattern, [root / h for h in HEADERS] + sorted((root / SOURCES).glob("*.h")) + files)
    word = re.compile(rf"\b{pattern}\w+")
    reads: dict[str, set[Site]] = {}
    for path in files:
        text = DEFINE.sub("", without_comments(path.read_text(errors="replace"), keep_strings=False))
        for name, body in top_level_blocks(text):
            for flag in expand(word.findall(body), known):
                reads.setdefault(flag, set()).add(Site(path.name, name))
    return reads


def cvars(root: Path) -> dict[str, list[Registration]]:
    """every cvar the renderer registers (a row of r_cvars, or a Cvar_Get call), each registration with its default and
    file; a cvar registered more than once keeps every registration"""
    found: dict[str, list[Registration]] = {}
    for path in sources(root):
        text = without_comments(path.read_text(errors="replace"))
        for pattern in (CVAR_ROW, CVAR_GET):
            for m in pattern.finditer(text):
                found.setdefault(m.group(1), []).append(Registration(m.group(1), m.group(2), path.name))
    return found


def picture_picks(root: Path) -> set[Site]:
    """the functions that read a face's picture straight from its texinfo: texinfo->image or texinfo[i].image, or the
    same through any mtexinfo_t pointer the function declares (an assignment to it is not a read)"""
    sites: set[Site] = set()
    for path in sources(root):
        for name, body in top_level_blocks(without_comments(path.read_text(errors="replace"), keep_strings=False)):
            names = {"texinfo", *(p for decl in TEXINFO_DECL.findall(body) for p in POINTER.findall(decl))}
            reads = rf"\b(?:{'|'.join(sorted(names))})\s*(?:\[[^\]]*\]\s*)?(?:->|\.)\s*image\b"
            for m in re.finditer(reads, body):
                if not WRITE.match(body, m.end()):
                    sites.add(Site(path.name, name))
    return sites
