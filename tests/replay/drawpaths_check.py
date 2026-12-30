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
"""drawpaths_check.py: holds the draw-path map (gen/drawpaths.py, gen/drawcvars.py) against the renderer's sources and
the drawpaths scenes (tests/README.md, "The draw-path map"): check fails on a flag, cvar or picture pick the map does
not account for; table prints the map."""

import argparse
import re
import sys
from collections import Counter
from collections.abc import Collection, Mapping, Sequence
from pathlib import Path

import refsource
from gen import drawcvars, drawpaths
from refsource import Define, Registration, Site
from scenes import SceneSpec, load

ROOT = Path(__file__).resolve().parents[2]
MAP_FILE = "tests/replay/gen/drawpaths.py"
CVARS_FILE = "tests/replay/gen/drawcvars.py"
SWITCHES = "drawpaths_switches"
ISSUE = re.compile(r"#\d+")
EXAMPLES = 3  # how many differences of a kind a message shows

Facts = Mapping[str, set[Site]]
CvarFacts = Mapping[str, Sequence[Registration]]


def where(sites: Collection[Site]) -> str:
    return ", ".join(f"{s.file} {s.function}" for s in sorted(sites, key=lambda s: (s.file, s.function)))


def flag_value(define: Define) -> int | None:
    try:
        return int(define.value, 0)
    except ValueError:
        return None


def covered_by_kinds(defs: Mapping[str, Define], kinds: Mapping[str, drawpaths.Kind]) -> set[str]:
    """the flags some kind sets: a name of the map's own header, or of the renderer's when its value is no map flag's"""
    shared = {flag_value(d) for d in defs.values() if d.header == refsource.HEADERS[0]}
    out = set()
    for name, d in defs.items():
        v = flag_value(d)
        own = d.header == refsource.HEADERS[0] or v not in shared
        if v and own and any(k.flags & v == v for k in kinds.values()):
            out.add(name)
    return out


def check_surface_flags(
    reads: Facts,
    defs: Mapping[str, Define],
    kinds: Mapping[str, drawpaths.Kind],
    roles: Mapping[str, tuple[str, str, str]],
) -> list[str]:
    """every SURF_ flag the renderer reads is a kind's or has a role; every role's flag is still read"""
    covered = covered_by_kinds(defs, kinds)
    out = [
        f"{flag}: read in {where(sites)} but set by no kind and in no FLAG_ROLES row; add a kind to KINDS or a row "
        f"to FLAG_ROLES in {MAP_FILE}"
        for flag, sites in sorted(reads.items())
        if flag not in covered and flag not in roles
    ]
    out += [
        f"FLAG_ROLES row {f} is stale: no renderer file reads it; remove it in {MAP_FILE}"
        for f in roles
        if f not in reads
    ]
    return out


def check_entity_flags(
    reads: Facts, drawn: Mapping[str, list[str]], roles: Mapping[str, tuple[str, str, str]]
) -> list[str]:
    """every RF_ / RF2_ flag the renderer reads is on a drawer or has a role; every role's flag is still read"""
    out = [
        f"{flag}: read in {where(sites)} but on no drawer or alias model and in no ENTITY_FLAG_ROLES row; add it to "
        f"DRAWERS, ALIAS_MODELS or ENTITY_FLAG_ROLES in {MAP_FILE}"
        for flag, sites in sorted(reads.items())
        if flag not in drawn and flag not in roles
    ]
    out += [
        f"ENTITY_FLAG_ROLES row {f} is stale: no renderer file reads it; remove it in {MAP_FILE}"
        for f in roles
        if f not in reads
    ]
    return out


def baseline(st: drawpaths.Setting) -> bool:
    return not (st.cvars or st.toggles or st.fog)


def check_settings(
    settings: Mapping[str, drawpaths.Setting], registered: CvarFacts, rows: Mapping[str, drawcvars.CvarRow]
) -> list[str]:
    """each cvar a setting sets or toggles is registered with the default its row has, and each setting but the
    baseline has a proof"""
    out: list[str] = []
    for name, st in settings.items():
        for cvar in [*st.cvars, *(t.cvar for t in st.toggles)]:
            regs, row = registered.get(cvar, []), rows.get(cvar)
            if not regs or row is None or any(r.default != row.default for r in regs):
                now = "gone" if not regs else f"registered with {sorted({r.default for r in regs})}"
                had = f"its row has {row.default!r}" if row else "it has no row"
                out.append(f"review the coverage map's setting {name}: cvar {cvar} is {now}, {had} ({CVARS_FILE})")
        pr = st.proof
        if not baseline(st) and not (pr.logs or pr.counts or pr.toggle):
            out.append(f"setting {name} has no proof (logs, counts or a toggle of a cvar) in {MAP_FILE}")
        if pr.toggle and pr.toggle not in {t.cvar for t in st.toggles}:
            out.append(f"setting {name}: proof.toggle {pr.toggle} is not the cvar of any of its toggles ({MAP_FILE})")
    return out


def pair_diffs(label: str, expected: Sequence[Sequence[object]], actual: Sequence[Sequence[object]]) -> list[str]:
    """the pairs a scene lacks or adds against the ones the map gives it (counted, so a repeated pair shows too)"""
    ce, ca = Counter(tuple(p) for p in expected), Counter(tuple(p) for p in actual)
    missing, extra = list((ce - ca).elements()), list((ca - ce).elements())
    out = []
    if missing:
        out.append(f"{label}: {len(missing)} missing, e.g. {missing[:EXAMPLES]}")
    if extra:
        out.append(f"{label}: {len(extra)} added, e.g. {extra[:EXAMPLES]}")
    return out


def counts_of(spec: SceneSpec) -> dict[int, dict[str, int]]:
    return {frame: dict(c) for frame, c in spec.counts.items()}


def check_scene(
    spec: SceneSpec | None,
    name: str,
    expected: tuple[Sequence[Sequence[object]], Sequence[Sequence[object]]],
    proof: tuple[dict[int, dict[str, int]], list[str]] | None,
) -> list[str]:
    """a drawpaths scene declares the differ, same (and counts and logs) the map gives it"""
    if spec is None:
        return [f"scene {name} is missing; add scenes/drawpaths/{name}.py, which takes its assertions from {MAP_FILE}"]
    out = pair_diffs(f"scene {name} differ", expected[0], spec.differ)
    out += pair_diffs(f"scene {name} same", expected[1], spec.same)
    if proof and counts_of(spec) != proof[0]:
        out.append(f"scene {name} counts are {counts_of(spec)}, the map's are {proof[0]}")
    if proof and list(spec.logs) != proof[1]:
        out.append(f"scene {name} logs are {list(spec.logs)}, the map's are {proof[1]}")
    return out


def check_scenes(
    specs: Mapping[str, SceneSpec],
    settings: Mapping[str, drawpaths.Setting],
    switches: Mapping[str, tuple[str, str, str | None, str]],
) -> list[str]:
    """the scene of each setting, and drawpaths_switches, declare what the map gives them"""
    out: list[str] = []
    for setting, st in settings.items():
        shots = drawpaths.plan(setting)
        expected = drawpaths.assertions(shots)
        out += check_scene(specs.get(st.scene), st.scene, expected, drawpaths.proof(setting, shots))
    expected = drawpaths.assertions(drawpaths.switch_plan(switches))
    return out + check_scene(specs.get(SWITCHES), SWITCHES, expected, None)


def scene_defined(root: Path, path: str, name: str, names: Collection[str]) -> bool:
    """whether the scene is a scene of the replay runner, or a def of the host's scene file"""
    if path == "tests/replay/scenes":
        return name in names
    file = root / path
    return (
        file.is_file()
        and re.search(rf"^def {re.escape(name)}\(", file.read_text(errors="replace"), re.MULTILINE) is not None
    )


def check_references(
    root: Path,
    names: Collection[str],
    also: Mapping[str, tuple[str, str]],
    *,
    roles: Mapping[str, tuple[str, str, str]],
    entity_roles: Mapping[str, tuple[str, str, str]],
    owned: Collection[str],
) -> list[str]:
    """every scene the map points to exists (the scenes in owned are the scene check's)"""
    out = [
        f"ALSO entry {what!r}: scene {scene} is not in {path}; fix or remove it in {MAP_FILE}"
        for what, (path, scene) in also.items()
        if not scene_defined(root, path, scene, names)
    ]
    for table, rows in (("FLAG_ROLES", roles), ("ENTITY_FLAG_ROLES", entity_roles)):
        out += [
            f"{table} row {flag}: scene {row[2]} does not exist; name a scene of tests/replay/scenes in {MAP_FILE}"
            for flag, row in rows.items()
            if row[2] and row[2] not in names and row[2] not in owned
        ]
    return out


def check_picks(found: Collection[Site], listed: Mapping[tuple[str, str], str]) -> list[str]:
    """every function that takes a face's picture straight from its texinfo is in PICTURE_PICKS, and every row is one"""
    keys = {(s.file, s.function) for s in found}
    out = [
        f"a face's picture is taken without the animation in {file} {function}; add it to PICTURE_PICKS with the "
        "reason, or draw through R_TextureAnimation"
        for file, function in sorted(keys - set(listed))
    ]
    out += [
        f"PICTURE_PICKS row {file} {function} is stale: no such function takes a picture from its texinfo; remove it "
        f"in {MAP_FILE}"
        for file, function in sorted(set(listed) - keys)
    ]
    return out


def check_cvar_row(
    name: str, regs: Sequence[Registration], row: drawcvars.CvarRow | None, settings: Mapping[str, drawpaths.Setting]
) -> list[str]:
    """one registered cvar: it has a row, with the registered default and a role's requirements"""
    files = ", ".join(sorted({r.file for r in regs}))
    if len({r.default for r in regs}) > 1:
        return [f"cvar {name} is registered with different defaults ({files}); make them one"]
    if row is None:
        return [f"cvar {name} ({files}) has no row in CVARS; give it a role in {CVARS_FILE}"]
    out = []
    if row.default != regs[0].default:
        out.append(
            f"cvar {name}: the row's default {row.default!r} is not the registered {regs[0].default!r} ({CVARS_FILE})"
        )
    if row.role == "setting" and not any(name in st.cvars for st in settings.values()):
        out.append(
            f"cvar {name} has role setting but no SETTINGS row names it; add one in {MAP_FILE} or change the role"
        )
    return out


def check_picture_proof(name: str, row: drawcvars.CvarRow, specs: Mapping[str, SceneSpec]) -> list[str]:
    """a picture cvar has a proof: a shot of drawpaths_switches, or a scene whose differ is not empty"""
    proof = row.proof
    if proof is None:
        return [f"cvar {name} has role picture and no proof; add a shot or a scene in {CVARS_FILE}"]
    if proof[0] == "shot":
        return []
    spec = specs.get(proof[1])
    if spec is None:
        return [f"cvar {name}: its proof scene {proof[1]} is missing ({CVARS_FILE})"]
    if not spec.differ:
        return [f"cvar {name}: its proof scene {proof[1]} has no differ pair; add the pair to the scene"]
    return []


def check_cvars(
    registered: CvarFacts,
    rows: Mapping[str, drawcvars.CvarRow],
    settings: Mapping[str, drawpaths.Setting],
    specs: Mapping[str, SceneSpec],
) -> list[str]:
    """every cvar the renderer registers has a row that matches it, with what its role needs; every row is registered"""
    out: list[str] = []
    for name, regs in sorted(registered.items()):
        out += check_cvar_row(name, regs, rows.get(name), settings)
        if (row := rows.get(name)) and row.role == "picture":
            out += check_picture_proof(name, row, specs)
    out += [
        f"CVARS row {n} is stale: the renderer registers no such cvar; remove it in {CVARS_FILE}"
        for n in rows
        if n not in registered
    ]
    return out


def check_issue(mark: str, place: str) -> list[str]:
    if mark == drawpaths.UNFILED:
        return [f"issue mark not filed: {place}"]
    if mark and not ISSUE.fullmatch(mark):
        return [f"issue mark {mark!r} in {place} is not #<number>"]
    return []


def check_issues(rows: Mapping[str, drawcvars.CvarRow], specs: Mapping[str, SceneSpec]) -> list[str]:
    """every issue mark of a shot proof or of a drawpaths scene's differ is a filed issue number"""
    out: list[str] = []
    for name, row in rows.items():
        if row.proof and row.proof[0] == "shot":
            out += check_issue(row.proof[4], f"cvar {name}'s shot proof in {CVARS_FILE}")
    for scene, spec in specs.items():
        for pair in spec.differ:
            if len(pair) == 4:  # noqa: PLR2004
                out += check_issue(pair[3], f"scene {scene} differ pair {pair[:2]}")
    return out


def check_all(root: Path, specs: Sequence[SceneSpec]) -> list[str]:
    """every rule against the sources under root and the scenes"""
    by_name = {s.name: s for s in specs}
    registered = refsource.cvars(root)
    rows = drawcvars.CVARS
    settings = drawpaths.SETTINGS
    owned = {st.scene for st in settings.values()} | {SWITCHES}
    out = check_surface_flags(
        refsource.flag_reads(root, "SURF_"), refsource.surf_flags(root), drawpaths.KINDS, drawpaths.FLAG_ROLES
    )
    out += check_entity_flags(
        refsource.flag_reads(root, "RF"), drawpaths.drawn_entity_flags(), drawpaths.ENTITY_FLAG_ROLES
    )
    out += check_settings(settings, registered, rows)
    out += check_scenes(by_name, settings, drawcvars.switch_rows())
    out += check_references(
        root,
        by_name,
        drawpaths.ALSO,
        roles=drawpaths.FLAG_ROLES,
        entity_roles=drawpaths.ENTITY_FLAG_ROLES,
        owned=owned,
    )
    out += check_picks(refsource.picture_picks(root), drawpaths.PICTURE_PICKS)
    out += check_cvars(registered, rows, settings, by_name)
    return out + check_issues(rows, by_name)


# ---- the table ----


def md_row(cells: Sequence[object]) -> str:
    return "| " + " | ".join(str(c).replace("|", "\\|") for c in cells) + " |"


def md_table(head: Sequence[str], rows: Sequence[Sequence[object]]) -> list[str]:
    return [md_row(head), md_row(["---"] * len(head)), *(md_row(r) for r in rows)]


def summary(cells: Sequence[drawpaths.Cell]) -> list[str]:
    """the cell counts by status and by setting"""
    by_status = Counter(c.status for c in cells)
    by_setting = Counter(c.setting for c in cells)
    out = ["## Summary", "", f"{len(cells)} cells: " + ", ".join(f"{n} {s}" for s, n in sorted(by_status.items())), ""]
    out += md_table(["setting", "cells"], sorted(by_setting.items()))
    return out


def table() -> str:
    """the whole map as markdown: cells, flag roles, picture picks and cvar rows"""
    cells = drawpaths.cells()
    out = [*summary(cells), "", "## Cells", ""]
    out += md_table(
        ["subject", "drawer", "setting", "change", "status", "reason", "scene", "shots"],
        [
            (c.subject, c.drawer, c.setting, c.change, c.status, c.reason, c.scene, f"{c.shots[0]}-{c.shots[1]}")
            for c in cells
        ],
    )
    out += ["", "## Surface flag roles", ""]
    out += md_table(["flag", "role", "reason", "scene"], [(f, *r) for f, r in drawpaths.FLAG_ROLES.items()])
    out += ["", "## Entity flag roles", ""]
    out += md_table(["flag", "role", "reason", "scene"], [(f, *r) for f, r in drawpaths.ENTITY_FLAG_ROLES.items()])
    out += ["", "## Picture picks", ""]
    out += md_table(["file", "function", "reason"], [(*k, v) for k, v in drawpaths.PICTURE_PICKS.items()])
    out += ["", "## Cvars", ""]
    out += md_table(
        ["cvar", "role", "reason", "proof"], [(n, r.role, r.reason, r.proof or "") for n, r in drawcvars.CVARS.items()]
    )
    return "\n".join(out) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("command", choices=("check", "table"))
    ap.add_argument("--root", type=Path, default=ROOT, help="the repository root")
    args = ap.parse_args()
    if args.command == "table":
        sys.stdout.write(table())
        return 0
    failures = check_all(args.root, load())
    for line in failures:
        print(line)
    if not failures:
        print("draw-path map: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
