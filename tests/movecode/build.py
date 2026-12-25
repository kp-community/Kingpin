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
"""build.py: builds the test movement module and writes it as the C header move_wasm.h.

  build.py [--check]

The module is the engine's own qcommon/pmove.c and game/q_shared.c (the linker keeps only what pmove.c calls), kmath.c
and move.c, compiled by clang for wasm32 (WebAssembly 1.0 and mutable globals) and linked by wasm-ld with one 64 KiB
page of memory and a 16 KiB stack. move_wasm.h holds the module's bytes, so every test gets the same module whatever
compiler builds the tests, and a SHA-256 of its sources and switches.

--check first compares that SHA-256 with the sources as they are now, and fails (1) when they changed or move_wasm.h is
missing. Then it rebuilds the module and compares it with the one in move_wasm.h: it exits 77 (skipped) where the clang
and wasm-ld that made move_wasm.h (their versions are in its first comment) are not installed, 1 on a difference."""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
from pathlib import Path

SKIP = 77
HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
HEADER = HERE / "move_wasm.h"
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
ENGINE_SOURCES = ["qcommon/pmove.c", "game/q_shared.c"]
MODULE_SOURCES = ["kmath.c", "move.c"]
SOURCES = [*ENGINE_SOURCES, *(f"tests/movecode/{n}" for n in MODULE_SOURCES)]
# besides the sources, what the module's bytes depend on: the interface and the stand-in system headers
INPUTS = ["qcommon/kpmovecode.h", *sorted(f"tests/movecode/sysinc/{f.name}" for f in (HERE / "sysinc").iterdir())]
TOOLS = (("CLANG", "clang"), ("WASM_LD", "wasm-ld"))
LLVM_DIRS = (r"C:\Program Files\LLVM\bin", r"C:\Program Files (x86)\LLVM\bin")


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


def sources_digest() -> str:
    """SHA-256 over the module's sources, the other files its bytes depend on, and the compiler and linker switches"""
    h = hashlib.sha256()
    for name in [*SOURCES, *INPUTS]:
        h.update(name.encode() + b"\0" + (ROOT / name).read_bytes() + b"\0")
    h.update("\0".join([*COMPILE, *LINK]).encode())
    return h.hexdigest()


def build(clang: str, wasm_ld: str, work: Path) -> bytes:
    """Compiles and links the module in the folder work; returns its bytes."""
    objects = []
    sources = [ROOT / name for name in ENGINE_SOURCES] + [HERE / name for name in MODULE_SOURCES]
    for source in sources:
        obj = work / (source.stem + ".o")
        command = [
            clang,
            *COMPILE,
            "-isystem",
            str(HERE / "sysinc"),
            "-I",
            str(ROOT),
            "-c",
            str(source),
            "-o",
            str(obj),
        ]
        subprocess.run(command, check=True, cwd=HERE)  # noqa: S603
        objects.append(str(obj))
    module = work / "move.wasm"
    subprocess.run([wasm_ld, *LINK, *objects, "-o", str(module)], check=True)  # noqa: S603
    return module.read_bytes()


def header_text(data: bytes, clang_version: str, ld_version: str) -> str:
    """move_wasm.h: the module's bytes as a C array, its length and its SHA-256, and the SHA-256 of its sources."""
    digest = hashlib.sha256(data).hexdigest()
    sources = "\n// ".join(textwrap.wrap(", ".join(SOURCES), 100))
    rows = ["	" + ",".join(f"0x{b:02x}" for b in data[i : i + 16]) + "," for i in range(0, len(data), 16)]
    return (
        f"// The test movement module, as bytes. Made by tests/movecode/build.py from\n// {sources},\n"
        f"// with clang {clang_version} and wasm-ld {ld_version}; do not edit.\n"
        f"// sources: {sources_digest()}\n"
        f'#define MOVE_WASM_SHA256 "{digest}"\n'
        f"#define MOVE_WASM_LENGTH {len(data)}\n"
        "static const unsigned char move_wasm[MOVE_WASM_LENGTH] = {\n" + "\n".join(rows) + "\n};\n"
    )


def recorded(text: str, pattern: str) -> tuple[str, ...] | None:
    """The groups of pattern in move_wasm.h's text, or None."""
    found = re.search(pattern, text)
    return found.groups() if found else None


def compare(text: str, old: str) -> int:
    """--check's last step: 0 when the rebuilt header is the committed one, 1 when it differs"""
    if text != old:
        sys.stderr.write("build.py: move_wasm.h differs from a rebuild\n")
        return 1
    sys.stdout.write("move_wasm.h matches a rebuild\n")
    return 0


def main() -> int:
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        sys.stderr.write(__doc__ or "")
        return 2
    old = HEADER.read_text(encoding="utf-8") if HEADER.exists() else ""
    if check and recorded(old, r"// sources: ([0-9a-f]{64})") != (sources_digest(),):
        sys.stderr.write(
            f"build.py: move_wasm.h is missing, or one of {', '.join([*SOURCES, *INPUTS])} or the build's switches "
            f"changed since it was made (any edit of {' or '.join(ENGINE_SOURCES)} counts, even in a function the "
            "module does not use): run python tests/movecode/build.py and commit the new move_wasm.h\n"
        )
        return 1
    tools = [find_tool(*pair) for pair in TOOLS]
    if not all(tools):
        sys.stderr.write("build.py: clang or wasm-ld not found (set CLANG and WASM_LD)\n")
        return SKIP if check else 1
    clang, wasm_ld = str(tools[0]), str(tools[1])
    versions = (version_of(clang), version_of(wasm_ld))
    made_with = recorded(old, r"clang (\S+) and wasm-ld ([^;]+);")
    if check and made_with != versions:
        sys.stderr.write(f"build.py: move_wasm.h was made with clang/wasm-ld {made_with}, not {versions}: skipped\n")
        return SKIP
    with tempfile.TemporaryDirectory() as work:
        text = header_text(build(clang, wasm_ld, Path(work)), *versions)
    if check:
        return compare(text, old)
    HEADER.write_text(text, encoding="utf-8", newline="\n")
    sys.stdout.write(f"wrote {HEADER} ({len(text)} bytes of text)\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
