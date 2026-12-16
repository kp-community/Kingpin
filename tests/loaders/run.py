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
"""run.py: the loader tests' commands (tests/README.md, "The loader tests"). selftest: the Construct formats against
the maps, models and sprites the replay tests generate, and against themselves. cases: writes the case files and the
manifest. check: runs kploader on a group of them (or reads its results) and compares. list: the groups. coverage:
every partition id of the tables has a case."""

import argparse
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from urllib.parse import unquote

TESTS = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(TESTS), str(TESTS / "replay")]  # loaders.*, and gen.* of the replay tests

from gen import content, formats  # noqa: E402
from loaders import cases as case_list  # noqa: E402
from loaders.cases import BESIDE, Case, Drop, Refuse  # noqa: E402
from loaders.formats import alias, bsp, pak, pcx, sidecar, sp2, tga  # noqa: E402
from loaders.formats.alias import quote  # noqa: E402
from loaders.formats.common import FormatError, Layout, block_checksum, md4  # noqa: E402
from loaders.seeds import write_seeds  # noqa: E402
from loaders.tags import VOCABULARY, describe  # noqa: E402

# RFC 1320's test suite
MD4_VECTORS = (
    (b"", "31d6cfe0d16ae931b73c59d7e0c089c0"),
    (b"a", "bde52cb31de33e46245e05fbdbd6fb24"),
    (b"abc", "a448017aaf21d8525fc10ae87aa6729d"),
    (b"message digest", "d9130a8164549fe818874806e1c7014b"),
    (b"abcdefghijklmnopqrstuvwxyz", "d79e1c308aa5bbcdeea8ed63df412da9"),
    (b"1234567890" * 8, "e33b4ddc9c38f2199c3e7b164fcc0536"),
)


# the generated maps the format refuses: a header cut short, a lump that starts past the end
UNREADABLE = ("gen_bad_short.bsp", "gen_bad_lump.bsp")
SKIPPED = 77  # check and worst: no case of the group or file is for the side (CTest's SKIP_RETURN_CODE)
FILES_JSON = "files.json"  # in the cases folder: each case's file, which a case's fields may name ({file})


def first_difference(a: bytes, b: bytes) -> str:
    """where two files first differ, and in which lump"""
    n = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
    where = f"byte {n} (of {len(a)} and {len(b)})"
    if n >= bsp.HEADER_SIZE:
        return where
    return f"{where}, in the header ({'the ident or version' if n < 8 else 'lump ' + bsp.LUMP_NAMES[(n - 8) // 8]})"  # noqa: PLR2004


def check_round_trip(name: str, data: bytes) -> list[str]:
    """the file parsed and built again, and its lumps' contents once more through the lists"""
    again = bsp.parse(data).build()
    if again != data:
        return [f"{name}: build(parse(file)) differs from the file at {first_difference(data, again)}"]
    return []


def check_checksums() -> list[str]:
    """the MD4 digests of RFC 1320's test suite, and the checksum as the exclusive or of a digest's words"""
    problems = [
        f"md4({text[:16]!r}) is {md4(text).hex()}, not {digest}"
        for text, digest in MD4_VECTORS
        if md4(text).hex() != digest
    ]
    words = struct.unpack("<4I", bytes.fromhex(MD4_VECTORS[2][1]))
    if block_checksum(b"abc") != words[0] ^ words[1] ^ words[2] ^ words[3]:
        problems.append("block_checksum(b'abc') is not the exclusive or of the digest's four words")
    return problems


def check_minimal() -> list[str]:
    """the smallest maps build, parse and build again, with the same lumps"""
    problems = []
    for lit in (False, True):
        small = bsp.minimal(lit=lit)
        data = small.build()
        problems += check_round_trip(f"minimal(lit={lit})", data)
        again = bsp.parse(data)
        problems += [
            f"minimal(lit={lit}): lump {bsp.LUMP_NAMES[lump]} has another count after parse"
            for lump in range(bsp.HEADER_LUMPS)
            if again.count(lump) != small.count(lump)
        ]
    return problems


def check_layouts() -> list[str]:
    """a map laid out in other ways (lumps in another order, unaligned, with gaps, trailing bytes, and two lumps that
    share bytes) parses to a layout that builds the same file"""
    small = bsp.minimal(lit=True)
    small.pop = small.lump_bytes(bsp.LUMP_PLANES)[:8]  # the unused lump holds the planes' first bytes
    standard = small.build()
    planes_at = int.from_bytes(standard[8 + bsp.LUMP_PLANES * 8 :][:4], "little")
    layouts = {
        "reversed": Layout(order=list(reversed(range(bsp.HEADER_LUMPS)))),
        "unaligned": Layout(align=1),
        "gaps": Layout(gaps={bsp.LUMP_NODES: bytes([7]) * 5, bsp.LUMP_FACES: bytes([255]) * 3}),
        "trailing": Layout(trailing=b"trailing bytes"),
        "shared": Layout(at={bsp.LUMP_POP: planes_at}),
    }
    problems = []
    for name, layout in layouts.items():
        problems += check_round_trip(f"minimal, layout {name}", small.build(layout))
    return problems


def check_generated() -> list[str]:
    """every map the replay tests generate: build(parse(file)) is the file"""
    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        content.build(Path(tmp))
        maps = sorted(Path(tmp, "main", "maps").glob("*.bsp"))
        for path in maps:
            data = path.read_bytes()
            if path.name not in UNREADABLE:
                problems += check_round_trip(path.name, data)
                continue
            try:
                bsp.parse(data)
            except FormatError:
                continue
            problems.append(f"{path.name}: parse() takes a file that has a lump outside it")
        print(f"{len(maps)} generated maps")
    return problems


def check_models() -> list[str]:
    """the smallest models, and every model and sprite the replay tests generate: build(parse(file)) is the file"""
    problems = []
    for mdx in (False, True):
        small = alias.minimal(mdx=mdx, frames=3, objects=2)
        data = small.build()
        if alias.parse(data).build() != data:
            problems.append(f"minimal model (mdx={mdx}): build(parse(file)) differs from the file")
        if alias.parse(small.build(Layout(align=1))).build(Layout(align=1)) != small.build(Layout(align=1)):
            problems.append(f"minimal model (mdx={mdx}), unaligned: build(parse(file)) differs from the file")
    data = sp2.minimal(["a.tga", "b.tga"]).build()
    if sp2.parse(data).build() != data:
        problems.append("minimal sprite: build(parse(file)) differs from the file")
    count = 0
    with tempfile.TemporaryDirectory() as tmp:
        content.build(Path(tmp))
        for path in sorted(Path(tmp, "main").rglob("*")):
            if path.suffix not in (".md2", ".mdx", ".sp2"):
                continue
            data = path.read_bytes()
            count += 1
            again = sp2.parse(data).build() if path.suffix == ".sp2" else alias.parse(data).build()
            if again != data:
                problems.append(
                    f"{path.name}: build(parse(file)) differs from the file at {first_difference(data, again)}"
                )
    print(f"{count} generated models and sprites")
    return problems


def check_pictures() -> list[str]:
    """the pictures the replay tests generate (PCX and TGA) decode, by the formats' own decoders, to the pixels they
    were made from, and the formats' builders make files those decoders read the same way"""
    problems = []
    pal = formats.palette()
    indexes = [(x * 7 + y * 13) % 256 for y in range(6) for x in range(9)]
    d = pcx.decode(formats.pcx(9, 6, indexes, pal))
    if isinstance(d, str) or d.pixels != bytes(indexes) or d.palette != b"".join(bytes(c) for c in pal):
        problems.append("the generated PCX does not decode to its indexes and palette")
    mine = pcx.decode(pcx.make(9, 6, bytes(indexes)).build())
    if isinstance(mine, str) or mine.pixels != bytes(indexes):
        problems.append("pcx.make() does not decode to its indexes")
    rgba = [
        ((x * 37 + y * 11) % 256, (x * 5 + y * 71) % 256, (x * 3) % 256, 255 - x) for y in range(5) for x in range(7)
    ]
    t = tga.decode(formats.tga(7, 5, rgba))
    if t.status != "ok" or t.pixels != b"".join(bytes(p) for p in rgba):
        problems.append("the generated TGA does not decode to its pixels")
    for rle in (False, True):
        for bits in (24, 32):
            made = tga.decode(tga.make(7, 5, rgba, bits=bits, rle=rle).build())
            want = b"".join(bytes(p if bits == 32 else (*p[:3], 255)) for p in rgba)  # noqa: PLR2004
            if made.status != "ok" or made.pixels != want:
                problems.append(f"tga.make(bits={bits}, rle={rle}) does not decode to its pixels")
    return problems


def check_paks() -> list[str]:
    """build(parse(file)) is the file for paks of no files, one and several, and the lookup rules the cases rely on"""
    problems = []
    for label, p in (
        ("empty", pak.Pak()),
        ("one file", pak.minimal()),
        ("three files", pak.minimal(["a", "b/c.txt", "MODELS/D.MD2"])),
    ):
        data = p.build()
        if pak.parse(data).build() != data:
            problems.append(f"pak ({label}): build(parse(file)) differs from the file")
    p = pak.minimal(["MODELS/D.MD2"])
    if p.lookup("models/d.md2") is None or p.names() != ["MODELS/D.MD2"]:
        problems.append("pak: a lookup of a name in other letters does not find its entry")
    cut = pak.Pak([pak.Entry("", raw=bytes(range(0x41, 0x41 + pak.NAME_SIZE)))])
    if len(cut.names()[0]) != pak.NAME_SIZE - 1:
        problems.append("pak: a name field with no zero is not cut to 55 characters")
    print("3 generated paks")
    return problems


def selftest() -> int:
    """the formats against the generated maps and models and against known values; 0 when all hold"""
    problems = (
        check_checksums()
        + check_minimal()
        + check_layouts()
        + check_generated()
        + check_models()
        + check_pictures()
        + check_paks()
    )
    for line in problems:
        print(f"FAIL {line}")
    return 1 if problems else 0


# ---- cases: the files, and the manifest kploader reads ----


def write_cases(out: Path, only: list[Case] | None = None) -> list[Case]:
    """OUT/game/main/<folder>/c<number>.<ext> for each case, the files the renderer needs to start (the palette), the
    home folder the loaders may write to, OUT/cases.txt: a line for each case and side, and OUT/files.json: each case's
    file, which check reads"""
    shutil.rmtree(out, ignore_errors=True)
    main = out / "game" / "main"
    (out / "home").mkdir(parents=True)
    (main / "pics").mkdir(parents=True)
    (main / "pics" / "colormap.pcx").write_bytes(formats.pcx(256, 1, list(range(256)), formats.palette()))
    for rel, body in sidecar.fixtures().items():
        (main / rel).parent.mkdir(parents=True, exist_ok=True)
        (main / rel).write_bytes(body)
    cases = case_list.all_cases() if only is None else only
    files = case_list.file_names(cases)
    asked = case_list.asked_names(cases)
    lines = ["loadercases 1"]
    for c in cases:
        path = main / files[c.name]
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(c.data)
        for rel, body in c.files.items():
            dest = path.parent / rel[len(BESIDE) :] if rel.startswith(BESIDE) else main / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(body)
        for ext, extra in c.extras.items():
            path.with_suffix("." + ext).write_bytes(extra)
        for side, loader in (("ref", c.loader), ("engine", c.engine_loader)):
            if c.expect(side) is not None:
                line = f"case {c.name} side={side} loader={loader} file={asked[c.name]} group={c.group}"
                if c.itype:
                    line += f" itype={c.itype}"
                if c.args:
                    line += " args=" + ",".join(f"{k}:{quote(v)}" for k, v in c.args.items())
                if c.cvars and side == "ref":
                    line += " cvars=" + ",".join(f"{k}:{v}" for k, v in c.cvars.items())
                lines.append(line)
    (out / "cases.txt").write_text("\n".join(lines) + "\n", newline="\n")
    (out / FILES_JSON).write_text(json.dumps({c.name: files[c.name] for c in cases}), newline="\n")
    return cases


# ---- check: the results against what each case says ----

FIELD = re.compile(r'(\w+)=("[^"]*"|\S+)')


def parse_results(text: str) -> dict[str, dict[str, str]]:
    """kploader's lines (result NAME key=value ...; a quoted value loses its quotes) by case name"""
    out: dict[str, dict[str, str]] = {}
    for line in text.splitlines():
        words = line.split(" ", 2)
        if len(words) >= 2 and words[0] == "result":  # noqa: PLR2004 (the word and the name)
            fields = words[2] if len(words) > 2 else ""  # noqa: PLR2004
            out[words[1]] = {k: v.strip('"') for k, v in FIELD.findall(fields)}
    return out


def refusal_difference(want: Drop, result: dict[str, str]) -> str:
    """what a refusal has that the case does not expect"""
    if result.get("verdict") != "drop":
        return f"expected a refusal ({want.msg}), the loader gave: {result.get('verdict')}"
    if int(result.get("level", "-1")) != want.level:
        return f"refused at level {result.get('level')}, expected {want.level}"
    if not re.search(want.msg, result.get("msg", "")):
        return f"refused with: {result.get('msg')} (expected: {want.msg})"
    return ""


def nothing_difference(want: Refuse, result: dict[str, str]) -> str:
    """what a result has that a loader giving nothing back (and saying why) does not"""
    if result.get("verdict") != "none":
        return f"expected the loader to give nothing back ({want.msg}), it gave: {result.get('verdict')}"
    if not re.search(want.msg, result.get("msg", "")):
        return f"the loader said: {result.get('msg')} (expected: {want.msg})"
    for key, value in want.fields.items():
        if result.get(key) != value:
            return f"{key}: the loader says {result.get(key)}, expected {value}"
    return ""


def difference(case: Case, side: str, file: str, result: dict[str, str]) -> str:
    """what the result has that the case does not expect (empty: it is what the case says)"""
    want = case.expect(side)
    if isinstance(want, Drop):
        return refusal_difference(want, result)
    if isinstance(want, Refuse):
        return nothing_difference(want, result)
    if result.get("verdict") != "ok":
        return f"expected the file to load, the loader gave: {result.get('verdict')} {result.get('msg', '')}"
    for key, value in case.fields(side, file).items():
        got = result.get(key)
        if value.startswith("re:"):  # a regular expression over the value with its %XX decoded
            if got is None or not re.search(value[3:], unquote(got)):
                return f"{key}: the loader says {got}, expected a match of {value[3:]}"
        elif got != value:
            return f"{key}: the loader says {got}, expected {value}"
    return ""


def compare(
    side: str, cases: list[Case], results: dict[str, dict[str, str]], status: str, files: dict[str, str]
) -> int:
    """prints FAIL, KNOWN and FIXED lines and a summary; 1 when something failed"""
    failed = known = 0
    cases = [c for c in cases if c.expect(side) is not None]
    for c in cases:
        result = results.get(c.name)
        why = f"no result ({status})" if result is None else difference(c, side, files[c.name], result)
        if c.open and result is not None:
            if why:
                known += 1
                print(f"KNOWN {c.open}: {c.name}: {why}")
            else:
                failed += 1
                print(f"FIXED {c.open}: {c.name}: remove the mark")
        elif why:
            failed += 1
            print(f"FAIL {c.name}: {why}")
        elif c.known and isinstance(c.expect(side), Drop | Refuse):
            known += 1
            print(f"KNOWN {c.known}: {c.name} (as it is today)")
    print(f"{side}: {len(cases)} cases: {len(cases) - failed - known} as expected, {known} known, {failed} failed")
    return 1 if failed else 0


def run_loader(args: argparse.Namespace, out: Path, results: Path) -> str:
    """the program of the side on the group (kploader, or kphost from the game folder); what to say when it
    leaves no result"""
    if args.side == "ref":
        return run_program(args, [args.exe, "--cases", str(out), "--group", args.group, "--out", str(results)], None)
    # the engine refuses a long home folder, so it gets a short one of its own in the temporary folder, whatever the
    # depth of the build tree, and a different one for each run
    with tempfile.TemporaryDirectory(prefix="kpl") as home:
        command = [
            args.exe,
            "--home",
            home,
            "--loader-cases",
            str(out / "cases.txt"),
            "--loader-out",
            str(results),
            "--loader-group",
            args.group,
        ]
        return run_program(args, command, out / "game")


def run_program(args: argparse.Namespace, command: list[str], cwd: Path | None) -> str:
    """runs the loader's command; what to say when it leaves no result"""
    try:
        run = subprocess.run(command, capture_output=True, text=True, check=False, cwd=cwd, timeout=args.timeout)  # noqa: S603
    except subprocess.TimeoutExpired:
        return f"{Path(args.exe).name} did not finish in {args.timeout:g} s"
    print(run.stdout.strip().splitlines()[-1] if run.stdout.strip() else "")
    return f"{Path(args.exe).name} exited with {run.returncode}: {run.stderr.strip()[-300:]}"


def check(args: argparse.Namespace) -> int:
    """the loader of a side (--exe) on a group, then its results against the cases; or the results of an earlier run"""
    out = Path(args.cases)
    line = f"^case .* side={re.escape(args.side)} .* group={re.escape(args.group)}( |$)"
    if not re.search(line, (out / "cases.txt").read_text(), re.MULTILINE):
        print(f"{args.group}: no case for the {args.side} side")
        return SKIPPED
    cases = case_list.load(args.group)
    results = out / f"results-{args.side}-{args.group}.txt"
    status = "no results file"
    if args.exe:
        status = run_loader(args, out, results)
    parsed = parse_results(results.read_text()) if results.exists() else {}
    return compare(args.side, cases, parsed, status, read_files(out))


def worst(args: argparse.Namespace) -> int:
    """one file at the loaders' limits: made in its own folder (nothing else is written), loaded, and checked"""
    cases = case_list.worst_cases(args.name)
    if not cases:
        print(f"no worst-case file {args.name}")
        return 1
    if not any(c.expect(args.side) is not None for c in cases):
        print(f"{args.name}: nothing to load on the {args.side} side")
        return SKIPPED
    out = Path(args.dir)
    t0 = time.monotonic()
    write_cases(out, cases)
    print(f"made {len(cases)} cases in {time.monotonic() - t0:.1f} s, {sum(len(c.data) for c in cases)} bytes")
    args.group = case_list.WORST
    args.cases = str(out)
    results = out / f"results-{args.side}-{args.group}.txt"
    t0 = time.monotonic()
    status = run_loader(args, out, results)
    print(f"loaded in {time.monotonic() - t0:.1f} s")
    parsed = parse_results(results.read_text()) if results.exists() else {}
    return compare(args.side, cases, parsed, status, case_list.file_names(cases))


def read_files(folder: Path) -> dict[str, str]:
    """each case's file, as write_cases wrote them into the cases folder"""
    files: dict[str, str] = json.loads((folder / FILES_JSON).read_text())
    return files


def game_files(cases: Path) -> dict[str, bytes]:
    """the files below OUT/game/main that run.py cases wrote (the game name of each, with its bytes)"""
    main = cases / "game" / "main"
    return {p.relative_to(main).as_posix(): p.read_bytes() for p in sorted(main.rglob("*")) if p.is_file()}


def tags(out: Path, cases: Path | None) -> int:
    """one JSON line a file of the case folder: its kind and its tags (vocabulary 1), sorted by name"""
    with tempfile.TemporaryDirectory() as tmp:
        folder = cases or Path(tmp)
        if not cases:
            write_cases(folder)
        files = game_files(folder)
    lines = []
    for rel, data in files.items():
        kind, found, err = describe(rel, data)
        lines.append(
            json.dumps(
                {"v": VOCABULARY, "name": rel, "kind": kind, "bytes": len(data), "tags": found, "err": err},
                separators=(",", ":"),
            )
        )
    out.write_text("\n".join(lines) + "\n", newline="\n")
    print(f"{len(lines)} files in {out}")
    return 0


def seeds(out: Path, cases: Path | None) -> int:
    """the case files as inputs for a fuzzer, a folder for each harness"""
    with tempfile.TemporaryDirectory() as tmp:
        folder = cases or Path(tmp)
        if not cases:
            write_cases(folder)
        files = game_files(folder)
    count = write_seeds(files, out)
    for target, n in count.items():
        print(f"{target}: {n}")
    print(f"{sum(count.values())} inputs in {out}")
    return 0


def coverage() -> int:
    """every partition id the cases declare has a case"""
    have = {c.part for c in case_list.all_cases()}
    missing = [p for p in case_list.DECLARED_PARTS if p not in have]
    undeclared = sorted(have - set(case_list.DECLARED_PARTS))
    for p in missing:
        print(f"FAIL {p}: no case")
    for p in undeclared:
        print(f"FAIL {p}: a case of a partition DECLARED_PARTS does not list")
    print(f"{len(case_list.DECLARED_PARTS)} partitions, {len(missing)} without a case")
    return 1 if missing or undeclared else 0


TIMEOUT_HELP = "seconds the program may run (default: no limit); the cases it did not reach then have no result"


def main() -> int:  # noqa: PLR0911
    p = argparse.ArgumentParser(description="The loader tests (tests/README.md).")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("selftest", help="check the formats against the generated maps")
    c = sub.add_parser("cases", help="write the case files and the manifest")
    c.add_argument("dir")
    k = sub.add_parser("check", help="run a loader program on a group and compare its results")
    k.add_argument("--cases", required=True, help="the folder run.py cases wrote")
    k.add_argument("--group", required=True)
    k.add_argument("--side", choices=["ref", "engine"], default="ref", help="ref: kploader, engine: kphost")
    k.add_argument("--exe", help="kploader or kphost; without it the results of an earlier run are read")
    k.add_argument("--timeout", type=float, help=TIMEOUT_HELP)
    w = sub.add_parser("worst", help="make, load and check one file at the loaders' limits")
    w.add_argument("name")
    w.add_argument("--dir", required=True, help="the folder to make it in (emptied first)")
    w.add_argument("--side", choices=["ref", "engine"], default="ref")
    w.add_argument("--exe", required=True)
    w.add_argument("--timeout", type=float, help=TIMEOUT_HELP)
    li = sub.add_parser("list", help="list the groups")
    li.add_argument("--names", action="store_true", help="the names only")
    li.add_argument("--worst", action="store_true", help="the names of the files at the limits")
    tg = sub.add_parser("tags", help="the tags of the case files, one JSON line a file")
    tg.add_argument("out")
    tg.add_argument("--cases", help="the folder run.py cases wrote (default: made for the run)")
    sd = sub.add_parser("seeds", help="the case files as inputs for a fuzzer")
    sd.add_argument("dir")
    sd.add_argument("--cases", help="the folder run.py cases wrote (default: made for the run)")
    sub.add_parser("coverage", help="every declared partition has a case")
    a = p.parse_args()
    if a.cmd == "selftest":
        return selftest()
    if a.cmd == "cases":
        print(f"{len(write_cases(Path(a.dir)))} cases in {a.dir}")
        return 0
    if a.cmd == "check":
        return check(a)
    if a.cmd == "worst":
        return worst(a)
    if a.cmd == "tags":
        return tags(Path(a.out), Path(a.cases) if a.cases else None)
    if a.cmd == "seeds":
        return seeds(Path(a.dir), Path(a.cases) if a.cases else None)
    if a.cmd == "list":
        if a.worst:
            print(chr(10).join(case_list.worst_names()))
            return 0
        for g in case_list.groups():
            print(g if a.names else f"{g}: {len(case_list.load(g))} cases")
        return 0
    return coverage()


if __name__ == "__main__":
    sys.exit(main())
