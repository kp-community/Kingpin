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
"""build.py: builds the movement modules the tests run and writes each as a C header.

  build.py [--check]

Two modules, from the table TARGETS:
- the test module, move_wasm.h: the engine's own qcommon/pmove.c and game/q_shared.c (the linker keeps only what
  pmove.c calls), kmath.c and move.c;
- the example vehicle module, vehicle/vehicle_wasm.h: vehicle/vmath.c and vehicle/vehicle.c (MIT).
Each is compiled by clang for wasm32 (WebAssembly 1.0 and mutable globals) and linked by wasm-ld with one 64 KiB page
of memory and a 16 KiB stack. A header holds its module's bytes, so every test gets the same module whatever compiler
builds the tests, and a SHA-256 of its sources and switches.

--check first compares each header's SHA-256 of the sources with the sources as they are now, and fails (1) when they
changed or a header is missing. Then it rebuilds both modules and compares them with the headers: it exits 1 on a
difference, else 77 (skipped) where the clang and wasm-ld that made a header (their versions are in its first comment)
are not installed."""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
from dataclasses import dataclass
from pathlib import Path

SKIP = 77
HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
COMPILE = [
    "--target=wasm32",
    "-mcpu=mvp",
    "-mmutable-globals",
    "-O2",
    "-ffreestanding",
    "-fno-builtin",
    "-nostdlib",
    "-ffp-contract=off",
    "-fno-strict-aliasing",
    "-fwrapv",
    "-Wall",
    "-Wextra",
    "-Wno-sign-compare",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers",
    "-Wno-missing-braces",
]
LINK = [
    "--no-entry",
    "--export=__stack_pointer",
    "-z",
    "stack-size=16384",
    "--stack-first",
    "--strip-all",
    "--initial-memory=65536",
    "--max-memory=65536",
]
TOOLS = (("CLANG", "clang"), ("WASM_LD", "wasm-ld"))
LLVM_DIRS = (r"C:\Program Files\LLVM\bin", r"C:\Program Files (x86)\LLVM\bin")


@dataclass(frozen=True)
class Target:
    """A module: what it is called in its header's first line, the header, the prefix of the header's names, its
    sources (from the repository's root, the engine's first), the other files its bytes depend on, and the include
    switches it compiles with."""

    title: str
    header: Path
    prefix: str
    sources: tuple[str, ...]
    inputs: tuple[str, ...]
    includes: tuple[str, ...]
    engine: tuple[str, ...] = ()

    def digest(self) -> str:
        """SHA-256 over the module's sources, the other files its bytes depend on, and the compiler and linker
        switches"""
        h = hashlib.sha256()
        for name in [*self.sources, *self.inputs]:
            h.update(name.encode() + b"\0" + (ROOT / name).read_bytes() + b"\0")
        h.update("\0".join([*COMPILE, *LINK]).encode())
        return h.hexdigest()


TARGETS = (
    Target(
        title="The test movement module",
        header=HERE / "move_wasm.h",
        prefix="MOVE_WASM",
        sources=("qcommon/pmove.c", "game/q_shared.c", "tests/movecode/kmath.c", "tests/movecode/move.c"),
        # besides the sources: the interface and the stand-in system headers
        inputs=(
            "qcommon/kpmovecode.h",
            *sorted(f"tests/movecode/sysinc/{f.name}" for f in (HERE / "sysinc").iterdir()),
        ),
        includes=("-isystem", str(HERE / "sysinc"), "-I", str(ROOT)),
        engine=("qcommon/pmove.c", "game/q_shared.c"),
    ),
    Target(
        title="The example vehicle movement module",
        header=HERE / "vehicle" / "vehicle_wasm.h",
        prefix="VEHICLE_WASM",
        sources=("tests/movecode/vehicle/vmath.c", "tests/movecode/vehicle/vehicle.c"),
        inputs=("qcommon/kpmovecode.h", "tests/movecode/vehicle/vmath.h"),
        includes=(),
    ),
)


def find_tool(variable: str, name: str) -> str | None:
    """The tool named by the environment variable, or on PATH, or in an LLVM install."""
    if os.environ.get(variable):
        return os.environ[variable]
    found = shutil.which(name)
    if found:
        return found
    for folder in LLVM_DIRS:
        found = shutil.which(name, path=folder)
        if found:
            return found
    return None


def version_of(tool: str) -> str:
    """The version number in the first line of the tool's --version."""
    out = subprocess.run([tool, "--version"], capture_output=True, text=True, check=True).stdout  # noqa: S603
    found = re.search(r"(\d+\.\d+\.\d+)", out.splitlines()[0])
    if not found:
        msg = f"{tool}: no version in {out.splitlines()[0]!r}"
        raise RuntimeError(msg)
    return found.group(1)


def build(target: Target, clang: str, wasm_ld: str, work: Path) -> bytes:
    """Compiles and links the target's module in the folder work; returns its bytes."""
    objects = []
    for source in (ROOT / name for name in target.sources):
        obj = work / (source.stem + ".o")
        command = [clang, *COMPILE, *target.includes, "-c", str(source), "-o", str(obj)]
        subprocess.run(command, check=True, cwd=HERE)  # noqa: S603
        objects.append(str(obj))
    module = work / "move.wasm"
    subprocess.run([wasm_ld, *LINK, *objects, "-o", str(module)], check=True)  # noqa: S603
    return module.read_bytes()


def header_text(target: Target, data: bytes, clang_version: str, ld_version: str) -> str:
    """The target's header: the module's bytes as a C array, its length and its SHA-256, and the SHA-256 of its
    sources."""
    digest = hashlib.sha256(data).hexdigest()
    sources = "\n// ".join(textwrap.wrap(", ".join(target.sources), 100))
    rows = ["	" + ",".join(f"0x{b:02x}" for b in data[i : i + 16]) + "," for i in range(0, len(data), 16)]
    p = target.prefix
    return (
        f"// {target.title}, as bytes. Made by tests/movecode/build.py from\n// {sources},\n"
        f"// with clang {clang_version} and wasm-ld {ld_version}; do not edit.\n"
        f"// sources: {target.digest()}\n"
        f'#define {p}_SHA256 "{digest}"\n'
        f"#define {p}_LENGTH {len(data)}\n"
        f"static const unsigned char {p.lower()}[{p}_LENGTH] = {{\n" + "\n".join(rows) + "\n};\n"
    )


def recorded(text: str, pattern: str) -> tuple[str, ...] | None:
    """The groups of pattern in a header's text, or None."""
    found = re.search(pattern, text)
    return found.groups() if found else None


def header_of(target: Target) -> str:
    """The target's header as it is now; empty when it is missing."""
    return target.header.read_text(encoding="utf-8") if target.header.exists() else ""


def stale(target: Target) -> bool:
    """--check's first step: whether the header is missing or was made from other sources or switches (said why)"""
    if recorded(header_of(target), r"// sources: ([0-9a-f]{64})") == (target.digest(),):
        return False
    edits = f" (any edit of {' or '.join(target.engine)} counts, even in a function the module does not use)"
    sys.stderr.write(
        f"build.py: {target.header.name} is missing, or one of {', '.join([*target.sources, *target.inputs])} or the "
        f"build's switches changed since it was made{edits if target.engine else ''}: run python "
        f"tests/movecode/build.py and commit the new {target.header.name}\n"
    )
    return True


def compare(target: Target, text: str, old: str) -> int:
    """--check's last step: 0 when the rebuilt header is the committed one, 1 when it differs"""
    if text != old:
        sys.stderr.write(f"build.py: {target.header.name} differs from a rebuild\n")
        return 1
    sys.stdout.write(f"{target.header.name} matches a rebuild\n")
    return 0


def make(target: Target, tools: tuple[str, str], versions: tuple[str, str], *, check: bool) -> int:
    """Builds the target; --check compares it with its header (0, 1, or SKIP when the header was made with other
    tools), otherwise writes the header (0)."""
    old = header_of(target)
    made_with = recorded(old, r"clang (\S+) and wasm-ld ([^;]+);")
    if check and made_with != versions:
        sys.stderr.write(
            f"build.py: {target.header.name} was made with clang/wasm-ld {made_with}, not {versions}: skipped\n"
        )
        return SKIP
    with tempfile.TemporaryDirectory() as work:
        text = header_text(target, build(target, *tools, Path(work)), *versions)
    if check:
        return compare(target, text, old)
    target.header.write_text(text, encoding="utf-8", newline="\n")
    sys.stdout.write(f"wrote {target.header} ({len(text)} bytes of text)\n")
    return 0


def main() -> int:
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        sys.stderr.write(__doc__ or "")
        return 2
    if check and [stale(t) for t in TARGETS].count(True):
        return 1
    found = [find_tool(*pair) for pair in TOOLS]
    if not all(found):
        sys.stderr.write("build.py: clang or wasm-ld not found (set CLANG and WASM_LD)\n")
        return SKIP if check else 1
    tools = (str(found[0]), str(found[1]))
    versions = (version_of(tools[0]), version_of(tools[1]))
    results = [make(t, tools, versions, check=check) for t in TARGETS]
    return 1 if 1 in results else max(results)


if __name__ == "__main__":
    sys.exit(main())
