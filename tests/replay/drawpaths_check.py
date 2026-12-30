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
import inspect
import re
import sys
from collections import Counter
from collections.abc import Collection, Mapping, Sequence
from pathlib import Path

import refsource
from gen import drawcvars, drawpaths
from refsource import Define, Registration, Site
from scenes import SceneSpec, differ_parts, load
from scenes.common import NO_FOG

ROOT = Path(__file__).resolve().parents[2]
MAP_FILE = "tests/replay/gen/drawpaths.py"
CVARS_FILE = "tests/replay/gen/drawcvars.py"
SWITCHES = "drawpaths_switches"
GROUP = "drawpaths"  # the scenes' group folder
ISSUE = re.compile(r"#\d+")
EXAMPLES = 3  # how many differences of a kind a message shows

Facts = Mapping[str, set[Site]]
CvarFacts = Mapping[str, Sequence[Registration]]
Roles = Mapping[str, drawpaths.FlagRole]


def where(sites: Collection[Site]) -> str:
    return ", ".join(f"{s.file} {s.function}" for s in sorted(sites, key=lambda s: (s.file, s.function)))


def flag_value(define: Define) -> int | None:
    try:
        return int(define.value, 0)
    except ValueError:
        return None


def kind_flags(defs: Mapping[str, Define], kinds: Mapping[str, drawpaths.Kind], texinfo: Collection[str]) -> set[str]:
    """the names of the flags that a kind sets: those of game/q_shared.h, and those of ref_gl/gl_model.h that texinfo
    lists. gl_model.h's other flags are the renderer's own and reuse q_shared.h's values, so a value alone does not say
    which flag it is"""
    out = set()
    for name, d in defs.items():
        value = flag_value(d)
        texinfo_flag = d.header == refsource.HEADERS[0] or name in texinfo
        if texinfo_flag and value and any(k.flags & value == value for k in kinds.values()):
            out.add(name)
    return out


def check_flags(reads: Facts, covered: Collection[str], roles: Roles, table: str, add_to: str) -> list[str]:
    """every flag the renderer reads is covered (a kind's, a drawer's) or has a row of the roles table; every row's
    flag is still read"""
    out = [
        f"{flag}: read in {where(sites)} but in no {add_to} and no {table} row; add it to one in {MAP_FILE}"
        for flag, sites in sorted(reads.items())
        if flag not in covered and flag not in roles
    ]
    out += [
        f"{table} row {f} is stale: no renderer file reads it; remove it in {MAP_FILE}" for f in roles if f not in reads
    ]
    return out


def baseline(setting: drawpaths.Setting) -> bool:
    """whether the setting's own shots are the defaults' (its toggles are shots of their own after them)"""
    return not setting.cvars and setting.fog == NO_FOG and setting.map == drawpaths.MAP


def check_setting_cvar(
    name: str, cvar: str, values: tuple[str, str | None], registered: CvarFacts, rows: Mapping[str, drawcvars.CvarRow]
) -> list[str]:
    """one cvar that a setting sets or toggles. values: the value it gets, and the value it had before (None: its
    default). The cvar must be registered with its row's default, and the new value must differ from the old one"""
    registrations, row = registered.get(cvar, []), rows.get(cvar)
    if not registrations or row is None or any(r.default != row.default for r in registrations):
        now = "gone" if not registrations else f"registered with {sorted({r.default for r in registrations})}"
        had = f"its row has {row.default!r}" if row else "it has no row"
        return [f"review the draw-path map's setting {name}: cvar {cvar} is {now}, {had} ({CVARS_FILE})"]
    value, before = values
    if value == (row.default if before is None else before):
        return [f"review the draw-path map's setting {name}: cvar {cvar} at {value!r} changes nothing ({MAP_FILE})"]
    return []


def check_settings(
    settings: Mapping[str, drawpaths.Setting], registered: CvarFacts, rows: Mapping[str, drawcvars.CvarRow]
) -> list[str]:
    """each cvar a setting sets or toggles is registered with its row's default and set to another value, a cvar it
    sets has the role setting, and each setting but the baseline has a proof"""
    out: list[str] = []
    for name, setting in settings.items():
        changed: list[tuple[str, tuple[str, str | None]]] = [(c, (v, None)) for c, v in setting.cvars.items()]
        changed += [(t.cvar, (t.value, setting.cvars.get(t.cvar))) for t in setting.toggles]
        for cvar, values in changed:
            out += check_setting_cvar(name, cvar, values, registered, rows)
        out += [
            f"setting {name} sets cvar {cvar}, whose role is {rows[cvar].role}; make it setting in {CVARS_FILE}"
            for cvar in setting.cvars
            if cvar in rows and rows[cvar].role != "setting"
        ]
        proof = setting.proof
        if not baseline(setting) and not (proof.logs or proof.counts or proof.toggle):
            out.append(f"setting {name} has no proof (logs, counts or a toggle of a cvar) in {MAP_FILE}")
        if proof.toggle and proof.toggle not in {t.cvar for t in setting.toggles}:
            out.append(
                f"setting {name}: proof.toggle {proof.toggle} is not the cvar of any of its toggles ({MAP_FILE})"
            )
    return out


def pair_diffs(label: str, expected: Sequence[Sequence[object]], actual: Sequence[Sequence[object]]) -> list[str]:
    """the pairs a scene lacks or adds against the ones the map gives it (counted, so a repeated pair shows too)"""
    counted_expected, counted_actual = Counter(tuple(p) for p in expected), Counter(tuple(p) for p in actual)
    missing = list((counted_expected - counted_actual).elements())
    extra = list((counted_actual - counted_expected).elements())
    out = []
    if missing:
        out.append(f"{label}: {len(missing)} missing, e.g. {missing[:EXAMPLES]}")
    if extra:
        out.append(f"{label}: {len(extra)} added, e.g. {extra[:EXAMPLES]}")
    return out


def check_scene(
    spec: SceneSpec | None,
    name: str,
    expected: tuple[Sequence[Sequence[object]], Sequence[Sequence[object]]],
    proof: tuple[dict[int, dict[str, int]], list[str]] | None,
) -> list[str]:
    """a drawpaths scene declares the differ, same (and counts and logs) the map gives it"""
    fix = f"take them from drawpaths.assertions() and proof() in scenes/{GROUP}/{name}.py"
    if spec is None:
        return [f"scene {name} is missing; add scenes/{GROUP}/{name}.py, which takes its assertions from {MAP_FILE}"]
    out = pair_diffs(f"scene {name} differ", expected[0], spec.differ)
    out += pair_diffs(f"scene {name} same", expected[1], spec.same)
    counts = {frame: dict(c) for frame, c in spec.counts.items()}
    if proof and counts != proof[0]:
        out.append(f"scene {name} counts are {counts}, the map's are {proof[0]}")
    if proof and list(spec.logs) != proof[1]:
        out.append(f"scene {name} logs are {list(spec.logs)}, the map's are {proof[1]}")
    return [f"{line}; {fix}" for line in out]


def check_scenes(
    specs: Mapping[str, SceneSpec],
    settings: Mapping[str, drawpaths.Setting],
    switches: Mapping[str, drawpaths.SwitchShot],
) -> list[str]:
    """the scene of each setting, and drawpaths_switches, declare what the map gives them; the group holds no other"""
    out: list[str] = []
    for name, setting in settings.items():
        shots = drawpaths.plan(name)
        expected = drawpaths.assertions(shots)
        out += check_scene(specs.get(setting.scene), setting.scene, expected, drawpaths.proof(name, shots))
    out += check_scene(specs.get(SWITCHES), SWITCHES, drawpaths.assertions(drawpaths.switch_plan(switches)), None)
    owned = {s.scene for s in settings.values()} | {SWITCHES}
    out += [
        f"scene {s.name} is in the {GROUP} group but is no setting's scene; add its setting in {MAP_FILE} or move it"
        for s in specs.values()
        if s.group == GROUP and s.name not in owned
    ]
    return out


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
    root: Path, names: Collection[str], also: Mapping[str, tuple[str, str]], tables: Mapping[str, Roles]
) -> list[str]:
    """every scene that the map's tables name exists. names: the replay scenes, and the drawpaths scenes whether they
    exist or not (check_scenes reports a missing one)"""
    out = [
        f"OTHER_SCENES entry {what!r}: scene {scene} is not in {path}; fix or remove it in {MAP_FILE}"
        for what, (path, scene) in also.items()
        if not scene_defined(root, path, scene, names)
    ]
    for table, rows in tables.items():
        out += [
            f"{table} row {flag}: scene {row.scene} does not exist; name a scene of tests/replay/scenes in {MAP_FILE}"
            for flag, row in rows.items()
            if row.scene and row.scene not in names
        ]
    return out


def check_picks(found: Collection[Site], listed: Mapping[tuple[str, str], str]) -> list[str]:
    """every function that takes a face's picture straight from its texinfo has a PICTURE_PICKS row, and every row
    names such a function"""
    keys = {(s.file, s.function) for s in found}
    out = [
        f"a face's picture is taken without the animation in {file} {function}; add it to PICTURE_PICKS with the "
        f"reason, or draw through R_TextureAnimation ({MAP_FILE})"
        for file, function in sorted(keys - set(listed))
    ]
    out += [
        f"PICTURE_PICKS row {file} {function} is stale: no such function takes a picture from its texinfo; remove it "
        f"in {MAP_FILE}"
        for file, function in sorted(set(listed) - keys)
    ]
    return out


def check_cvar_row(
    name: str,
    registrations: Sequence[Registration],
    row: drawcvars.CvarRow | None,
    settings: Mapping[str, drawpaths.Setting],
) -> list[str]:
    """one registered cvar: its registrations agree, its row has the registered default, and a cvar with the role
    setting is set by a SETTINGS row"""
    files = ", ".join(sorted({r.file for r in registrations}))
    if len({r.default for r in registrations}) > 1:
        return [f"cvar {name} is registered with different defaults ({files}); make them one"]
    if row is None:
        return [f"cvar {name} ({files}) has no row in CVARS; give it a role in {CVARS_FILE}"]
    out = []
    if row.default != registrations[0].default:
        out.append(
            f"cvar {name}: the row's default {row.default!r} is not the registered {registrations[0].default!r} "
            f"({CVARS_FILE})"
        )
    if row.role == "setting" and not any(name in s.cvars for s in settings.values()):
        out.append(
            f"cvar {name} has role setting but no SETTINGS row sets it; add one in {MAP_FILE} or change the role"
        )
    return out


def scene_names_cvar(spec: SceneSpec, cvar: str, settings: Mapping[str, drawpaths.Setting]) -> bool:
    """whether the scene acts on the cvar: a setting's scene that sets or toggles it, or another whose source names
    it"""
    for setting in settings.values():
        if setting.scene == spec.name:
            return cvar in setting.cvars or cvar in {t.cvar for t in setting.toggles}
    return f'"{cvar}"' in inspect.getsource(spec.build)


def check_picture_proof(
    name: str, row: drawcvars.CvarRow, specs: Mapping[str, SceneSpec], settings: Mapping[str, drawpaths.Setting]
) -> list[str]:
    """a picture cvar has a proof: a shot of drawpaths_switches, or a scene that acts on it and has a differ pair"""
    proof = row.proof
    if proof is None:
        return [f"cvar {name} has role picture and no proof; add a shot or a scene in {CVARS_FILE}"]
    if isinstance(proof, drawpaths.SwitchShot):
        return []
    spec = specs.get(proof.scene)
    if spec is None:
        return [f"cvar {name}: its proof scene {proof.scene} is missing ({CVARS_FILE})"]
    if not spec.differ:
        return [f"cvar {name}: its proof scene {proof.scene} has no differ pair; add the pair to the scene"]
    if not scene_names_cvar(spec, name, settings):
        return [f"cvar {name}: its proof scene {proof.scene} does not set it; name a scene that does in {CVARS_FILE}"]
    return []


def check_cvars(
    registered: CvarFacts,
    rows: Mapping[str, drawcvars.CvarRow],
    settings: Mapping[str, drawpaths.Setting],
    specs: Mapping[str, SceneSpec],
) -> list[str]:
    """every cvar the renderer registers has a row that matches it, with what its role needs; every row is registered"""
    out: list[str] = []
    for name, registrations in sorted(registered.items()):
        out += check_cvar_row(name, registrations, rows.get(name), settings)
        if (row := rows.get(name)) and row.role == "picture":
            out += check_picture_proof(name, row, specs, settings)
    out += [
        f"CVARS row {n} is stale: the renderer registers no such cvar; remove it in {CVARS_FILE}"
        for n in rows
        if n not in registered
    ]
    return out


def check_issue(mark: str, place: str) -> list[str]:
    if not mark or ISSUE.fullmatch(mark):
        return []
    if mark == drawpaths.UNFILED:
        return [f"issue mark not filed: {place}; file the issue and put its number there"]
    return [f"issue mark {mark!r} in {place} is not #<number>"]


def check_issues(
    rows: Mapping[str, drawcvars.CvarRow], known: Sequence[drawpaths.Known], specs: Mapping[str, SceneSpec]
) -> list[str]:
    """every issue mark is a filed issue number. Marks are written in a cvar's shot proof, in a KNOWN row, and in the
    differ pairs of scenes outside the drawpaths group (the drawpaths scenes' marks come from the first two)"""
    out: list[str] = []
    for name, row in rows.items():
        if isinstance(row.proof, drawpaths.SwitchShot):
            out += check_issue(row.proof.issue, f"cvar {name}'s shot proof in {CVARS_FILE}")
    for k, entry in enumerate(known):
        out += check_issue(entry.issue, f"KNOWN row {k} in {MAP_FILE}")
    for scene, spec in specs.items():
        if spec.group != GROUP:
            for pair in spec.differ:
                out += check_issue(differ_parts(pair)[3], f"scene {scene}'s differ pair {pair[:2]}")
    return out


def check_all(root: Path, specs: Sequence[SceneSpec]) -> list[str]:
    """every rule against the sources under root and the scenes"""
    by_name = {s.name: s for s in specs}
    registered = refsource.cvars(root)
    rows, settings = drawcvars.CVARS, drawpaths.SETTINGS
    covered = kind_flags(refsource.surf_flags(root), drawpaths.KINDS, drawpaths.RENDERER_TEXINFO_FLAGS)
    out = check_flags(refsource.flag_reads(root, "SURF_"), covered, drawpaths.FLAG_ROLES, "FLAG_ROLES", "kind")
    drawn = drawpaths.drawn_entity_flags()
    out += check_flags(
        refsource.flag_reads(root, r"RF2?_"), drawn, drawpaths.ENTITY_FLAG_ROLES, "ENTITY_FLAG_ROLES", "drawer"
    )
    out += check_settings(settings, registered, rows)
    out += check_scenes(by_name, settings, drawcvars.switch_rows())
    names = set(by_name) | {s.scene for s in settings.values()} | {SWITCHES}
    tables = {"FLAG_ROLES": drawpaths.FLAG_ROLES, "ENTITY_FLAG_ROLES": drawpaths.ENTITY_FLAG_ROLES}
    out += check_references(root, names, drawpaths.OTHER_SCENES, tables)
    out += check_picks(refsource.picture_picks(root), drawpaths.PICTURE_PICKS)
    out += check_cvars(registered, rows, settings, by_name)
    return out + check_issues(rows, drawpaths.KNOWN, by_name)


# ---- the table ----


def md_row(cells: Sequence[object]) -> str:
    return "| " + " | ".join(str(c).replace("|", "\\|") for c in cells) + " |"


def md_table(head: Sequence[str], rows: Sequence[Sequence[object]]) -> list[str]:
    return [md_row(head), md_row(["---"] * len(head)), *(md_row(r) for r in rows)]


def summary(cells: Sequence[drawpaths.Cell]) -> list[str]:
    """the cell counts by status and by setting"""
    by_status = Counter(c.status for c in cells)
    by_setting = Counter(c.setting or "(any)" for c in cells)
    out = ["## Summary", "", f"{len(cells)} cells: " + ", ".join(f"{n} {s}" for s, n in sorted(by_status.items())), ""]
    out += md_table(["setting", "cells"], sorted(by_setting.items()))
    return out


def proof_text(proof: drawcvars.CvarProof) -> str:
    """a cvar's proof as the table shows it"""
    if proof is None:
        return ""
    if isinstance(proof, drawcvars.SceneProof):
        return f"scene {proof.scene}"
    region = f", {proof.region}" if proof.region else ""
    return f"shot: {proof.value} on {proof.base}{region}" + (f" ({proof.issue})" if proof.issue else "")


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
    for title, roles in (
        ("Surface flag roles", drawpaths.FLAG_ROLES),
        ("Entity flag roles", drawpaths.ENTITY_FLAG_ROLES),
    ):
        out += ["", f"## {title}", ""]
        out += md_table(["flag", "role", "effect", "scene"], [(f, r.role, r.effect, r.scene) for f, r in roles.items()])
    out += ["", "## Picture picks", ""]
    out += md_table(["file", "function", "reason"], [(*k, v) for k, v in drawpaths.PICTURE_PICKS.items()])
    out += ["", "## Cvars", ""]
    out += md_table(
        ["cvar", "role", "effect", "proof"],
        [(n, r.role, r.effect, proof_text(r.proof)) for n, r in drawcvars.CVARS.items()],
    )
    return "\n".join(out) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("command", choices=("check", "table"))
    args = ap.parse_args()
    if args.command == "table":
        sys.stdout.write(table())
        return 0
    failures = check_all(ROOT, load())
    for line in failures:
        print(line)
    if not failures:
        print("draw-path map: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
