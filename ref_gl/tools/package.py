"""Builds the release zip of the renderer.

Usage (standard library only), from the repository root:
    python tools/package.py --source-url URL [--dll build\\ref_gl\\ref_gl.dll] [--out dist]

The zip holds ref_gl.dll, ref_gl.pdb (its symbols: crash reports name functions and lines when it sits beside the DLL),
README.md, LICENSE, CREDITS.md, the manual/ folder and SOURCE.txt, which names where the complete corresponding source code
is published (GNU GPL v2, section 3). The version comes from ref_gl/ref_version.h (REF_VERSION_STRING).

The script stops if a file is missing, no source URL is given, the working tree differs from its commit, the DLL was built
from another commit or with uncommitted changes (build/ref_gl/gen/ref_build.h), or ref_gl.pdb does not belong to the DLL.
A release is then reproducible: the same commit built with the same compiler gives the same DLL and a matching PDB.
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = ["README.md", "LICENSE", "CREDITS.md"]


def version():
    path = os.path.join(ROOT, "src", "ref_gl", "ref_version.h")
    if not os.path.exists(path):
        return "dev"
    m = re.search(r'#define\s+REF_VERSION_STRING\s+"([^"]+)"', open(path, encoding="latin-1").read())
    return m.group(1) if m else "dev"


def git(*args):
    return subprocess.run(["git"] + list(args), cwd=ROOT, capture_output=True, text=True).stdout.strip()


def build_id(dll):
    """commit and dirty flag the DLL was built with (the generated header beside it)"""
    path = os.path.join(os.path.dirname(dll), "gen", "ref_build.h")
    if not os.path.exists(path):
        return None, None
    text = open(path, encoding="latin-1").read()
    commit = re.search(r'REF_BUILD_COMMIT\s+"([^"]+)"', text)
    dirty = re.search(r'REF_BUILD_DIRTY\s+(\d)', text)
    return (commit.group(1) if commit else None), (dirty.group(1) == "1" if dirty else None)


def dll_pdb_guid(path):
    """GUID and age of the PDB the DLL names (its CodeView debug record)"""
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    opt = pe + 24
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    dbg_rva, dbg_size = struct.unpack_from("<II", data, opt + 96 + 6 * 8)
    sections = [struct.unpack_from("<IIII", data, opt + optsize + i * 40 + 8) for i in range(nsec)]

    def offset(rva):
        for vsize, va, rawsize, rawptr in sections:
            if va <= rva < va + max(vsize, rawsize):
                return rva - va + rawptr
        return None

    at = offset(dbg_rva)
    for i in range(dbg_size // 28 if at is not None else 0):
        typ, size, rva, ptr = struct.unpack_from("<12xIIII", data, at + i * 28)
        if typ == 2 and data[ptr:ptr + 4] == b"RSDS":
            return data[ptr + 4:ptr + 20], struct.unpack_from("<I", data, ptr + 20)[0]
    return None, None


def pdb_guid(path):
    """GUID of a PDB (MSF 7.0 file, stream 1: version, signature, age, GUID)"""
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"Microsoft C/C++ MSF 7.00\r\n\x1aDS\0\0\0"):
        return None
    block, _, nblocks, dirbytes, _, mapaddr = struct.unpack_from("<6I", data, 32)

    def blocks(numbers, size):
        return b"".join(data[n * block:(n + 1) * block] for n in numbers)[:size]

    ndirblocks = (dirbytes + block - 1) // block
    dirblocks = struct.unpack_from("<%dI" % ndirblocks, data, mapaddr * block)
    directory = blocks(dirblocks, dirbytes)
    nstreams = struct.unpack_from("<I", directory, 0)[0]
    sizes = struct.unpack_from("<%dI" % nstreams, directory, 4)
    at = 4 + 4 * nstreams
    for i in range(nstreams):
        size = sizes[i] if sizes[i] != 0xFFFFFFFF else 0
        count = (size + block - 1) // block
        numbers = struct.unpack_from("<%dI" % count, directory, at)
        at += 4 * count
        if i == 1:
            return blocks(numbers, size)[12:28]
    return None


def check_release(dll, pdb):
    problems = []
    if git("status", "--porcelain", "--untracked-files=no"):
        problems.append("the working tree has uncommitted changes")
    head = git("rev-parse", "--short=12", "HEAD")
    commit, dirty = build_id(dll)
    if commit is None:
        problems.append("no build identity beside the DLL (build/ref_gl/gen/ref_build.h): rebuild with build.cmd")
    else:
        if commit != head:
            problems.append("the DLL was built from %s, the checkout is %s: rebuild" % (commit, head))
        if dirty:
            problems.append("the DLL was built with uncommitted changes: commit, then rebuild")
    guid, _ = dll_pdb_guid(dll)
    if guid is None:
        problems.append("the DLL names no PDB")
    elif pdb_guid(pdb) != guid:
        problems.append("ref_gl.pdb does not belong to the DLL")
    return problems


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source-url", required=True, help="where the source of this release is published")
    ap.add_argument("--dll", default=os.path.join(ROOT, "build", "ref_gl", "ref_gl.dll"))
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    a = ap.parse_args()

    if not a.source_url.strip():
        sys.exit("package: --source-url is empty")
    pdb = os.path.splitext(a.dll)[0] + ".pdb"
    files = [(a.dll, "ref_gl.dll"), (pdb, "ref_gl.pdb")] + [(os.path.join(ROOT, d), d) for d in DOCS]
    manual = os.path.join(ROOT, "manual")
    if os.path.isdir(manual):
        for name in sorted(os.listdir(manual)):
            if name.endswith(".md"):
                files.append((os.path.join(manual, name), "manual/" + name))
    missing = [src for src, _ in files if not os.path.exists(src)]
    if missing:
        sys.exit("package: missing " + ", ".join(missing))
    problems = check_release(a.dll, pdb)
    if problems:
        sys.exit("package: not a release build:\n  " + "\n  ".join(problems))

    ver = version()
    os.makedirs(a.out, exist_ok=True)
    zpath = os.path.join(a.out, "kp-refgl-%s.zip" % ver)
    source_txt = ("kp-refgl %s: a replacement ref_gl.dll for Kingpin: Life of Crime.\n"
                  "Licensed under the GNU General Public License, version 2 or later (see LICENSE).\n\n"
                  "The complete corresponding source code of this release is available at:\n%s\n" % (ver, a.source_url.strip()))
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for src, arc in files:
            z.write(src, arc)
        z.writestr("SOURCE.txt", source_txt)
    print("%s: %d files" % (zpath, len(files) + 1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
