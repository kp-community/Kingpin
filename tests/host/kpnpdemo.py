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
"""kpnpdemo.py: KPNP demos recorded and played by the engine (tests/README.md, "host.kpnp_demo").

  kpnpdemo.py --kphost EXE --kingpin EXE --renderer LIB --game-library LIB --game DIR --out DIR

The scenes kpnp_entities, kpnp_effects, kpnp_hud, kpnp_hud_text (a game's HUD elements, recorded as the events they
arrive in), kpnp_level_change, kpnp_crowd, kpnp_wide_walk (a wide level past 4,096 units), kpnp_wide_tent (GAMEDATA),
kpnp_tables_demo (wide tables), kpnp_game_text (a game's stuffed text), kpnp_game_sound (a game's own sound message),
kpnp_local_demo (single player), kpnp_direction (an entity's direction, which the client-state log's `dir=` compares
with the live play's), kpnp_entity_shape (an entity's shape, whose `shape=` the log compares in the same way),
kpnp_part_layout (an entity's part layout, whose `partlayout=` the log compares in the same way), kpnp_beam (beams whose
far end, a fresh field, moves), kpnp_beam_retaken (a beam's number taken by a new beam between two of the client's
snapshots) and kpnp_vehicle_stat_demo (a bound stat, which the demo's play does not predict) are played in kphost with
`record kpd` from their first frame in the game (kpnp_local_demo: after its own recording) to a `stop` before their
end. Each recording is played back by a second run of kphost, which asks for `demomap kpd.kpnp` (no server runs) and
ends play with `set nextserver quit`; its client-state log is compared with the live play's from the second frame the
demo shows (the third for kpnp_local_demo) to its last, with kpnpdemo.rules. Then, on recordings of kpnp_hud:
  damaged   copies cut at a third and inside a record header, with a byte changed in the signature, in a record
            header and in a record's body, and with the first two records swapped: each ends play with a line and its
            cause, and `nextserver` runs
  chain     two demos played one after the other by `nextserver`; `disconnect` during play neither runs nor clears it
  refused   `record` while a demo plays; `demomap` of a .kpnp file on a dedicated server
  speed     the wheel's speed, stop and step; `timedemo 1` takes one frame for each snapshot
A recording's play runs only `play` of a game's stuffed text (there is no server: `cmd` sends nothing, and the rest is
not run), so of kpnp_game_text it has none of what the client prints when the text runs live: the answers of the check
words (`check name=[...]` lines), the lines of the bind and the bind list (`Server bound j`, `j "+moveup" (server)`) and
the refusal (`unbind can only be used locally`); kpnpdemo.rules leaves every print out of the comparison (`any event
print`). The settings the live text changes (fov, m_pitch, gl_polyblend, ...) reach no state of the log but the tick
lines, whose differences the verdict allows (TINY). The game's sound is a kp.sound event of the recording and plays as
live (kpnp_game_sound).
Linux only: a play must be able to run in kphost. Exits 77 (skipped) where it cannot."""

import argparse
import dataclasses
import re
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cldiff
import clscenes
import play
import twinstats

SKIP = 77  # CTest's skip code
SCENES = (
    "kpnp_entities",
    "kpnp_effects",
    "kpnp_hud",
    "kpnp_hud_text",
    "kpnp_level_change",
    "kpnp_crowd",
    "kpnp_wide_walk",
    "kpnp_wide_tent",
    "kpnp_tables_demo",
    "kpnp_game_text",
    "kpnp_game_sound",
    "kpnp_local_demo",
    "kpnp_direction",
    "kpnp_entity_shape",
    "kpnp_part_layout",
    "kpnp_vehicle_stat_demo",
    "kpnp_beam",
    "kpnp_beam_retaken",
)
RULES = Path(__file__).with_name("kpnpdemo.rules")
# a scene whose live play shows a bound stat (its ticks hold hudstat=) and whose demo's play does not predict
NO_HUDSTAT = ("kpnp_vehicle_stat_demo",)
RECORDING = "kpd"  # the name `record` is given
RECORD_FROM = 30  # the frame `record` is asked at: the client is in the game
# a scene whose client enters later: kpnp_tables_demo's level, with 1,410 table entries and 1,115 files, about frame 42;
# a scene that records a demo of its own, to its stop at frame 100: kpnp_local_demo; a scene whose client is sent a
# snapshot in one server frame of four, and so is in the game later: kpnp_beam_retaken
RECORD_LATE = {"kpnp_tables_demo": 60, "kpnp_local_demo": 120, "kpnp_beam_retaken": 100}
# the demo frames a scene's comparison leaves out (1 for the others): a demo's first frame takes its entities' old
# origins from the level's baselines, so an entity that moved before the recording began starts from there; the second
# frame corrects it. kpnp_local_demo's box glides before its recording starts
SKIP_FIRST = {"kpnp_local_demo": 2}
NEXT_QUIT = "set nextserver quit"
MIN_FRAMES = 20  # the frames a recording of a scene must show at least
END = "The demo ended."  # the line the end record gives
CAUSES = (
    "end",
    "cut",
    "broken",
    "extension",
    "limit",
    "peer_close",
    "refused",
    "protocol",
    "fault",
    "state",
    "disconnect",
)
SIGNATURE = bytes.fromhex("4b504e500d0a1a0a")
LIMIT = 10  # differences shown
SETTLE = 12  # the frames after a level change in which the live play's log is still taking in the level's declarations
ALIGN = 6  # the frames of the demo that tell where in the live play it began
FETCHED = "fetched"  # the name the fetched-map test records under
FETCHED_WAIT = 180  # seconds a program of the fetched-map test may take
TWO_MINUTES = 120  # the demo seconds going back is measured for
SHOWN = 4  # the host_demo lines the wheel run asks for
HALF = (0.4, 0.6)  # the ticks of a play at speed 2, against one at speed 1


@dataclasses.dataclass
class Recording:
    name: str
    data: bytes
    live: Path  # the live play's output folder
    frames: int  # the host frames of the scene


def fail(name: str, message: str) -> bool:
    print(f"{name}: FAIL: {message}")
    return False


# ---- the plays ----


def record_scene(a: argparse.Namespace, name: str, out: Path) -> Recording | None:
    """the scene played live with `record kpd` from its first frame in the game to a `stop` ten frames before its end"""
    sc = clscenes.SCENES[name]()
    start = RECORD_LATE.get(name, RECORD_FROM)
    sc.cl(start - 1, "host_state")
    sc.cl(start, f"record {RECORDING}")
    sc.cl(sc.frames - 10, "stop")
    folder = out / name
    folder.mkdir(parents=True, exist_ok=True)
    scene = folder / f"{name}.txt"
    scene.write_text(sc.text(), newline="\n")
    code, _ = play.play_scene(a.kphost, a.game, scene, folder / "live")
    if code:
        fail(name, f"the live play ended with {code} (see {folder / 'live' / 'console.log'})")
        return None
    file = folder / "live" / "home" / ".kingpin" / "main" / "demos" / f"{RECORDING}.kpnp"
    if not file.is_file() or file.stat().st_size < len(SIGNATURE):
        said = [x for x in console(folder / "live") if "record" in x.lower() or "KPNP" in x or "host_state" in x]
        fail(name, f"the live play left no recording ({file}); it said {said[:5]}")
        return None
    events = twinstats.read_events(folder / "live")
    made = [k for ev, k in events if ev == "demo.record" and k.get("file", "").strip('"').endswith(file.name)]
    if (
        len(made) != 1
        or int(made[0].get("bytes", "-1")) != file.stat().st_size
        or int(made[0]["server_frames"]) < MIN_FRAMES
    ):
        fail(name, f"its demo.record event is not one of a whole recording: {made}")
        return None
    return Recording(name, file.read_bytes(), folder / "live", sc.frames)


def play_demo(
    a: argparse.Namespace,
    out: Path,
    demos: dict[str, bytes],
    at: list[tuple[int, str]],
    *,
    settings: tuple[str, ...] = (),
    kpnp: bool = True,
) -> int:
    """one run of kphost with the demos in its home folder's demos folder and the operator's lines at their frames:
    out/clrec.txt, console.log, home/"""
    out.mkdir(parents=True, exist_ok=True)
    args = ["--clrec", str((out / "clrec.txt").resolve())]
    for frame, command in at:
        args += ["--at", str(frame), command]
    for setting in (*play.SCENE_PROFILE, f"cl_kpnp {int(kpnp)}", *settings):
        args += ["+set", *setting.split()]
    return play.run_host(
        a.kphost, a.game, args, out, home_files={f"demos/{name}.kpnp": data for name, data in demos.items()}
    )


def played(
    a: argparse.Namespace, out: Path, data: bytes, extra: list[tuple[int, str]] | None = None, **kw: object
) -> int:
    """the demo played to its end: `demomap` at frame 1 and `set nextserver quit` at frame 2 (`demomap` cleared it)"""
    at = [(1, f"demomap {RECORDING}.kpnp"), (2, NEXT_QUIT), *(extra or [])]
    return play_demo(a, out, {RECORDING: data}, at, **kw)  # type: ignore[arg-type]


def console(out: Path) -> list[str]:
    return (out / "console.log").read_text(errors="replace").splitlines()


def ended_with(out: Path) -> tuple[str, list[str]]:
    """the cause the play's demo.play event gives (all of the run's, as the first one's) and the console lines of its
    end: the lines the engine gives for the end of a demo"""
    causes = [k.get("cause", "") for ev, k in twinstats.read_events(out) if ev == "demo.play"]
    words = ("The demo ", "The file is not", "The recorded connection", "Going back")
    return (causes[0] if causes else ""), [x for x in console(out) if x.startswith(words)]


def error_problem(out: Path) -> str:
    """ "" when the run printed no error (an error that drops the connection prints a line of ERROR:)"""
    bad = next((x for x in console(out) if "ERROR" in x), "")
    return f"the console shows an error, {bad!r}" if bad else ""


# ---- the same as live ----


def max_tick(group: cldiff.Group) -> int:
    """the host frame of the last tick line a group holds (-1: none)"""
    return max((int(x.split()[1]) for x in group.ticks), default=-1)


def aligned(live: cldiff.Log, demo: cldiff.Log, skip: int) -> tuple[cldiff.Log, cldiff.Log] | None:
    """the two logs' frames from the demo's frame skip + 1 to its last. The live log's frames are found by the demo's
    first frames' numbers (a level's frames are numbered from 1 again) at or after the host frame `record` was asked
    at. None: no such frames"""
    a = [g for g in live.groups if g.frame is not None]
    b = [g for g in demo.groups if g.frame is not None]
    key = [g.frame for g in b[:ALIGN]]
    start = next(
        (i for i in range(len(a)) if [g.frame for g in a[i : i + ALIGN]] == key and max_tick(a[i]) >= RECORD_FROM), None
    )
    if start is None or len(a) - start < len(b):
        return None
    a = a[start : start + len(b)]
    # the demo's first skip frames are left out of both logs, and so are the frames after a change of level: the live
    # log takes a level's declarations in over several frames, the demo's all at once
    drop = set(range(skip))
    for i in range(1, len(b)):
        if b[i].frame < b[i - 1].frame:  # type: ignore[operator]
            drop.update(range(i, i + SETTLE))
    return (
        dataclasses.replace(live, groups=[g for i, g in enumerate(a) if i not in drop]),
        dataclasses.replace(demo, groups=[g for i, g in enumerate(b) if i not in drop]),
    )


def same_as_live(rec: Recording, out: Path) -> bool:
    """the demo's client-state log against the live play's, from the demo's second frame (SKIP_FIRST's for its scenes)
    to its last, with kpnpdemo.rules"""
    live = cldiff.read_log(rec.live / "clrec.txt")
    demo = cldiff.read_log(out / "clrec.txt")
    both = aligned(live, demo, SKIP_FIRST.get(rec.name, 1))
    if not both or demo.frames < MIN_FRAMES:
        return fail(rec.name, f"the demo shows {demo.frames} frames, which the live play's log does not hold")
    shown: list[str] = []
    verdict = cldiff.report(both[0], both[1], cldiff.read_rules(RULES), LIMIT, shown)
    if verdict not in ("SAME", "TINY", "EXPECTED"):
        print("\n".join(f"  {x}" for x in shown))
        return fail(
            rec.name, f"the demo's log differs from the live play's ({verdict}; A is the live play, B the demo)"
        )
    return True


def hudstat_problem(rec: Recording, demo: Path) -> str:
    """what is wrong with the hudstat= fields: the live play's ticks hold none (the scene proves nothing), or the demo's
    ticks hold one; "" when neither"""
    if not any(play.hudstat_ticks(rec.live / "clrec.txt")):
        return "the live play's ticks hold no hudstat="
    if any(play.hudstat_ticks(demo / "clrec.txt")):
        return "the demo's ticks hold hudstat=: the demo is not predicted, so its layout shows the server's stat"
    return ""


def check_scene(a: argparse.Namespace, rec: Recording, out: Path) -> bool:
    """plays the recording and checks the demo against the live play: its log, its end and its demo.play event"""
    folder = out / rec.name / "demo"
    code = played(a, folder, rec.data)
    if code:
        return fail(rec.name, f"the play ended with {code} (see {folder / 'console.log'})")
    problem = error_problem(folder) or (hudstat_problem(rec, folder) if rec.name in NO_HUDSTAT else "")
    if problem:
        return fail(rec.name, problem)
    cause, lines = ended_with(folder)
    if cause != "end" or lines != [END]:
        return fail(rec.name, f"the play ended with cause {cause!r} and the lines {lines}, not the end record's")
    events = [k for ev, k in twinstats.read_events(folder) if ev == "demo.play"]
    shown = sum(1 for x in (folder / "clrec.txt").read_text(errors="replace").splitlines() if " valid=1 " in x)
    if len(events) != 1 or int(events[0]["snapshots"]) != shown:
        return fail(rec.name, f"its demo.play event is not one of the {shown} snapshots shown: {events}")
    if not same_as_live(rec, folder):
        return False
    print(f"{rec.name}: ok: {len(rec.data)} bytes recorded, played to its end, {shown} frames, the same as live")
    return True


# ---- damaged files ----


def varint(data: bytes, at: int) -> tuple[int, int]:
    """the varint at data[at]: its value and the offset after it"""
    value, shift = 0, 0
    while True:
        byte = data[at]
        at += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not byte & 0x80:
            return value, at


def records(data: bytes) -> list[tuple[int, int, int]]:
    """each record's (start of its header, start of its body, end), after the signature"""
    out, at = [], len(SIGNATURE)
    while at < len(data):
        start = at
        _, at = varint(data, at)
        _, at = varint(data, at)
        length, at = varint(data, at)
        out.append((start, at, at + length))
        at += length
    return out


def damaged(data: bytes) -> dict[str, bytes]:
    """copies of a recording, each damaged in one way"""
    rec = records(data)
    third = rec[len(rec) // 3]

    def flip(i: int) -> bytes:
        return data[:i] + bytes([data[i] ^ 0x5A]) + data[i + 1 :]

    swapped = data[: rec[0][0]] + data[rec[1][0] : rec[1][2]] + data[rec[0][0] : rec[0][2]] + data[rec[1][2] :]
    return {
        "cut_third": data[: len(data) // 3],
        "cut_header": data[: third[0] + 1],
        "bad_signature": flip(3),
        "bad_header": flip(rec[len(rec) // 2][0] + 2),
        "bad_body": flip((rec[len(rec) // 2][1] + rec[len(rec) // 2][2]) // 2),
        "swapped": swapped,
    }


def check_damaged(a: argparse.Namespace, rec: Recording, out: Path) -> bool:
    """each damaged copy ends play with a line and a cause (never an error), then `nextserver` runs (the run ends)"""
    ok = True
    for name, data in damaged(rec.data).items():
        folder = out / "damaged" / name
        code = played(a, folder, data)
        cause, lines = ended_with(folder)
        problem = error_problem(folder)
        if code or problem or cause not in CAUSES or len(lines) != 1:
            ok = fail(
                f"damaged {name}",
                f"exit {code}, cause {cause!r}, lines {lines} {problem} (see {folder / 'console.log'})",
            )
        else:
            print(f"damaged {name}: ok: cause {cause}: {lines[0]}")
    return ok


# ---- nextserver ----


def check_chain(a: argparse.Namespace, rec: Recording, out: Path) -> bool:
    """two demos, the first's end running `nextserver` (set after its demomap, as a demo's loop is) and the second's,
    set once it has started, quitting; then `disconnect` during play, with `nextserver` set: not run, not cleared"""
    folder = out / "chain"
    first = rec.frames  # the host frames a play of the demo takes, at most
    at = [(1, "demomap a.kpnp"), (2, 'set nextserver "demomap b.kpnp"'), (first + 20, NEXT_QUIT)]
    code = play_demo(a, folder, {"a": rec.data, "b": rec.data}, at)
    events = [(k.get("file", ""), k.get("cause", "")) for ev, k in twinstats.read_events(folder) if ev == "demo.play"]
    ok = (
        not code
        and [c for _, c in events] == ["end", "end"]
        and [Path(f).name for f, _ in events] == ["a.kpnp", "b.kpnp"]
    )
    if not ok:
        return fail("chain", f"exit {code}, plays {events} (see {folder / 'console.log'})")
    leave = out / "leave"
    at = [
        (1, "demomap a.kpnp"),
        (2, 'set nextserver "echo NEXTSERVER_RAN"'),
        (60, "disconnect"),
        (70, "nextserver"),
        (80, "host_state"),
        (90, "quit"),
    ]
    code = play_demo(a, leave, {"a": rec.data}, at)
    text = console(leave)
    held = any('"nextserver" is "echo NEXTSERVER_RAN"' in x for x in text)
    ran = any(x.strip() == "NEXTSERVER_RAN" for x in text)
    cause, _ = ended_with(leave)
    if code or ran or not held or cause != "disconnect" or "host_state client 1 server 0" not in text:
        said = [x for x in text if "host_state" in x]
        return fail(
            "chain", f"disconnect: exit {code}, nextserver run {ran}, still held {held}, cause {cause!r}, state {said}"
        )
    print("chain: ok: two demos in order; disconnect during play neither runs nor clears nextserver")
    return True


# ---- refusals ----


def dedicated_refusal(a: argparse.Namespace, out: Path) -> bool:
    """`demomap x.kpnp` on a dedicated server: one line, and the server goes on"""
    import dedicated  # noqa: PLC0415

    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kpnpdemo-") as t:
        game = Path(t) / "game"
        shutil.copytree(a.game, game)
        shutil.copyfile(a.game_library, game / "main" / "gamex86_64.so")
        home = Path(t) / "home"
        home.mkdir()
        c = dedicated.Console(a.kingpin, game, home)
        try:
            if not c.wait_for(dedicated.STARTED):
                return fail("refused", "the dedicated server did not start")
            c.send("demomap x.kpnp")
            shown = c.wait_for("KPNP demos are played by the client: not on a dedicated server")
            c.send("status")
            alive = c.wait_for("No server running.")
            c.send("quit")
        finally:
            code = c.finish()
            c.save(out / "dedicated.log")
    if not shown or not alive or code != 0:
        return fail("refused", f"dedicated: line shown {shown}, still answering {alive}, exit {code}")
    return True


def check_refused(a: argparse.Namespace, rec: Recording, out: Path) -> bool:
    folder = out / "refused"
    code = played(a, folder, rec.data, [(40, "record x"), (50, "stop")])
    text = console(folder)
    said = sum(1 for x in text if x.startswith("A demo's play is not recorded"))
    left = list((folder / "home").rglob("x.kpnp"))
    if code or said != 1 or left or error_problem(folder):
        return fail("refused", f"record during play: exit {code}, {said} refusals, files {left}")
    if not dedicated_refusal(a, out / "refused-dedicated"):
        return False
    print("refused: ok: record during a demo's play; demomap of a .kpnp on a dedicated server")
    return True


# ---- speed, step, timedemo ----


def host_demo(out: Path) -> list[tuple[bool, float, int]]:
    """each `host_demo` line of the run: whether a demo plays, its speed and the snapshots played"""
    rows = []
    for x in console(out):
        m = re.fullmatch(r"host_demo playing (\d+) speed (\S+) messages (\d+)", x)
        if m:
            rows.append((m[1] == "1", float(m[2]), int(m[3])))
    return rows


def ticks(out: Path) -> int:
    return sum(1 for x in (out / "clrec.txt").read_text(errors="replace").splitlines() if x.startswith("tick "))


def snapshots(out: Path) -> int:
    """the snapshots the run's demo.play event counts; -1 when it logged none"""
    return int(next((k["snapshots"] for ev, k in twinstats.read_events(out) if ev == "demo.play"), -1))


def check_speed(a: argparse.Namespace, rec: Recording, out: Path) -> bool:
    folder = out / "speed"
    base = folder / "normal"
    codes = {"normal": played(a, base, rec.data, [(29, "host_keydest")])}
    # the wheel goes to the demo while the keys go to the game: the console is closed first if the play began with it
    where = next((x.split()[1] for x in console(base) if x.startswith("host_keydest ")), "")
    close = [(25, "toggleconsole")] if where == "console" else []
    # the wheel: up (speed 2); down twice (half a step slower, then stopped); stopped, ctrl and the wheel up
    # plays a snapshot and stops; the demo is then left to play on at speed 1
    fast = folder / "fast"
    codes["fast"] = played(a, fast, rec.data, [*close, (30, "host_key mwheel_u"), (40, "host_demo")])
    wheel = folder / "step"
    stops = [
        *close,
        (30, "host_key mwheel_d"),
        (40, "host_key mwheel_d"),
        (50, "host_demo"),
        (60, "host_key ctrl+mwheel_u"),
        (70, "host_demo"),
        (80, "host_key ctrl+mwheel_u"),
        (90, "host_demo"),
        (100, "host_key mwheel_u"),
        (110, "host_key mwheel_u"),
        (120, "host_demo"),
    ]
    codes["step"] = played(a, wheel, rec.data, stops)
    timed = folder / "timedemo"
    codes["timedemo"] = played(a, timed, rec.data, settings=("timedemo 1",))
    failed = {k: v for k, v in codes.items() if v}
    if failed:
        return fail("speed", f"plays that did not end cleanly: {failed} (see {folder})")
    ok = True
    one = host_demo(fast)
    if (
        not one
        or one[0][:2] != (True, 2.0)
        or snapshots(base) != snapshots(fast)
        or not HALF[0] < ticks(fast) / ticks(base) < HALF[1]
    ):
        ok = fail(
            "speed",
            f"at speed 2: {one}, ticks {ticks(fast)} against {ticks(base)}, snapshots {snapshots(fast)}, "
            f"keys went to {where!r}",
        )
    rows = host_demo(wheel)
    stepped = (
        len(rows) == SHOWN
        and rows[0][:2] == (True, 0.0)
        and rows[1][1:] == (0.0, rows[0][2] + 1)
        and rows[2][1:] == (0.0, rows[0][2] + 2)
    )
    if not stepped or rows[3][1] != 1.0:
        ok = fail("speed", f"stop and step: {rows}")
    m = next((re.match(r"(\d+) frames, ", x) for x in console(timed) if re.match(r"\d+ frames, ", x)), None)
    if not m or int(m[1]) != snapshots(timed) or snapshots(timed) != snapshots(base):
        ok = fail(
            "speed",
            f"timedemo 1: {m and m[0]!r} frames, {snapshots(timed)} snapshots, {snapshots(base)} at normal speed; "
            f"it said {console(timed)[-4:]}",
        )
    if ok:
        print("speed: ok: speed 2, stop, a step at a time, timedemo 1: a frame for each snapshot")
    return ok


# ---- a fetched map ----


def check_fetched(a: argparse.Namespace, out: Path) -> bool:
    """a recording made against the engine's dedicated server on the content kpnpdl.py serves: the client, which has no
    map of that name, fetched the server's into its game folder. Played from that folder, the map is held with the
    manifest's hash: the demo shows its level and ends. With another map of that name in its place, the manifest says
    the level needs the server's: the play ends with a line that says so, no error and no redownload line, and the
    client's map is left as it is, also by a `redownload` after the play (a demo's map is never fetched)"""
    import kpnpcontent  # noqa: PLC0415
    import kpnpdl  # noqa: PLC0415

    folder = out / FETCHED
    folder.mkdir(parents=True)
    ns = argparse.Namespace(
        kingpin=a.kingpin, renderer=a.renderer, sdl=None, game_library=a.game_library, game=None, out=str(folder)
    )
    with tempfile.TemporaryDirectory(prefix="kpnpdemo-fetched-", ignore_cleanup_errors=True) as t:
        setup = kpnpdl.generated_setup(ns, Path(t))
        mode = kpnpdl.Generated(setup)
        rel = f"maps/{setup.map}.bsp"
        server = mode.server("server", (), kpnpcontent.SCENE)
        try:
            if not mode.manifest_ready(server):
                return fail(FETCHED, "the server logged no kpnp.manifest")
            root = mode.client_root("client")
            play_script = f"demomap {FETCHED}.kpnp\nw5\n{NEXT_QUIT}\nw1000\n"
            redownload_script = f"demomap {FETCHED}.kpnp\nw100\nredownload\nw100\nquit\n"
            # the client waits in kpstep, and is told to record once the log shows the level's snapshots
            record = setup.start("record", root, kpnpdl.KPNP, setup.connect() + "kpstep\n", [])
            in_level = record.wait_for(lambda: kpnpdl.entered(record), FETCHED_WAIT)
            if in_level:
                record.then(f"record {FETCHED}\n" + "w100\n" * 3 + "stop\nw20\nquit\n")
            ended = in_level and record.wait_for(lambda: record.proc.poll() is not None, FETCHED_WAIT)
            setup.stop(record)
            made = [kpnpdl.fields(x) for x in record.events("demo.record")]
            mine = record.game() / rel
            if not ended or not made or int(made[0]["bytes"]) < len(SIGNATURE):
                return fail(FETCHED, f"the recording client: ended {ended}, recorded {made}, in the level {in_level}")
            if not mine.is_file() or mine.read_bytes() != setup.server_files[rel]:
                return fail(FETCHED, f"the server's map was not fetched into {mine.parent}")
            results: dict[str, Played] = {}
            for name, replaced in (("held", False), ("other", True)):
                if replaced:
                    mine.write_bytes(setup.own_map)
                c = setup.start(name, root, kpnpdl.KPNP, redownload_script if replaced else play_script, [])
                ended = c.wait_for(lambda c=c: c.proc.poll() is not None, FETCHED_WAIT)  # type: ignore[misc]
                setup.stop(c)
                results[name] = (
                    ended and c.proc.returncode == 0,
                    [kpnpdl.fields(x) for x in c.events("demo.play")],
                    (c.writes / "main" / "qconsole.log").read_text(errors="replace"),
                )
            kept = mine.is_file() and mine.read_bytes() == setup.own_map and not kpnpdl.partial(mine).exists()
            kept = kept and not mine.with_name(mine.name + ".bak").exists()
        finally:
            setup.stop(server)
    problems = fetched_problems(rel, results["held"], results["other"])
    if not kept:
        problems.append("the play with another map, or redownload after it, changed the client's map")
    if problems:
        return fail(FETCHED, "; ".join(problems))
    print(f"{FETCHED}: ok: the map fetched into the game folder: played; another map of that name: the demo needs it")
    return True


Played = tuple[bool, list[dict[str, str]], str]  # a play's clean exit, its demo.play events and its console


def fetched_problems(rel: str, held: Played, other: Played) -> list[str]:
    """the fetched map's play reached its end; the other map's ended with the needed-file line and gave no redownload
    line; neither printed an error"""
    problems = []
    if not held[0] or [k.get("cause") for k in held[1]] != ["end"] or int(held[1][0]["snapshots"]) < MIN_FRAMES:
        problems.append(f"with the fetched map: {held[:2]}")
    needs = f"the demo needs {rel}, which is not held here"
    if not other[0] or [k.get("cause") for k in other[1]] != ["state"] or needs not in other[2].splitlines():
        problems.append(f"with another map: {other[:2]}, its console ended: {other[2].splitlines()[-6:]}")
    if "differs from the server's" in other[2]:
        problems.append("the play with another map printed the redownload line")
    if "ERROR" in held[2] or "ERROR" in other[2]:
        problems.append("a play printed an error")
    return problems


def report_rate(a: argparse.Namespace, rec: Recording, out: Path) -> None:
    """what going back would cost, as a figure, not a check: the recording played with `timedemo 1` (every snapshot at
    once, nothing drawn but the null renderer's calls) takes this many real seconds for the demo's seconds; going back
    plays the demo again from its start up to the point it goes back to"""
    folder = out / rec.name / "timedemo"
    if played(a, folder, rec.data, settings=("timedemo 1",)):
        return
    found = [k for ev, k in twinstats.read_events(folder) if ev == "demo.play"]
    if found:
        demo, real = float(found[0]["seconds"]), float(found[0]["real_seconds"])
        print(
            f"{rec.name}: timedemo 1 plays {demo:.1f} s of demo in {real:.2f} s, "
            f"{real / demo * TWO_MINUTES:.1f} s for two minutes"
        )


def main() -> int:
    p = argparse.ArgumentParser()
    for name in ("kphost", "kingpin", "renderer", "game-library", "game", "out"):
        p.add_argument(f"--{name}", required=True)
    a = p.parse_args()
    if not sys.platform.startswith("linux"):
        print("kpnpdemo.py: Linux only")
        return SKIP
    out = Path(a.out)
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    ok = True
    recordings = {}
    for name in SCENES:
        rec = record_scene(a, name, out)
        if not rec:
            ok = False
            continue
        recordings[name] = rec
        ok = check_scene(a, rec, out) and ok
    if "kpnp_crowd" in recordings:
        report_rate(a, recordings["kpnp_crowd"], out)
    hud = recordings.get("kpnp_hud")
    if hud:
        for check in (check_damaged, check_chain, check_refused, check_speed):
            ok = check(a, hud, out) and ok
    ok = check_fetched(a, out) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
