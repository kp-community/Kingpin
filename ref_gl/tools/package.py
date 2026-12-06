"""Builds the release zip of the renderer.

Usage (standard library only), from the repository root:
    python tools/package.py --source-url URL [--dll build\\ref_gl\\ref_gl.dll] [--out dist]

The zip holds ref_gl.dll, README.md, LICENSE, CREDITS.md, the manual/ folder and SOURCE.txt, which names where the
complete corresponding source code is published (GNU GPL v2, section 3). The version comes from
ref_gl/ref_version.h (REF_VERSION_STRING). The script stops if a file is missing or no source URL is given.
"""
import argparse
import os
import re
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source-url", required=True, help="where the source of this release is published")
    ap.add_argument("--dll", default=os.path.join(ROOT, "build", "ref_gl", "ref_gl.dll"))
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    a = ap.parse_args()

    if not a.source_url.strip():
        sys.exit("package: --source-url is empty")
    files = [(a.dll, "ref_gl.dll")] + [(os.path.join(ROOT, d), d) for d in DOCS]
    manual = os.path.join(ROOT, "manual")
    if os.path.isdir(manual):
        for name in sorted(os.listdir(manual)):
            if name.endswith(".md"):
                files.append((os.path.join(manual, name), "manual/" + name))
    missing = [src for src, _ in files if not os.path.exists(src)]
    if missing:
        sys.exit("package: missing " + ", ".join(missing))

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
