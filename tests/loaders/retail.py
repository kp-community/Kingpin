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
"""retail.py: the collision answers on the original game's maps (tests/README.md, "The collision answers"). The maps
come from the game's Pak0.pak, which must be the one the retail scenes name (its SHA-256 is checked); a fixed set of
queries over each (sweeps of a point and of boxes, position tests, point contents, the inline models through their
entities' origins and angles, every cluster's visibility rows, the area connections with the portals closed, each
opened alone and all open) is run by kpcmodel or kphost, and the answer lines are compared as digests of blocks of 64
lines with the ones committed (answers/retail/MAP.txt), so that no answer text of the game's data is in the
repository. Blessing a map's digests needs the properties every answer must have, the independent trace opinion
(formats/cmoracle.py) and a sample the owner reads; the full answers go to a folder outside the repository.

  retail.py survey --game DIR                       the maps of the pak and what each has of what the tests look for
  retail.py check --game DIR --exe PROGRAM --out DIR     run and compare (exit 77: no game folder or another pak)
  retail.py bless --game DIR --exe PROGRAM --out DIR --store DIR    check the answers and write the digests"""

import argparse
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path
from typing import Any

TESTS = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(TESTS), str(TESTS / "replay")]

from loaders.formats import bsp, cmoracle  # noqa: E402
from loaders.formats import cmquery as q  # noqa: E402

SKIPPED = 77
MAPS = ("kpdm1", "sr1", "sy1", "ty1")
PAK = "Pak0.pak"
BLOCK = 64  # answer lines to a digest
DIGESTS = Path(__file__).resolve().parent / "answers" / "retail"
WATER_BITS, LADDER = 0x38, 0x20000000
MASKS = (3, 0x2010003, 0x6000003, 0x38)  # solid, player solid, shot, water
BOXES = (
    ((0, 0, 0), (0, 0, 0)),
    ((-16, -16, -24), (16, 16, 32)),  # standing
    ((-16, -16, -24), (16, 16, 4)),  # crouching
    ((-2, -2, -2), (2, 2, 2)),  # a projectile
)
SWEEPS, POSITION_TESTS, POINTS = 2000, 500, 500
POINT_BOX = ((0, 0, 0), (0, 0, 0))
MIN_BACK = 0.5  # a hit nearer than this to its start has no room for the point 1/8 back
ORACLE_TOLERANCE = 1e-3
PAK_SHA = "3624ded71d7acf9a6b7670c38e4898d05700b03046d0ea20cc94bc860a49ac43"  # the retail scenes' data.txt names it


class Rng:
    """xorshift32: the same numbers whatever the Python"""

    def __init__(self, seed: int) -> None:
        self.state = seed & 0xFFFFFFFF or 1

    def next(self) -> int:
        x = self.state
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.state = x
        return x

    def below(self, n: int) -> int:
        return self.next() % n


def pak_entries(path: Path) -> dict[str, tuple[int, int]]:
    with path.open("rb") as f:
        _, dirofs, dirlen = struct.unpack("<4sii", f.read(12))
        f.seek(dirofs)
        directory = f.read(dirlen)
    out = {}
    for i in range(dirlen // 64):
        name, pos, length = struct.unpack("<56sii", directory[i * 64 : i * 64 + 64])
        out[name.split(b"\0")[0].decode()] = (pos, length)
    return out


def pak_path(game: Path) -> Path:
    for name in (PAK, PAK.lower()):
        if (game / "main" / name).exists():
            return game / "main" / name
    return game / "main" / PAK


def verify_pak(game: Path) -> str:
    """ "" when the game folder holds the pak the scenes name, else why not"""
    path = pak_path(game)
    if not path.exists():
        return f"no {path}"
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return "" if digest == PAK_SHA else f"{path} is not the retail pak (sha256 {digest})"


def read_map(game: Path, name: str) -> bytes:
    pos, length = pak_entries(pak_path(game))[f"maps/{name}.bsp"]
    with pak_path(game).open("rb") as f:
        f.seek(pos)
        return f.read(length)


# ---- the queries ----


def grid(rng: Rng, lo: float, hi: float) -> float:
    """a multiple of 1/8 from lo to hi"""
    return (int(lo * 8) + rng.below(int((hi - lo) * 8) + 1)) / 8


def entities(text: str) -> list[dict[str, str]]:
    """the entities of an entity string as key/value dictionaries"""
    return [dict(re.findall(r'"([^"]*)" "([^"]*)"', block)) for block in re.findall(r"\{([^}]*)\}", text)]


def model_placement(ent: dict[str, str]) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    """the origin and the angles an entity gives its model (the angles key, else the angle key as a yaw)"""
    origin = tuple(q.f32(float(v)) for v in ent.get("origin", "0 0 0").split()[:3])
    if "angles" in ent:
        angles = tuple(q.f32(float(v)) for v in ent["angles"].split()[:3])
    else:
        yaw = float(ent.get("angle", "0"))
        angles = (0.0, q.f32(yaw) if yaw >= 0 else 0.0, 0.0)
    return origin, angles  # type: ignore[return-value]


class Plan:
    """the queries of one map: their lines, and what each is (for the checks)"""

    def __init__(self, name: str, b: bsp.Bsp, index: int) -> None:
        self.name = name
        self.b = b
        self.lines: list[str] = ["load . cl=0 flush=1"]
        self.meta: list[dict[str, Any]] = [{"kind": "load"}]
        self.open_start = False
        self.open_leaves = [
            i
            for i, leaf in enumerate(b.leafs)
            if leaf.contents == 0 and leaf.cluster >= 0 and all(leaf.mins[k] < leaf.maxs[k] for k in range(3))
        ]
        rng = Rng(0x9E3779B9 ^ (index + 1) * 2654435761)
        world = b.models[0]
        lo = [float(v) for v in world.mins]
        hi = [float(v) for v in world.maxs]
        self.sweeps(rng, lo, hi)
        self.positions(rng, lo, hi)
        self.points(rng, lo, hi)
        self.models(rng)
        self.visibility()
        self.areas()

    def add(self, line: str, **meta: object) -> None:
        self.lines.append(line)
        self.meta.append(meta)

    def random_point(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> tuple[float, float, float]:
        """three times in four a point in the bounds of a leaf that has a cluster and no contents (so most points are
        in the open, where a sweep has something to do), else one in the world's bounds"""
        self.open_start = bool(self.open_leaves and rng.below(4))
        if self.open_start:
            leaf = self.b.leafs[self.open_leaves[rng.below(len(self.open_leaves))]]
            return tuple(grid(rng, leaf.mins[i], leaf.maxs[i]) for i in range(3))  # type: ignore[return-value]
        return tuple(grid(rng, lo[i], hi[i]) for i in range(3))  # type: ignore[return-value]

    def sweeps(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(SWEEPS):
            start = self.random_point(rng, lo, hi)
            end = tuple(start[i] + (rng.below(8193) - 4096) / 8 for i in range(3))
            if end == start:
                end = (start[0] + 8, start[1], start[2])
            box = BOXES[rng.below(len(BOXES))]
            mask = MASKS[rng.below(len(MASKS))]
            self.add(
                q.trace(start, end, *box, head="world", mask=mask),
                kind="sweep",
                start=start,
                end=end,
                box=box,
                mask=mask,
                open=self.open_start,
            )

    def positions(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(POSITION_TESTS):
            at = self.random_point(rng, lo, hi)
            box = BOXES[rng.below(len(BOXES))]
            mask = MASKS[rng.below(len(MASKS))]
            self.add(q.trace(at, at, *box, head="world", mask=mask), kind="position", start=at, box=box, mask=mask)

    def points(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(POINTS):
            self.add(q.point(self.random_point(rng, lo, hi)), kind="point")

    def models(self, rng: Rng) -> None:
        """each inline model through the origin and angles its entity gives it: six sweeps and three points about it"""
        placed: dict[int, tuple[tuple[float, ...], tuple[float, ...]]] = {}
        for ent in entities(self.b.entities.split(b"\0")[0].decode("latin-1")):
            model = ent.get("model", "")
            if re.fullmatch(r"\*\d+", model):
                placed.setdefault(int(model[1:]), model_placement(ent))
        for number in range(1, len(self.b.models)):
            origin, angles = placed.get(number, ((0.0, 0.0, 0.0), (0.0, 0.0, 0.0)))
            m = self.b.models[number]
            centre = [q.f32((m.mins[i] + m.maxs[i]) / 2) for i in range(3)]
            reach = max(m.maxs[i] - m.mins[i] for i in range(3)) / 2 + 64
            ang = angles if any(angles) else None
            for _ in range(6):
                start = tuple(
                    q.f32(origin[i] + centre[i] + (rng.below(int(reach) * 16 + 1) - int(reach) * 8) / 8)
                    for i in range(3)
                )
                end = tuple(
                    q.f32(origin[i] + centre[i] + (rng.below(int(reach) * 16 + 1) - int(reach) * 8) / 8)
                    for i in range(3)
                )
                box = BOXES[rng.below(len(BOXES))]
                self.add(
                    q.trace(start, end, *box, head=f"model:{number}", mask=-1, org=origin, ang=ang),
                    kind="model sweep",
                    start=start,
                    end=end,
                    model=number,
                    box=box,
                    rotated=ang is not None,
                )
            for _ in range(3):
                p = tuple(
                    q.f32(origin[i] + centre[i] + (rng.below(int(reach) * 16 + 1) - int(reach) * 8) / 8)
                    for i in range(3)
                )
                self.add(
                    f"tpoint {q.vec(*p)} head=model:{number} org={q.vec(*origin)} ang={q.vec(*(ang or (0, 0, 0)))}",
                    kind="model point",
                )

    def visibility(self) -> None:
        for cluster in range(self.b.numclusters()):
            self.add(f"pvs {cluster}", kind="pvs")
            self.add(f"phs {cluster}", kind="phs")
            self.add(f"selfvis {cluster}", kind="selfvis", cluster=cluster)

    def areas(self) -> None:
        count = len(self.b.areas)
        portals = sorted({p.portalnum for p in self.b.areaportals})
        states: list[list[tuple[str, int]]] = [[]] + [[("open", n)] for n in portals] + [[("open", n) for n in portals]]
        for state, opened in enumerate(states):
            for action, number in opened:
                if action == "open":
                    self.add(f"portal {number} 1", kind="portal", state=state)
            for a in range(count):
                self.add(f"areabits {a}", kind="areabits", state=state, area=a, count=count)
                for b in range(count):
                    self.add(f"conn {a} {b}", kind="conn", state=state, a=a, b=b)
            for _action, number in opened:
                self.add(f"portal {number} 0", kind="portal", state=state)


# ---- running ----


def prepare(game: Path, out: Path) -> dict[str, Plan]:
    """the maps and the queries in OUT/game/main/maps, and the manifest the program reads"""
    maps = out / "game" / "main" / "maps"
    maps.mkdir(parents=True, exist_ok=True)
    plans = {}
    manifest = ["loadercases 1"]
    for index, name in enumerate(MAPS):
        data = read_map(game, name)
        (maps / f"{name}.bsp").write_bytes(data)
        plan = Plan(name, bsp.parse(data), index)
        (maps / f"{name}.queries").write_text("\n".join(plan.lines) + "\n", newline="\n")
        manifest.append(f"case retail.{name} side=engine loader=ctrace file=maps/{name}.bsp group=retail")
        plans[name] = plan
    (out / "cases.txt").write_text("\n".join(manifest) + "\n", newline="\n")
    return plans


def run_program(exe: str, out: Path) -> dict[str, list[str]]:
    """the answers by map (the answer text of each query), and the platform"""
    results = out / "results.txt"
    with tempfile.TemporaryDirectory(prefix="kpr") as home:
        command = [exe, "--home", home, "--loader-cases", str(out / "cases.txt"), "--loader-out", str(results)]
        command += ["--loader-group", "retail"]
        run = subprocess.run(command, capture_output=True, text=True, check=False, cwd=out / "game", timeout=3600)  # noqa: S603
    if not results.exists():
        sys.exit(f"{exe} left no results: exit {run.returncode}: {run.stderr[-300:]}")
    answers: dict[str, dict[int, str]] = {}
    platform = ""
    for line in results.read_text().splitlines():
        words = line.split(" ", 3)
        if words[0] == "answer" and len(words) == 4:  # noqa: PLR2004
            answers.setdefault(words[1].removeprefix("retail."), {})[int(words[2])] = words[3]
        elif words[0] == "result":
            m = re.search(r"platform=(\S+)", line)
            platform = m.group(1) if m else platform
    run_answers = {n: [a[i] for i in sorted(a)] for n, a in answers.items()}
    run_answers["platform"] = [platform]
    return run_answers


def digests(lines: Sequence[str]) -> list[str]:
    return [
        hashlib.sha256("\n".join(lines[i : i + BLOCK]).encode()).hexdigest()[:16] for i in range(0, len(lines), BLOCK)
    ]


def read_digests(name: str) -> dict[str, str]:
    path = DIGESTS / f"{name}.txt"
    out = {}
    if path.exists():
        for line in path.read_text().splitlines():
            block, sha = line.split(" ")
            out[block] = sha
    return out


def compare(name: str, answers: Sequence[str], platform: str) -> list[str]:
    """the blocks of a map's answers that are not the committed digests (this platform's own where it has them)"""
    have = read_digests(name)
    problems = []
    for block, sha in enumerate(digests(answers)):
        want = have.get(f"{block}@{platform}", have.get(str(block)))
        if want != sha:
            first = block * BLOCK
            problems.append(f"{name}: block {block} (answers {first} to {first + BLOCK - 1}) is {sha}, expected {want}")
    stale = sorted(int(k.split("@")[0]) for k in have if int(k.split("@")[0]) >= len(digests(answers)))
    problems += [f"{name}: block {b} is pinned and the answers have no such block" for b in stale]
    return problems


# ---- the properties of an answer, the independent opinion, the sample ----


def f32(x: float) -> float:
    return float(struct.unpack("<f", struct.pack("<f", x))[0])


def bits_float(word: str) -> float:
    return float(struct.unpack("<f", struct.pack("<I", int(word, 16)))[0])


def vec_floats(word: str) -> tuple[float, ...]:
    return tuple(bits_float(w) for w in word.split(","))


def inside_brush(brushes: Sequence[cmoracle.Brush], p: Sequence[float], mask: int) -> bool:
    """whether the point is inside a brush whose contents have the mask"""
    return any(
        b.contents & mask and all(sum(n[i] * p[i] for i in range(3)) - d <= 0 for n, d in b.planes) for b in brushes
    )


def properties(plan: Plan, answers: Sequence[str]) -> list[str]:
    """the checks an answer must pass on its own: the end point is the start plus the fraction of the way (the end
    itself at fraction 1), the plane of a hit is one of the map's and its contents are in the mask, the point 1/8 back
    from the hit of a point sweep is in no brush of the mask, the start of a point sweep that starts solid is in one, a
    cluster sees itself, and the areas' connections (area_properties)"""
    brushes = cmoracle.world_brushes(plan.b)
    plane_bits = {tuple(struct.pack("<f", v) for v in (*p.normal, p.dist)) for p in plan.b.planes}
    problems: list[str] = []
    connected: dict[tuple[int, int, int], int] = {}
    for i, (meta, answer) in enumerate(zip(plan.meta, answers, strict=True)):
        fields = q.parse_answer(answer)[1]
        if meta["kind"] == "sweep":
            problems += sweep_properties(i, meta, fields, plane_bits, brushes)
        elif meta["kind"] == "selfvis" and (fields["pvs"] != "1" or fields["phs"] != "1"):
            problems.append(f"{i}: cluster {meta['cluster']} does not see itself ({answer})")
        elif meta["kind"] == "conn":
            connected[(meta["state"], meta["a"], meta["b"])] = int(fields["c"])
    return problems + area_properties(plan, answers, connected)


def area_properties(plan: Plan, answers: Sequence[str], connected: dict[tuple[int, int, int], int]) -> list[str]:
    """the connection of areas is the same each way and is what each area's bit row says"""
    problems = []
    for (state, a, b), value in connected.items():
        if connected.get((state, b, a), value) != value:
            problems.append(f"connection {a} {b} is not {b} {a} (portal state {state})")
        if a == b and not value:
            problems.append(f"area {a} is not connected to itself (portal state {state})")
    for i, (meta, answer) in enumerate(zip(plan.meta, answers, strict=True)):
        if meta["kind"] == "areabits" and meta["area"] != 0:
            row = bytes.fromhex(q.parse_answer(answer)[1]["bits"])
            problems += [
                f"{i}: area {meta['area']}'s bit {b} is not its connection (state {meta['state']})"
                for b in range(meta["count"])
                if bool(row[b >> 3] >> (b & 7) & 1) != bool(connected[(meta["state"], meta["area"], b)])
            ]
    return problems


def sweep_properties(
    i: int,
    meta: dict[str, Any],
    f: dict[str, str],
    plane_bits: set[tuple[bytes, ...]],
    brushes: Sequence[cmoracle.Brush],
) -> list[str]:
    problems = []
    start, end, mask = meta["start"], meta["end"], meta["mask"]
    fraction = bits_float(f["fr"])
    endpos = vec_floats(f["end"])
    if fraction == 1.0:
        wanted = tuple(f32(v) for v in end)
    else:
        wanted = tuple(f32(start[k] + f32(fraction * f32(end[k] - start[k]))) for k in range(3))
    if [struct.pack("<f", v) for v in endpos] != [struct.pack("<f", v) for v in wanted]:
        problems.append(f"{i}: the end point is not start + fraction * (end - start): {endpos} against {wanted}")
    point = meta["box"] == POINT_BOX
    if fraction < 1.0 and f["ss"] != "1":
        plane = tuple(struct.pack("<f", v) for v in (*vec_floats(f["pn"]), bits_float(f["pd"])))
        if plane not in plane_bits:
            problems.append(f"{i}: the plane of the hit is not one of the map's")
        if not int(f["ct"], 16) & mask:
            problems.append(f"{i}: the hit's contents {f['ct']} are not in the mask {mask:x}")
        length = sum((end[k] - start[k]) ** 2 for k in range(3)) ** 0.5
        if meta["open"] and point and fraction * length > MIN_BACK:
            back = tuple(endpos[k] - (end[k] - start[k]) / length / 8 for k in range(3))
            if inside_brush(brushes, back, mask):
                problems.append(f"{i}: the point 1/8 back from the hit is inside a brush of the mask")
    if meta["open"] and point and f["ss"] == "1" and not inside_brush(brushes, start, mask):
        problems.append(f"{i}: a point sweep that starts solid starts in no brush of the mask")
    return problems


def oracle_problems(plan: Plan, answers: Sequence[str], limit: int = SWEEPS) -> tuple[list[str], int, int]:
    """the sweeps against the independent clip: the disagreements the engine's own way of looking at brushes does not
    explain, the number compared, and the number it explains. It explains an answer that misses a brush every leaf of
    which that lists it does not all show to the mask (a brush the compiler listed in leaves of another contents), and a
    start the clip calls inside a brush only because it is on the brush's face or because that brush is hidden so"""
    brushes = cmoracle.world_brushes(plan.b)
    problems = []
    explained = done = 0
    for i, (meta, answer) in enumerate(zip(plan.meta, answers, strict=True)):
        if meta["kind"] != "sweep" or done >= limit:
            continue
        done += 1
        f = q.parse_answer(answer)[1]
        r = cmoracle.trace(brushes, meta["start"], meta["end"], meta["box"], meta["mask"])
        wrong = disagreement(f, r)
        if not wrong:
            continue
        mask = meta["mask"]
        fraction = bits_float(f["fr"])
        missed = fraction > r.fraction + ORACLE_TOLERANCE and (
            any(cmoracle.hidden(b, mask) for b in r.hit_brushes) or (r.fraction <= ORACLE_TOLERANCE and f["ss"] == "1")
        )
        started = (
            f["ss"] == "0" and r.startsolid and (r.touching or all(cmoracle.hidden(b, mask) for b in r.inside_brushes))
        )
        true_fraction = cmoracle.trace(brushes, meta["start"], meta["end"], meta["box"], mask, epsilon=0.0).fraction
        grazed = (
            fraction + ORACLE_TOLERANCE >= true_fraction and not started
        )  # the sweep reaches no brush the 1/32 adds
        if (missed or started or grazed) and fraction + ORACLE_TOLERANCE >= r.fraction:
            explained += 1
        else:
            problems.append(f"{i}: {meta['start']} to {meta['end']} box {meta['box']} mask {mask:x}: {wrong}")
    return problems, done, explained


def disagreement(f: dict[str, str], r: cmoracle.Result) -> str:
    """how the engine's answer differs from the clip's (empty: it does not)"""
    fraction = bits_float(f["fr"])
    wrong = []
    if abs(fraction - r.fraction) > ORACLE_TOLERANCE:
        wrong.append(f"fraction {fraction:.6f} against {r.fraction:.6f}")
    if (f["ss"] == "1") != r.startsolid:
        wrong.append(f"start solid {f['ss']} against {int(r.startsolid)}")
    if f["ss"] == "0" and fraction < 1 and r.fraction < 1 and not wrong and int(f["ct"], 16) not in r.tied:
        wrong.append(f"contents {f['ct']} against {[hex(c) for c in r.tied]}")
    return "; ".join(wrong)


FLOOR, WALL = 0.7, 0.1  # the z of a normal that makes a hit a floor (or a ceiling, below minus) and a wall (within)


def category(meta: dict[str, Any], f: dict[str, str]) -> str:
    """what an answer is, for the sample"""
    fraction = bits_float(f["fr"])
    normal = vec_floats(f["pn"])
    contents = int(f["ct"], 16)
    if f["ss"] == "1":
        return "start solid"
    if meta["kind"] == "model sweep" and fraction < 1:
        return "a model"
    checks = (
        (fraction == 1.0, "no hit"),
        (bool(contents & WATER_BITS), "water"),
        (bool(contents & LADDER), "ladder"),
        (normal[2] > FLOOR, "floor"),
        (normal[2] < -FLOOR, "ceiling"),
        (abs(normal[2]) < WALL, "wall"),
    )
    return next((name for ok, name in checks if ok), "slope")


def sample(plan: Plan, answers: Sequence[str]) -> list[str]:
    """about ten answers for a person to read: a hit on a wall, a floor, a ceiling, in water, on a ladder, a model's, a
    start solid, a miss"""
    chosen: dict[str, str] = {}
    for meta, answer in zip(plan.meta, answers, strict=True):
        if meta["kind"] in ("sweep", "model sweep"):
            f = q.parse_answer(answer)[1]
            chosen.setdefault(category(meta, f), describe(meta, f))
    return [f"{k}: {v}" for k, v in chosen.items()]


def describe(meta: dict[str, Any], f: dict[str, str]) -> str:
    where = vec_floats(f["end"])
    normal = vec_floats(f["pn"])
    return (
        f"{meta.get('start')} to {meta.get('end')} box {meta.get('box')} -> fraction {bits_float(f['fr']):.5f} at "
        f"({where[0]:.3f} {where[1]:.3f} {where[2]:.3f}), normal ({normal[0]:.3f} {normal[1]:.3f} {normal[2]:.3f}), "
        f"surface {f['sn']!r} flags {f['sf']} contents {f['ct']} start solid {f['ss']}"
    )


# ---- commands ----


def survey(game: Path) -> int:
    entries = pak_entries(pak_path(game))
    print(f"{'map':14} brushes portals water ladders models slanted areas clusters")
    rows = []
    with pak_path(game).open("rb") as pak:
        for name in sorted(entries):
            if not (name.startswith("maps/") and name.endswith(".bsp")):
                continue
            pos, length = entries[name]
            pak.seek(pos)
            b = bsp.parse(pak.read(length))
            slanted = sum(1 for s in b.brushsides if b.planes[s.planenum].type >= 3)  # noqa: PLR2004
            water = sum(1 for x in b.brushes if x.contents & WATER_BITS)
            ladders = sum(1 for x in b.brushes if x.contents & LADDER)
            rows.append(
                (
                    name[5:-4],
                    len(b.brushes),
                    len(b.areaportals),
                    water,
                    ladders,
                    len(b.models) - 1,
                    slanted,
                    len(b.areas),
                    b.numclusters(),
                )
            )
    for row in rows:
        mark = "*" if row[0] in MAPS else " "
        print(f"{mark}{row[0]:13} " + " ".join(f"{v:7}" for v in row[1:]))
    return 0


def check_game(game: Path | None) -> str:
    if game is None or not game.exists():
        return "no game folder"
    return verify_pak(game)


def check(args: argparse.Namespace) -> int:
    game = Path(args.game) if args.game else None
    why = check_game(game)
    if why:
        print(f"skipped: {why}")
        return SKIPPED
    out = Path(args.out)
    plans = prepare(game, out)  # type: ignore[arg-type]
    answers = run_program(args.exe, out)
    platform = answers.pop("platform")[0]
    problems = []
    for name in MAPS:
        problems += compare(name, answers.get(name, []), platform)
    for line in problems:
        print(f"FAIL {line}")
    print(
        f"{len(MAPS)} maps, {sum(len(a) for a in answers.values())} answers, {len(problems)} blocks differ ({platform})"
    )
    del plans
    return 1 if problems else 0


def bless(args: argparse.Namespace) -> int:
    game = Path(args.game)
    why = check_game(game)
    if why:
        sys.exit(why)
    out = Path(args.out)
    store = Path(args.store)
    store.mkdir(parents=True, exist_ok=True)
    plans = prepare(game, out)
    answers = run_program(args.exe, out)
    platform = answers.pop("platform")[0]
    second = run_program(args.exe, out)
    second.pop("platform")
    if second != answers:
        sys.exit("not blessed: a second run gave other answers")
    failed = False
    for name, plan in plans.items():
        lines = answers[name]
        (store / f"{name}.answers.txt").write_text(
            "\n".join(f"{i} {a}" for i, a in enumerate(lines)) + "\n", newline="\n"
        )
        problems = properties(plan, lines)
        disagreements, compared, explained = oracle_problems(plan, lines)
        print(
            f"{name}: {len(lines)} answers, {len(problems)} property problems, {compared} sweeps against the clip, "
            f"{explained} explained by how the engine looks at brushes, {len(disagreements)} disagreements"
        )
        for line in problems[:20] + disagreements[:20]:
            print(f"  PROBLEM {line}")
        failed = failed or bool(problems or disagreements)
        text = "\n".join(sample(plan, lines))
        (store / f"{name}.sample.txt").write_text(text + "\n", newline="\n")
        print(text)
    if failed and not args.force:
        print("not blessed: a check found something (read it; --force writes the digests all the same)")
        return 1
    DIGESTS.mkdir(parents=True, exist_ok=True)
    for name in MAPS:
        write_digests(name, answers[name], platform, variants=args.variants)
    print(f"digests written; the answers are in {store}")
    return 0


def write_digests(name: str, lines: Sequence[str], platform: str, *, variants: bool) -> None:
    have = read_digests(name) if variants else {}
    new = digests(lines)
    out = {}
    for block, sha in enumerate(new):
        if variants:
            if have.get(str(block)) != sha:
                have[f"{block}@{platform}"] = sha
            else:
                have.pop(f"{block}@{platform}", None)
            out[str(block)] = have.get(str(block), sha)
            if f"{block}@{platform}" in have:
                out[f"{block}@{platform}"] = have[f"{block}@{platform}"]
        else:
            out[str(block)] = sha
    (DIGESTS / f"{name}.txt").write_text("".join(f"{k} {v}\n" for k, v in out.items()), newline="\n")


def main() -> int:
    p = argparse.ArgumentParser(description="The collision answers on the original game's maps.")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("survey")
    s.add_argument("--game", required=True)
    for name in ("check", "bless"):
        c = sub.add_parser(name)
        c.add_argument("--game")
        c.add_argument("--exe", required=True)
        c.add_argument("--out", required=True)
        if name == "bless":
            c.add_argument("--store", required=True)
            c.add_argument("--force", action="store_true")
            c.add_argument(
                "--variants", action="store_true", help="write only this platform's blocks where they differ"
            )
    a = p.parse_args()
    if a.cmd == "survey":
        return survey(Path(a.game))
    return check(a) if a.cmd == "check" else bless(a)


if __name__ == "__main__":
    sys.exit(main())
