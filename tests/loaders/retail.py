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
"""retail.py: the collision answers on the original game's maps (tests/README.md, "The collision answers on the
original game's maps"). The maps come from the game's Pak0.pak, which must be the one the retail scenes name (its
SHA-256 is checked); a fixed set of queries over each is run by kpcmodel or kphost, and the answer lines are compared
as digests of blocks of 64 lines with the ones committed (answers/retail/MAP.txt), so that no answer text of the
game's data is in the repository. Blessing a map's digests needs the properties every answer must have and the
agreement of the sweeps with the independent clip (formats/cmoracle.py); every answer and a sample a person reads are
written to the --out folder.

  retail.py survey --game DIR                                 the maps of the pak and what each has
  retail.py check --game DIR --exe PROGRAM --out DIR          run and compare (exit 77: no game folder or another pak)
      --twins   the maps are their QBSP twins (written to --out, never to the game folder): the same answers
      --time N  also time kpcmodel's own query loop N times (--repeat)
  retail.py bless --game DIR --exe PROGRAM --out DIR [--variants]    check the answers and write the digests"""

import argparse
import hashlib
import math
import re
import statistics
import struct
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path
from typing import Any

TESTS = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(TESTS), str(TESTS / "replay")]

from loaders.formats import bsp, cmoracle, common, pak  # noqa: E402
from loaders.formats import cmquery as q  # noqa: E402
from loaders.run import parse_answers, parse_results  # noqa: E402

SKIPPED = 77
MAPS = ("kpdm1", "sr1", "sy1", "ty1")
PAK_SHA = "3624ded71d7acf9a6b7670c38e4898d05700b03046d0ea20cc94bc860a49ac43"  # the retail scenes' data line names it
BLOCK = 64  # answer lines to a digest
DIGESTS = Path(__file__).resolve().parent / "answers" / "retail"

SOLID, WATER_BITS, LADDER = 1, 0x38, 0x20000000
LOOP_SECONDS = 2.0  # --time repeats the queries until a loop takes at least this long
REPEAT_OPTION = "--repeat"  # kpcmodel's option: each map's queries N times more, timed, not answered
PLAYER_SOLID = 0x2010003
MASKS = (3, PLAYER_SOLID, 0x6000003, WATER_BITS)  # solid, player solid, shot, water
POINT_BOX = ((0, 0, 0), (0, 0, 0))
STANDING = ((-16, -16, -24), (16, 16, 32))
BOXES = (POINT_BOX, STANDING, ((-16, -16, -24), (16, 16, 4)), ((-2, -2, -2), (2, 2, 2)))  # crouching, a projectile
SWEEPS, POSITION_TESTS, POINTS = 2000, 500, 500
SLOPES, WATERS, LADDERS = 150, 60, 40  # at most this many slanted brush sides, water brushes and ladders aimed at
EIGHTH = 0.125  # a point this far either side of a face
MIN_BACK = 0.5  # a hit nearer than this to its start has no room for the point 1/8 back
ORACLE_TOLERANCE = 1e-3
FACE = 1.0 / 1024  # how far a sweep along a face may be outside it and still be in the brush for the engine
SPAWN = ((0.0, 0.0, 0.0), (0.0, 0.0, 0.0))

Vec3 = tuple[float, float, float]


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

    def some(self, items: list[Any], n: int) -> list[Any]:
        """n of the items (all of them when there are no more), in their order"""
        order = list(range(len(items)))
        for k in range(min(n, len(items))):
            j = k + self.below(len(items) - k)
            order[k], order[j] = order[j], order[k]
        return [items[i] for i in sorted(order[:n])]


# ---- the game's pak ----


def read_pak(game: Path | None) -> tuple[bytes, str]:
    """the game folder's Pak0.pak (any case), and why it cannot be used ("" when it can)"""
    main = game / "main" if game else None
    if main is None or not main.is_dir():
        return b"", "no game folder (KP_GAME_DIR)"
    paks = [p for p in main.iterdir() if p.name.lower() == "pak0.pak"]
    if not paks:
        return b"", f"no pak0.pak in {main}"
    data = paks[0].read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    return data, "" if digest == PAK_SHA else f"{paks[0]} is not the retail pak (sha256 {digest})"


def pak_files(data: bytes) -> dict[str, bytes]:
    """the files of a pak by name"""
    dirofs, dirlen = struct.unpack_from("<2i", data, 4)
    out = {}
    for i in range(dirlen // pak.ENTRY_SIZE):
        e = pak.dpackfile_t.parse(data[dirofs + i * pak.ENTRY_SIZE : dirofs + (i + 1) * pak.ENTRY_SIZE])
        out[e.name.split(b"\0")[0].decode("latin-1")] = data[e.filepos : e.filepos + e.filelen]
    return out


# ---- the queries ----


def grid(rng: Rng, lo: float, hi: float) -> float:
    """a multiple of 1/8 from lo to hi"""
    return (int(lo * 8) + rng.below(int((hi - lo) * 8) + 1)) / 8


def exact(*v: float) -> Vec3:
    """a point of a query: each component rounded to a float"""
    return q.f32(v[0]), q.f32(v[1]), q.f32(v[2])


def along(p: Sequence[float], d: Sequence[float], k: float) -> Vec3:
    return exact(*(p[i] + d[i] * k for i in range(3)))


def entities(text: str) -> list[dict[str, str]]:
    """the entities of an entity string as key/value dictionaries"""
    return [dict(re.findall(r'"([^"]*)" "([^"]*)"', block)) for block in re.findall(r"\{([^}]*)\}", text)]


def numbers(ent: dict[str, str], key: str, fallback: str) -> list[float]:
    return [float(v) for v in ent.get(key, fallback).split()[:3]]


def move_dir(yaw: float) -> Vec3:
    """the direction a door or button moves (the angle key: -1 up, -2 down, else a yaw), with what rounding leaves of
    a zero along an axis made 0"""
    if yaw == -1:
        return 0.0, 0.0, 1.0
    if yaw == -2:  # noqa: PLR2004
        return 0.0, 0.0, -1.0
    return round(math.cos(math.radians(yaw)), 9) + 0.0, round(math.sin(math.radians(yaw)), 9) + 0.0, 0.0


def placements(ent: dict[str, str], m: bsp.Model) -> list[tuple[Vec3, Vec3]]:
    """where the game puts an entity's model, as (origin, angles): where it spawns (unturned, at its origin key); a
    door, button or platform also where it has moved to; a rotating door also at its open angle and half way there; a
    rotating model also turned about its axis and about all three"""
    origin = exact(*numbers(ent, "origin", "0 0 0"))
    flat = (0.0, 0.0, 0.0)
    out = [(origin, flat)]
    cls = ent.get("classname", "")
    flags = int(ent.get("spawnflags", "0") or 0)
    size = [m.maxs[i] - m.mins[i] for i in range(3)]
    if cls in ("func_door", "func_button"):
        d = move_dir(float(ent.get("angle", "0")))
        lip = float(ent.get("lip", "4" if cls == "func_button" else "8"))
        out.append((along(origin, d, sum(abs(d[i]) * size[i] for i in range(3)) - lip), flat))
    elif cls == "func_plat":
        out.append((along(origin, (0, 0, -1), float(ent.get("height", "0")) or size[2] - 8), flat))
    elif cls == "func_door_rotating":
        axis = 2 if flags & 64 else 0 if flags & 128 else 1
        distance = float(ent.get("distance", "90")) * (-1 if flags & 2 else 1)
        for part in (distance, distance / 2):
            angles = [0.0, 0.0, 0.0]
            angles[axis] = q.f32(part)
            out.append((origin, (angles[0], angles[1], angles[2])))
    elif cls in ("func_rotating", "func_train_rotating"):
        axis = 2 if flags & 4 else 0 if flags & 8 else 1
        angles = [0.0, 0.0, 0.0]
        angles[axis] = 30.0
        out += [(origin, (angles[0], angles[1], angles[2])), (origin, (20.0, 30.0, 40.0))]
    return out


def brush_bounds(brush: cmoracle.Brush) -> tuple[list[float], list[float]] | None:
    """the bounds of a brush from its six axial sides (None when it lacks one)"""
    hi = {i: d for n, d in brush.planes for i in range(3) if n[i] == 1.0}
    lo = {i: -d for n, d in brush.planes for i in range(3) if n[i] == -1.0}
    if len(lo) < 3 or len(hi) < 3:  # noqa: PLR2004
        return None
    return [lo[i] for i in range(3)], [hi[i] for i in range(3)]


def face_point(brush: cmoracle.Brush, n: Sequence[float], d: float) -> Vec3 | None:
    """a point on the face of the brush on the plane: the centre of its bounds put on the plane, when that is on the
    face (None when it is not)"""
    bounds = brush_bounds(brush)
    if bounds is None:
        return None
    c = [(bounds[0][i] + bounds[1][i]) / 2 for i in range(3)]
    off = sum(c[i] * n[i] for i in range(3)) - d
    p = exact(*(c[i] - off * n[i] for i in range(3)))
    if all(sum(p[i] * m[i] for i in range(3)) - e <= 1e-3 for m, e in brush.planes):  # noqa: PLR2004
        return p
    return None


class Plan:
    """the queries of one map: their lines, and what each is (for the checks)"""

    def __init__(self, name: str, b: bsp.Bsp, index: int) -> None:
        self.name = name
        self.b = b
        self.checksums: tuple[str, str] | None = None  # with a twin loaded: its checksum answer, the original's
        self.lines: list[str] = ["load . cl=0 flush=1"]
        self.meta: list[dict[str, Any]] = [{"kind": "load"}]
        self.world = cmoracle.brushes(b)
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
        self.slopes(rng)
        self.waters(rng)
        self.ladders(rng)
        self.models(rng)
        self.visibility()
        self.areas()

    def add(self, line: str, **meta: object) -> None:
        self.lines.append(line)
        self.meta.append(meta)

    def sweep(self, start: Vec3, end: Vec3, box: tuple[Any, Any], mask: int, *, open_start: bool = False) -> None:
        """a sweep through the world"""
        self.add(
            q.trace(start, end, *box, head="world", mask=mask),
            kind="sweep",
            start=start,
            end=end,
            box=box,
            mask=mask,
            open=open_start,
            model=0,
            place=SPAWN,
        )

    def random_point(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> Vec3:
        """three times in four a point in the bounds of a leaf that has a cluster and no contents (so most points are
        in the open, where a sweep has something to do), else one in the world's bounds"""
        self.open_start = bool(self.open_leaves and rng.below(4))
        if self.open_start:
            leaf = self.b.leafs[self.open_leaves[rng.below(len(self.open_leaves))]]
            return (
                grid(rng, leaf.mins[0], leaf.maxs[0]),
                grid(rng, leaf.mins[1], leaf.maxs[1]),
                grid(rng, leaf.mins[2], leaf.maxs[2]),
            )
        return grid(rng, lo[0], hi[0]), grid(rng, lo[1], hi[1]), grid(rng, lo[2], hi[2])

    def sweeps(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(SWEEPS):
            start = self.random_point(rng, lo, hi)
            end = (
                start[0] + (rng.below(8193) - 4096) / 8,
                start[1] + (rng.below(8193) - 4096) / 8,
                start[2] + (rng.below(8193) - 4096) / 8,
            )
            if end == start:
                end = (start[0] + 8, start[1], start[2])
            box = BOXES[rng.below(len(BOXES))]
            self.sweep(start, end, box, MASKS[rng.below(len(MASKS))], open_start=self.open_start)

    def positions(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(POSITION_TESTS):
            at = self.random_point(rng, lo, hi)
            box = BOXES[rng.below(len(BOXES))]
            mask = MASKS[rng.below(len(MASKS))]
            self.add(q.trace(at, at, *box, head="world", mask=mask), kind="position", start=at, box=box, mask=mask)

    def points(self, rng: Rng, lo: Sequence[float], hi: Sequence[float]) -> None:
        for _ in range(POINTS):
            self.add(q.point(self.random_point(rng, lo, hi)), kind="point")

    def faces(self, p: Vec3, n: Sequence[float]) -> None:
        """the contents 1/8 either side of a face"""
        self.add(q.point(along(p, n, EIGHTH)), kind="point")
        self.add(q.point(along(p, n, -EIGHTH)), kind="point")

    def slopes(self, rng: Rng) -> None:
        """slanted sides of solid brushes: a point and a box swept into each along its normal, a standing box dropped
        onto it from above when it faces up, and the contents either side"""
        sides = [(b, n, d) for b in self.world if b.contents & SOLID for n, d in b.planes if max(map(abs, n)) < 1]
        for brush, n, d in rng.some(sides, SLOPES):
            p = face_point(brush, n, d)
            if p is None:
                continue
            self.sweep(along(p, n, 16), along(p, n, -16), POINT_BOX, PLAYER_SOLID)
            self.sweep(along(p, n, 48), along(p, n, -8), BOXES[1 + rng.below(3)], PLAYER_SOLID)
            if n[2] > 0:
                self.sweep(along(p, (0, 0, 1), 64), along(p, (0, 0, 1), -16), STANDING, PLAYER_SOLID)
            self.faces(p, n)

    def waters(self, rng: Rng) -> None:
        """water brushes: a point and a standing box from above into the top face under the water mask, a point
        through it to what is below under the player's, and the contents either side of the top"""
        tops = []
        for brush in self.world:
            bounds = brush_bounds(brush) if brush.contents & WATER_BITS else None
            if bounds:
                tops.append(exact((bounds[0][0] + bounds[1][0]) / 2, (bounds[0][1] + bounds[1][1]) / 2, bounds[1][2]))
        up = (0.0, 0.0, 1.0)
        for t in rng.some(tops, WATERS):
            self.sweep(along(t, up, 32), along(t, up, -32), POINT_BOX, WATER_BITS)
            self.sweep(along(t, up, 64), along(t, up, -32), STANDING, WATER_BITS)
            self.sweep(along(t, up, 32), along(t, up, -256), POINT_BOX, PLAYER_SOLID)
            self.faces(t, up)

    def ladders(self, rng: Rng) -> None:
        """ladders: a standing box walked into each broad side, and the contents either side of it"""
        sides = []
        for brush in self.world:
            bounds = brush_bounds(brush) if brush.contents & LADDER else None
            if bounds:
                lo, hi = bounds
                thin = 0 if hi[0] - lo[0] < hi[1] - lo[1] else 1
                c = [(lo[i] + hi[i]) / 2 for i in range(3)]
                for sign, edge in ((1.0, hi[thin]), (-1.0, lo[thin])):
                    p = list(c)
                    p[thin] = edge
                    d = [0.0, 0.0, 0.0]
                    d[thin] = sign
                    sides.append((exact(*p), (d[0], d[1], d[2])))
        for p, d in rng.some(sides, LADDERS):
            self.sweep(along(p, d, 48), along(p, d, -4), STANDING, PLAYER_SOLID)
            self.faces(p, d)

    def models(self, rng: Rng) -> None:
        """each inline model where the game puts it (placements): four sweeps through its centre, two near it and
        three points (its centre, two near it)"""
        ents: dict[int, dict[str, str]] = {}
        for ent in entities(self.b.entities.split(b"\0")[0].decode("latin-1")):
            model = ent.get("model", "")
            if re.fullmatch(r"\*\d+", model):
                ents.setdefault(int(model[1:]), ent)
        for number in range(1, len(self.b.models)):
            m = self.b.models[number]
            for origin, angles in placements(ents.get(number, {}), m):
                self.model_queries(rng, number, origin, angles)

    def model_queries(self, rng: Rng, number: int, origin: Vec3, angles: Vec3) -> None:
        m = self.b.models[number]
        local = [(m.mins[i] + m.maxs[i]) / 2 for i in range(3)]
        reach = int(max(m.maxs[i] - m.mins[i] for i in range(3)) / 2 + 64)
        forward, right, up = cmoracle.axes(angles)
        centre = tuple(origin[i] + forward[i] * local[0] - right[i] * local[1] + up[i] * local[2] for i in range(3))

        def near() -> Vec3:
            return exact(*(centre[i] + (rng.below(reach * 16 + 1) - reach * 8) / 8 for i in range(3)))

        ang = angles if any(angles) else None
        place = (origin, angles)
        for k in range(6):
            start = near()
            end = exact(*(2 * centre[i] - start[i] for i in range(3))) if k < 4 else near()  # noqa: PLR2004
            box = BOXES[rng.below(len(BOXES))]
            self.add(
                q.trace(start, end, *box, head=f"model:{number}", mask=-1, org=origin, ang=ang),
                kind="model sweep",
                start=start,
                end=end,
                box=box,
                mask=-1,
                model=number,
                place=place,
                open=False,
            )
        for p in (exact(*centre), near(), near()):
            self.add(
                f"tpoint {q.vec(*p)} head=model:{number} org={q.vec(*origin)} ang={q.vec(*angles)}",
                kind="model point",
            )

    def visibility(self) -> None:
        for cluster in range(self.b.numclusters()):
            self.add(f"pvs {cluster}", kind="pvs")
            self.add(f"phs {cluster}", kind="phs")
            self.add(f"selfvis {cluster}", kind="selfvis", cluster=cluster)

    def areas(self) -> None:
        """the areas' connections and bit rows with the portals closed, each opened alone, all open, all open but
        each in turn, and closed again: from one state to the next the portals that differ are opened or closed"""
        count = len(self.b.areas)
        portals = sorted({p.portalnum for p in self.b.areaportals})
        states: list[set[int]] = [set(), *({n} for n in portals), set(portals)]
        states += [set(portals) - {n} for n in portals] + [set()]
        now: set[int] = set()
        for state, opened in enumerate(states):
            for number in sorted(now ^ opened):
                self.add(f"portal {number} {int(number in opened)}", kind="portal")
            now = opened
            for a in range(count):
                self.add(f"areabits {a}", kind="areabits", state=state, area=a, count=count)
                for b in range(count):
                    self.add(f"conn {a} {b}", kind="conn", state=state, a=a, b=b)


# ---- running ----


def prepare(files: dict[str, bytes], out: Path, *, twins: bool = False) -> dict[str, Plan]:
    """the maps and the queries in OUT/game/main/maps, and the manifest the program reads; with twins, the maps are
    written as their QBSP twins (the queries are the original maps')"""
    maps = out / "game" / "main" / "maps"
    maps.mkdir(parents=True, exist_ok=True)
    plans = {}
    manifest = ["loadercases 1"]
    for index, name in enumerate(MAPS):
        data = files[f"maps/{name}.bsp"]
        twin = bsp.twin(data) if twins else data
        (maps / f"{name}.bsp").write_bytes(twin)
        plan = Plan(name, bsp.parse(data), index)
        if twins:
            plan.checksums = (f"checksum={common.block_checksum(twin)}", f"checksum={common.block_checksum(data)}")
        (maps / f"{name}.queries").write_text("\n".join(plan.lines) + "\n", newline="\n")
        manifest.append(f"case retail.{name} side=engine loader=ctrace file=maps/{name}.bsp group=retail")
        plans[name] = plan
    (out / "cases.txt").write_text("\n".join(manifest) + "\n", newline="\n")
    return plans


def run_program(exe: str, out: Path, timeout: float, extra: Sequence[str] = ()) -> tuple[dict[str, list[str]], str]:
    """the answers by map (the answer text of each query, in order), and the platform the program was built for; extra:
    more options for the program"""
    results = out / "results.txt"
    results.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(prefix="kpr") as home:  # the engine refuses a long home folder
        command = [str(Path(exe).resolve()), "--home", home, "--loader-cases", str(out / "cases.txt")]
        command += ["--loader-out", str(results), "--loader-group", "retail", *extra]
        try:
            run = subprocess.run(  # noqa: S603
                command, capture_output=True, text=True, check=False, cwd=out / "game", timeout=timeout
            )
        except subprocess.TimeoutExpired:
            sys.exit(f"{exe} did not finish in {timeout:g} s")
    text = results.read_text() if results.exists() else ""
    verdicts = parse_results(text)
    if any(verdicts.get(f"retail.{n}", {}).get("verdict") != "ok" for n in MAPS):
        sys.exit(f"{exe}: exit {run.returncode}, results {verdicts}: {run.stderr[-300:]}")
    answers = {n.removeprefix("retail."): [a[i] for i in sorted(a)] for n, a in parse_answers(text).items()}
    return answers, verdicts[f"retail.{MAPS[0]}"].get("platform", "")


def digests(lines: Sequence[str]) -> list[str]:
    return [
        hashlib.sha256("\n".join(lines[i : i + BLOCK]).encode()).hexdigest()[:16] for i in range(0, len(lines), BLOCK)
    ]


def read_digests(name: str) -> dict[str, str]:
    """the committed digests of a map: BLOCK or BLOCK@PLATFORM to the digest"""
    path = DIGESTS / f"{name}.txt"
    return dict(line.split(" ") for line in path.read_text().splitlines()) if path.exists() else {}


def compare(plan: Plan, answers: Sequence[str], platform: str) -> list[str]:
    """the blocks of a map's answers that are not the committed digests (this platform's own where it has them)"""
    have = read_digests(plan.name)
    new = digests(answers)
    problems = []
    for block, sha in enumerate(new):
        want = have.get(f"{block}@{platform}", have.get(str(block)))
        if want != sha:
            first = block * BLOCK
            problems.append(
                f"{plan.name}: block {block} (answers {first} to {first + BLOCK - 1}, from: {plan.lines[first]}) is "
                f"{sha}, expected {want}"
            )
    stale = sorted({int(k.split("@")[0]) for k in have} - set(range(len(new))))
    return problems + [f"{plan.name}: block {b} is pinned and the answers have no such block" for b in stale]


def write_answers(out: Path, plan: Plan, answers: Sequence[str]) -> None:
    """every query and its answer, for a person (OUT/MAP.answers.txt, outside the repository)"""
    text = "".join(
        f"{i} {line}\n  {answer}\n" for i, (line, answer) in enumerate(zip(plan.lines, answers, strict=True))
    )
    (out / f"{plan.name}.answers.txt").write_text(text, newline="\n")


# ---- the properties of an answer, the independent opinion, the sample ----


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
    """the checks an answer must pass on its own (sweep_properties), a cluster sees itself, and the areas'
    connections (area_properties)"""
    plane_bits = {tuple(struct.pack("<f", v) for v in (*p.normal, p.dist)) for p in plan.b.planes}
    problems: list[str] = []
    connected: dict[tuple[int, int, int], int] = {}
    for i, (meta, answer) in enumerate(zip(plan.meta, answers, strict=True)):
        fields = q.parse_answer(answer)[1]
        if meta["kind"] in ("sweep", "model sweep"):
            problems += [f"{i}: {p}" for p in sweep_properties(meta, fields, plane_bits, plan.world)]
        elif meta["kind"] == "selfvis" and (fields["pvs"] != "1" or fields["phs"] != "1"):
            problems.append(f"{i}: cluster {meta['cluster']} does not see itself ({answer})")
        elif meta["kind"] == "conn":
            connected[(meta["state"], meta["a"], meta["b"])] = int(fields["c"])
    return problems + area_properties(plan, answers, connected)


def area_properties(plan: Plan, answers: Sequence[str], connected: dict[tuple[int, int, int], int]) -> list[str]:
    """the connection of areas is the same each way, is what each area's bit row says, and is with the portals closed
    again what it was before any opened"""
    problems = []
    for (state, a, b), value in connected.items():
        if connected.get((state, b, a), value) != value:
            problems.append(f"connection {a} {b} is not {b} {a} (portal state {state})")
        if a == b and not value:
            problems.append(f"area {a} is not connected to itself (portal state {state})")
    last = max((s for s, _a, _b in connected), default=0)
    if {k[1:]: v for k, v in connected.items() if k[0] == last} != {k[1:]: v for k, v in connected.items() if not k[0]}:
        problems.append("the connections with every portal closed again are not those before any opened")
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
    meta: dict[str, Any], f: dict[str, str], plane_bits: set[tuple[bytes, ...]], world: Sequence[cmoracle.Brush]
) -> list[str]:
    """the end point is the start plus the fraction of the way (the end itself at fraction 1 in the world); the plane
    of a hit is one of the map's (unless the model is turned) and its contents are in the mask; the point 1/8 back from
    the hit of a point sweep from the open is in no brush of the mask, and the start of one that starts solid is in
    one"""
    problems = []
    start, end, mask = meta["start"], meta["end"], meta["mask"]
    fraction = bits_float(f["fr"])
    endpos = vec_floats(f["end"])
    if fraction == 1.0 and meta["kind"] == "sweep":
        wanted = tuple(q.f32(v) for v in end)
    else:  # each step rounded to a float; a model's sweep works it out even at fraction 1
        wanted = tuple(q.f32(start[k] + q.f32(fraction * q.f32(end[k] - start[k]))) for k in range(3))
    if tuple(q.f32(v) for v in endpos) != wanted:
        problems.append(f"the end point is not start + fraction * (end - start): {endpos} against {wanted}")
    point = meta["box"] == POINT_BOX
    turned = any(meta["place"][1])
    if fraction < 1.0 and f["ss"] != "1":
        plane = tuple(struct.pack("<f", v) for v in (*vec_floats(f["pn"]), bits_float(f["pd"])))
        if not turned and plane not in plane_bits:
            problems.append("the plane of the hit is not one of the map's")
        if not int(f["ct"], 16) & mask:
            problems.append(f"the hit's contents {f['ct']} are not in the mask {mask:x}")
        length = math.dist(start, end)
        if meta["open"] and point and fraction * length > MIN_BACK:
            back = tuple(endpos[k] - (end[k] - start[k]) / length / 8 for k in range(3))
            if inside_brush(world, back, mask):
                problems.append("the point 1/8 back from the hit is inside a brush of the mask")
    if meta["open"] and point and f["ss"] == "1" and not inside_brush(world, start, mask):
        problems.append("a point sweep that starts solid starts in no brush of the mask")
    return problems


def oracle_problems(plan: Plan, answers: Sequence[str]) -> tuple[list[str], int, int]:
    """the sweeps (the world's and the models', in their own frames) against the independent clip: the
    disagreements the engine's own way of looking at brushes does not explain, the number compared, and the number it
    explains. It explains an answer that misses a brush which a leaf listing it does not show to the mask (a brush the
    compiler listed in leaves of other contents), a start the clip calls inside a brush only because it is on the
    brush's face or because that brush is hidden so, a sweep that only grazes a brush within the 1/32 the engine
    stops short by, and a sweep along a face that the brush with its planes 1/1024 further out gives. The contents and
    the normal of a hit whose fraction and start agree are not explained"""
    by_model = {0: plan.world}
    problems = []
    explained = done = 0
    for i, (meta, answer) in enumerate(zip(plan.meta, answers, strict=True)):
        if meta["kind"] not in ("sweep", "model sweep"):
            continue
        done += 1
        number = meta["model"]
        brushes = by_model.setdefault(number, cmoracle.brushes(plan.b, number))
        start, end = (cmoracle.to_model(p, *meta["place"]) for p in (meta["start"], meta["end"]))
        f = q.parse_answer(answer)[1]
        mask = meta["mask"]
        r = cmoracle.trace(brushes, start, end, meta["box"], mask)
        wrong = disagreement(f, r, meta["place"][1])
        if not wrong:
            continue
        fraction = bits_float(f["fr"])
        missed = fraction > r.fraction + ORACLE_TOLERANCE and (
            any(cmoracle.hidden(b, mask) for b in r.hit_brushes) or (r.fraction <= ORACLE_TOLERANCE and f["ss"] == "1")
        )
        started = (
            f["ss"] == "0" and r.startsolid and (r.touching or all(cmoracle.hidden(b, mask) for b in r.inside_brushes))
        )
        grazed = (
            not started
            and fraction + ORACLE_TOLERANCE
            >= cmoracle.trace(brushes, start, end, meta["box"], mask, epsilon=0.0).fraction
        )  # the sweep reaches no brush the 1/32 adds
        face = cmoracle.trace(brushes, start, end, meta["box"], mask, grow=FACE)
        # a sweep along a face, which the engine's rounding puts inside the brush
        along = not disagreement(f, face, meta["place"][1])
        # where the fraction and the start agree, a hit's contents or normal is never explained
        moved = abs(fraction - r.fraction) > ORACLE_TOLERANCE or (f["ss"] == "1") != r.startsolid
        if along or (moved and (missed or started or grazed) and fraction + ORACLE_TOLERANCE >= r.fraction):
            explained += 1
        else:
            problems.append(f"{i}: {plan.lines[i]}: {wrong}")
    return problems, done, explained


def disagreement(f: dict[str, str], r: cmoracle.Result, angles: Sequence[float]) -> str:
    """how the engine's answer differs from the clip's (empty: it does not); the normal of a hit is compared in the
    world, the clip's turned back by the model's angles"""
    fraction = bits_float(f["fr"])
    wrong = []
    if abs(fraction - r.fraction) > ORACLE_TOLERANCE:
        wrong.append(f"fraction {fraction:.6f} against {r.fraction:.6f}")
    if (f["ss"] == "1") != r.startsolid:
        wrong.append(f"start solid {f['ss']} against {int(r.startsolid)}")
    if f["ss"] == "0" and fraction < 1 and r.fraction < 1 and not wrong and int(f["ct"], 16) not in r.tied:
        wrong.append(f"contents {f['ct']} against {[hex(c) for c in r.tied]}")
    if f["ss"] == "0" and fraction < 1 and r.fraction < 1 and not wrong:
        normal = vec_floats(f["pn"])
        world = [cmoracle.to_world(n, angles) for n in r.normals]
        if not any(max(abs(normal[i] - w[i]) for i in range(3)) <= ORACLE_TOLERANCE for w in world):
            wrong.append(f"normal {normal} against {world}")
    return "; ".join(wrong)


FLOOR, WALL = 0.7, 0.1  # the z of a normal that makes a hit a floor (or a ceiling, below minus) and a wall (within)


def category(meta: dict[str, Any], f: dict[str, str]) -> str:
    """what a sweep's answer is, for the sample and the counts"""
    fraction = bits_float(f["fr"])
    normal = vec_floats(f["pn"])
    contents = int(f["ct"], 16)
    if f["ss"] == "1":
        return "start solid"
    if meta["kind"] == "model sweep" and fraction < 1:
        return "a turned model" if any(meta["place"][1]) else "a model"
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
    """how many sweeps gave each kind of answer, and one of each for a person to read"""
    chosen: dict[str, str] = {}
    counts: dict[str, int] = {}
    for meta, answer in zip(plan.meta, answers, strict=True):
        if meta["kind"] in ("sweep", "model sweep"):
            f = q.parse_answer(answer)[1]
            kind = category(meta, f)
            counts[kind] = counts.get(kind, 0) + 1
            chosen.setdefault(kind, describe(meta, f))
    return [f"{k} ({counts[k]}): {v}" for k, v in chosen.items()]


def describe(meta: dict[str, Any], f: dict[str, str]) -> str:
    where = vec_floats(f["end"])
    normal = vec_floats(f["pn"])
    return (
        f"{meta['start']} to {meta['end']} box {meta['box']} -> fraction {bits_float(f['fr']):.5f} at "
        f"({where[0]:.3f} {where[1]:.3f} {where[2]:.3f}), normal ({normal[0]:.3f} {normal[1]:.3f} {normal[2]:.3f}), "
        f"surface {f['sn']!r} flags {f['sf']} contents {f['ct']} start solid {f['ss']}"
    )


# ---- commands ----


def survey(game: Path) -> int:
    data, why = read_pak(game)
    if not data:
        sys.exit(why)
    print(f"{'map':14} brushes portals water ladders models slanted areas clusters")
    for name, map_data in sorted(pak_files(data).items()):
        if not (name.startswith("maps/") and name.endswith(".bsp")):
            continue
        b = bsp.parse(map_data)
        row = (
            len(b.brushes),
            len(b.areaportals),
            sum(1 for x in b.brushes if x.contents & WATER_BITS),
            sum(1 for x in b.brushes if x.contents & LADDER),
            len(b.models) - 1,
            sum(1 for s in b.brushsides if b.planes[s.planenum].type >= 3),  # noqa: PLR2004 (not an axial plane)
            len(b.areas),
            b.numclusters(),
        )
        mark = "*" if name[5:-4] in MAPS else " "
        print(f"{mark}{name[5:-4]:13} " + " ".join(f"{v:7}" for v in row))
    return 0


def run(args: argparse.Namespace) -> tuple[dict[str, Plan], dict[str, list[str]], str] | None:
    """the queries made and run: the plans, the answers by map and the platform (None: no usable game folder)"""
    data, why = read_pak(Path(args.game) if args.game else None)
    if why:
        print(f"skipped: {why}")
        return None
    out = Path(args.out)
    plans = prepare(pak_files(data), out, twins=args.twins)
    answers, platform = run_program(args.exe, out, args.timeout)
    for name, plan in plans.items():
        if plan.checksums:  # a twin is another file: its load answers carry the original map's checksum
            answers[name] = [a.replace(*plan.checksums) for a in answers[name]]
        write_answers(out, plan, answers[name])
    return plans, answers, platform


def check(args: argparse.Namespace) -> int:
    ran = run(args)
    if ran is None:
        return SKIPPED
    plans, answers, platform = ran
    problems = [p for name, plan in plans.items() for p in compare(plan, answers[name], platform)]
    for line in problems:
        print(f"FAIL {line}")
    total = sum(len(a) for a in answers.values())
    print(
        f"{len(MAPS)} maps{' (QBSP twins)' if args.twins else ''}, {total} answers, {len(problems)} blocks differ "
        f"({platform}); the answers are in {args.out}"
    )
    if problems or not args.time:
        return 1 if problems else 0
    return time_loops(args, Path(args.out))


def loops(out: Path) -> dict[str, float]:
    """the seconds one run of each map's queries took, by map, from the program's last results (its result lines'
    repeat=N seconds=S: S is the time of the N runs)"""
    results = parse_results((out / "results.txt").read_text())
    return {n: float(f["seconds"]) / int(f["repeat"]) for n, f in results.items() if "seconds" in f}


def time_loops(args: argparse.Namespace, out: Path) -> int:
    """the program's own query loop, timed by the program (not this script, the maps' parsing or the text): one run
    with the repeat 1 to find how many repeats make the shortest loop last LOOP_SECONDS, then args.time runs with it;
    prints the time of one run of each map's queries, for each run and the median of them, in milliseconds (so that
    two programs that chose other repeats can be compared)"""
    run_program(args.exe, out, args.timeout, (REPEAT_OPTION, "1"))
    first = loops(out)
    if sorted(first) != sorted(f"retail.{n}" for n in MAPS):
        print(f"FAIL {args.exe} gives no repeat= seconds= for each map (kpcmodel's {REPEAT_OPTION})")
        return 1
    repeat = max(1, math.ceil(LOOP_SECONDS / max(min(first.values()), 1e-6)))
    runs = []
    for i in range(args.time):
        run_program(args.exe, out, args.timeout, (REPEAT_OPTION, str(repeat)))
        runs.append(loops(out))
        print(f"run {i + 1}: " + " ".join(f"{m.removeprefix('retail.')} {t * 1e3:.4g} ms" for m, t in runs[-1].items()))
    for m in runs[0]:
        median = statistics.median(r[m] for r in runs)
        print(f"median {m.removeprefix('retail.')}: {median * 1e3:.4g} ms ({repeat} repeats)")
    total = statistics.median(sum(r.values()) for r in runs)
    print(f"median of all: {total * 1e3:.4g} ms for one run of every map ({repeat} repeats)")
    return 0


def bless(args: argparse.Namespace) -> int:
    ran = run(args)
    if ran is None:
        return 1
    plans, answers, platform = ran
    if run_program(args.exe, Path(args.out), args.timeout)[0] != answers:
        print("not blessed: a second run gave other answers")
        return 1
    failed = False
    for name, plan in plans.items():
        problems = properties(plan, answers[name])
        disagreements, compared, explained = oracle_problems(plan, answers[name])
        print(
            f"{name}: {len(answers[name])} answers, {len(problems)} property problems, {compared} sweeps against the "
            f"clip, {explained} explained by how the engine looks at brushes, {len(disagreements)} disagreements"
        )
        for line in problems[:20] + disagreements[:20]:
            print(f"  PROBLEM {line}")
        failed = failed or bool(problems or disagreements)
        text = "\n".join(sample(plan, answers[name]))
        (Path(args.out) / f"{name}.sample.txt").write_text(text + "\n", newline="\n")
        print(text)
    if failed:
        print("not blessed: a check found something")
        return 1
    DIGESTS.mkdir(parents=True, exist_ok=True)
    for name in MAPS:
        write_digests(name, answers[name], platform, variants=args.variants)
    print(f"digests written ({platform}{', its own blocks' if args.variants else ''}); the answers are in {args.out}")
    return 0


def write_digests(name: str, lines: Sequence[str], platform: str, *, variants: bool) -> None:
    """a map's digests: all of them from this run, or with variants this platform's own blocks where they are not
    the common ones (the common ones and the other platforms' kept)"""
    pinned = read_digests(name) if variants else {}
    for block, sha in enumerate(digests(lines)):
        if not variants:
            pinned[str(block)] = sha
        elif pinned.get(str(block)) != sha:
            pinned[f"{block}@{platform}"] = sha
        else:
            pinned.pop(f"{block}@{platform}", None)
    order = sorted(pinned, key=lambda k: (int(k.split("@")[0]), k))  # the common line first
    (DIGESTS / f"{name}.txt").write_text("".join(f"{k} {pinned[k]}\n" for k in order), newline="\n")


def main() -> int:
    p = argparse.ArgumentParser(description="The collision answers on the original game's maps.")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("survey")
    s.add_argument("--game", required=True)
    for name in ("check", "bless"):
        c = sub.add_parser(name)
        c.add_argument("--game", help="the game folder (empty or missing: the check is skipped)")
        c.add_argument("--exe", required=True)
        c.add_argument("--out", required=True, help="the folder for the maps, the queries and the answers")
        c.add_argument("--timeout", type=float, default=300, help="seconds the program may take on the four maps")
        c.set_defaults(twins=False, time=0)
        if name == "check":
            c.add_argument("--twins", action="store_true", help="run on the maps' QBSP twins (written to --out)")
            c.add_argument("--time", type=int, metavar="N", help="time kpcmodel's query loop N times (--repeat)")
        if name == "bless":
            c.add_argument(
                "--variants", action="store_true", help="write only this platform's blocks where they differ"
            )
    a = p.parse_args()
    if a.cmd == "survey":
        return survey(Path(a.game))
    return check(a) if a.cmd == "check" else bless(a)


if __name__ == "__main__":
    sys.exit(main())
