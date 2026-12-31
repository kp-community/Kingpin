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
"""svplay.py: plays the server scenarios in the headless test host (kphost --server) and checks each one."""

import argparse
import hashlib
import itertools
import re
import shutil
import sys
import time
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

import svscenes

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host"))
import cldiff
import play
import twinstats

SVHASH = "svhash 1"
WAKES = ("every", "events")  # the wake schedules (kphost --wake): every millisecond, or only when something is due
# the server settings of a scenario, pinned whatever their defaults: no wall clock in the serverinfo, the timeouts, no
# check of the clients' move times
SERVER_PROFILE = ("sv_uptime 0", "timeout 125", "zombietime 2", "sv_reconnect_limit 3", "sv_enforcetime 0")
PROFILE = hashlib.sha256("\n".join(SERVER_PROFILE).encode()).hexdigest()[:16]
ERRORS = ("Game Error", "ERROR: ")  # what a play's console holds when the game or the server failed
KPNP_KEY = re.compile(rb"(?m)^(oob out [^\n]*?)\\\\kpnp\\\\1(?![0-9])")  # the key in a reply of the server's, as logged
SENT_FORMS = ("sent", "repeated", "sent_ends", "nosent")  # the forms of expect on a client's connectionless datagrams
# the forms of expect with a text
KPNP_FORMS = (*SENT_FORMS, "kpnp", "nokpnp", "kpnp_holds", "kpnp_count", "kpnp_order")
SNAP_TICK = re.compile(r"^snap n=\d+ tick=(\d+) ")  # a scripted KPNP client's kpnp line for a snapshot it read
OUT_LINE = re.compile(r"^out (\d+) .* hex=([0-9a-f]*)$")  # a datagram the server sent a protocol 32 client, as logged
FILE_LINES = re.compile(rb"(?m)^(files entries=|file \d+ path=)[^\n]*\n")  # the level's file list, as the log writes it
CID = re.compile(r"^client_connect .*\bcid=([0-9a-f]{8})\b")  # a KPNP accepting answer's connection identifier


def release_version() -> str:
    """the version cvar's first word for the release kphost is built with (KP_TEST_RELEASE, tests/host/CMakeLists.txt):
    1.99 for 1.99.0"""
    m = re.search(r'set\(KP_TEST_RELEASE "(\d+)\.(\d+)', (play.REPO / "tests" / "host" / "CMakeLists.txt").read_text())
    return f"{int(m[1])}.{int(m[2]):02d}" if m else "?"


def logged_version(log: cldiff.Log) -> str:
    """the first word of a server log's version line"""
    return cldiff.version_text(log).split(" ", 1)[0]


def write_scenario(name: str, folder: Path) -> Path:
    """the scenario's file and its input files (svscenes.py), written into folder; the scenario file's path"""
    folder.mkdir(parents=True, exist_ok=True)
    for file, text in svscenes.SCENARIOS[name]().files(name).items():
        (folder / file).write_text(text, newline="\n")
    return folder / f"{name}.txt"


def scenario_line(name: str) -> str:
    """the hash file's scenario line: the SHA-256 of the scenario file and its input files"""
    h = hashlib.sha256()
    scenario = svscenes.SCENARIOS[name]()
    for file, text in sorted(scenario.files(name).items()):
        h.update(f"{file}\n{text}".encode())
    for file, data in sorted(scenario.content.items()):
        h.update(f"{file}\n".encode() + hashlib.sha256(data).digest())
    return f"scenario sha256={h.hexdigest()}"


def expected_console(scenario: Path) -> list[list[str]]:
    """the texts of each of the scenario's "expect con" lines: an error line of the console that holds all of one
    line's texts is the scenario's expectation, not a failure (a map the server refuses)"""
    lines = (cldiff.split_quoted(x) for x in scenario.read_text().splitlines() if x.startswith("expect con "))
    return [[unquote(t) for t in w[2:]] for w in lines]


def play_scenario(
    kphost: str,
    game: str,
    scenario: Path,
    wake: str,
    out: Path,
    *,
    trace: bool = True,
    library: str = "",
    settings: list[list[str]] | None = None,
    drop: bool = False,
) -> tuple[int, float]:
    """one play of the scenario under a wake schedule, in a new home folder, with the server profile and any further
    settings (name, value; in the new home folder's config.cfg, which the engine runs at start-up before the command
    line's set lines, the scenario's own), with or without
    the game-interface trace, against the stub game or a game library, with what sv_kpnp 1 adds left out of the server
    log when drop (drop_kpnp): the server log; the exit code (1 also when the console holds an error) and the seconds
    it took"""
    out.mkdir(parents=True, exist_ok=True)
    # with forward slashes: kphost finds the input files beside the scenario's file by its last "/"
    args = ["--server", scenario.resolve().as_posix(), "--svrec", str((out / "svrec.txt").resolve()), "--wake", wake]
    if not trace:
        args += ["--trace", "off"]
    if library:
        args += ["--game-library", library]
    profile = [setting.split(maxsplit=1) for setting in SERVER_PROFILE]
    config = "".join(f'set {name} "{value}"\n' for name, value in [*profile, *(settings or [])])
    made = svscenes.SCENARIOS.get(scenario.stem)  # (a scenario svtwin.py writes is not a registered one)
    home_files: dict[str, str | bytes] = {**made().content} if made else {}
    if config:
        home_files["config.cfg"] = config
    start = time.monotonic()
    code = play.run_host(kphost, game, args, out, home_files=home_files or None)
    seconds = time.monotonic() - start
    if drop and not code:
        drop_kpnp(out / "svrec.txt")
    named = expected_console(scenario)
    errors = [
        x
        for x in (out / "console.log").read_text(errors="replace").splitlines()
        if any(e in x for e in ERRORS) and not any(all(t in x for t in texts) for texts in named)
    ]
    if errors and not code:
        print(f"{scenario.stem}: {errors[0]}")
        code = 1
    return code, seconds


def drop_kpnp(log: Path) -> None:
    """a server log without what sv_kpnp 1 adds to a protocol 32 scenario's: the key kpnp that a status reply, and so a
    connectionless line of the log, holds (the key and its value between backslashes), and the level's file list for
    KPNP clients (its files and file lines), so that a play of a protocol 32 scenario with sv_kpnp 1 can meet the hashes
    of the play without"""
    log.write_bytes(FILE_LINES.sub(b"", KPNP_KEY.sub(rb"\1", log.read_bytes())))


# ---- what a play must show ----


@dataclass
class Clients:
    """the scripted clients' states and rates on the server through a log (its cl lines), and the times they
    changed"""

    slots: dict[str, tuple[str, str]] = field(default_factory=dict)  # slot: scripted client, state
    rates: dict[str, str] = field(default_factory=dict)  # slot: rate
    changes: list[tuple[int, dict[str, str]]] = field(default_factory=list)  # time, scripted client: state
    rate_changes: list[tuple[int, dict[str, str]]] = field(default_factory=list)  # time, scripted client: rate
    suppressed: set[str] = field(default_factory=set)  # the scripted clients that had frames suppressed

    def apply(self, line: str, now: int) -> None:
        words = cldiff.split_quoted(line)
        if words[0] != "cl":
            return
        client, state = self.slots.get(words[1], ("0", "free"))
        f = cldiff.fields(words[2:])
        self.slots[words[1]] = (f.get("client", client), f.get("state", state))
        self.rates[words[1]] = f.get("rate", self.rates.get(words[1], "0"))
        suppress = f.get("suppress", "0")
        if suppress.isdigit() and int(suppress) > 0:
            self.suppressed.add(self.slots[words[1]][0])
        self.changes.append((now, self.states()))
        self.rate_changes.append((now, {c: self.rates[s] for s, (c, _) in self.slots.items() if c != "0"}))

    def states(self) -> dict[str, str]:
        return {client: state for client, state in self.slots.values() if client != "0"}

    def at(self, t: int) -> dict[str, str]:
        return next((states for now, states in reversed(self.changes) if now <= t), {})

    def rates_at(self, t: int) -> dict[str, str]:
        return next((rates for now, rates in reversed(self.rate_changes) if now <= t), {})


def read_clients(path: Path) -> Clients:
    clients, now = Clients(), 0
    for line in path.read_text(encoding="latin-1").splitlines():
        if line.startswith("wake "):
            now = int(line.split()[1])
        clients.apply(line, now)
    return clients


def unquote(token: str) -> str:
    """a quoted token's text, with its escapes as the log writes them"""
    return token[1:-1] if len(token) >= 2 and token[0] == token[-1] == '"' else token  # noqa: PLR2004


def text_expectation(form: str, texts: list[str], text: str) -> str:
    """why a client's connectionless datagrams or kpnp lines (texts) do not meet an expect line of the form sent,
    repeated, sent_ends (a datagram ends with text), nosent, kpnp, kpnp_holds (a kpnp line holds text anywhere) or
    nokpnp with text, or "" when they do"""
    holds = {"sent_ends": str.endswith, "kpnp_holds": str.__contains__}.get(form, str.startswith)
    found = [t for t in texts if holds(t, text)]
    if form == "repeated":
        return "" if len(found) > 1 and len(set(found)) == 1 else f"sent as {found}"
    if form in ("nokpnp", "nosent"):
        return f"{len(found)} lines start so" if found else ""
    return "" if found else f"no such {'kpnp line' if form.startswith('kpnp') else 'datagram was sent'}"


def count_expectation(texts: list[str], text: str, count: str) -> str:
    """why the kpnp lines (texts) do not hold exactly count lines that start with text, or "" when they do"""
    found = sum(t.startswith(text) for t in texts)
    return "" if count.isdigit() and found == int(count) else f"{found} lines start so"


def order_expectation(texts: list[str], starts: list[str]) -> str:
    """why the kpnp lines (texts) do not hold a line for each of starts, in that order (another line may lie between),
    or "" when they do"""
    at = 0
    for start in starts:
        at = next((i for i in range(at, len(texts)) if texts[i].startswith(start)), -1) + 1
        if not at:
            return f"no line starts with {start!r} after the one before"
    return ""


def lines_expectation(form: str, lines: list[str], texts: list[str]) -> str:
    """why lines (the console's, or the structured log's events) do not meet an expect line of the form con or log (a
    line holds every one of texts) or nocon or nolog (no line does), or "" when they do"""
    found = next((c for c in lines if all(t in c for t in texts)), None)
    if (found is not None) == (form in ("con", "log")):
        return ""
    if found is not None:
        return f"a line holds them: {found!r}"
    return f"no such {'console line' if form == 'con' else 'log event'}"


def log_events(home: Path) -> list[str]:
    """the events of the structured log the play left in its home folder (last-run.log), each from its name on"""
    return [x.split(" ev=", 1)[1] for x in twinstats.log_lines(home) or []]


@dataclass
class Played:
    """what a play left to check: the scripted clients' states, the connectionless datagrams sent to each client, the
    console's lines, each client's kpnp lines, the structured log's events, the datagrams the server sent each
    protocol 32 client and the game-interface trace's calls into the game"""

    clients: Clients
    sent: list[tuple[str, str]]
    console: list[str]
    kpnp: list[tuple[str, str]]
    events: list[str]
    out: list[tuple[str, bytes]] = field(default_factory=list)  # the datagrams the server sent each protocol 32 client
    trace: list[str] = field(default_factory=list)  # the calls into the game (the lines of the trace that start ge)
    files: list[str] = field(default_factory=list)  # the server's file list lines (file N path= len= hash= flags=)


def count_events_expectation(words: list[str], events: list[str]) -> str:
    """why the events do not meet an expect line of the form log_count <n> "<text>"..., or "" when they do"""
    if len(words) < 4 or not words[2].isdigit() or not all(w.startswith('"') for w in words[3:]):  # noqa: PLR2004
        return "not a form of expect line"
    texts = [unquote(w) for w in words[3:]]
    found = sum(all(t in e for t in texts) for e in events)
    return "" if found == int(words[2]) else f"{found} events hold them"


def kpnp_expectation_line(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of a form that names a client and a text (words), or "" when it does"""
    if len(words) < 4 or words[2] not in KPNP_FORMS or not words[3].startswith('"'):  # noqa: PLR2004
        return "not a form of expect line"
    texts = [t for c, t in (played.sent if words[2] in SENT_FORMS else played.kpnp) if c == words[1]]
    if len(words) == 4 and words[2] != "kpnp_order":  # noqa: PLR2004
        return text_expectation(words[2], texts, unquote(words[3]))
    if len(words) == 5 and words[2] == "kpnp_count":  # noqa: PLR2004
        return count_expectation(texts, unquote(words[3]), words[4])
    if words[2] == "kpnp_order" and all(w.startswith('"') for w in words[3:]):
        return order_expectation(texts, [unquote(w) for w in words[3:]])
    return "not a form of expect line"


def file_order_problem(lines: list[str], texts: list[str]) -> str:
    """why the file list lines (lines) do not hold each of texts, in that order, or "" when they do"""
    at = 0
    for t in texts:
        at = next((i for i in range(at, len(lines)) if t in lines[i]), -1) + 1
        if not at:
            return f"no line holds {t!r} after the one before"
    return ""


def files_expectation(words: list[str], played: Played) -> str:
    """why the server's file list lines do not meet an expect line of the form file "<text>"... (a line holds every
    text), no_file (none does), file_count <n> "<text>"... (exactly n do) or file_order "<text>"... (lines hold each
    text, in that order), or "" when they do"""
    form = words[1]
    first = 3 if form == "file_count" else 2
    texts = words[first:]
    if not texts or not all(w.startswith('"') for w in texts) or (first == 3 and not words[2].isdigit()):  # noqa: PLR2004
        return "not a form of expect line"
    texts = [unquote(w) for w in texts]
    found = sum(all(t in line for t in texts) for line in played.files)
    if form == "file_order":
        return file_order_problem(played.files, texts)
    if form == "file_count":
        return "" if found == int(words[2]) else f"{found} lines hold them"
    if form == "no_file":
        return f"{found} lines hold them" if found else ""
    return "" if found else "no line holds them"


def out_expectation(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of the form <client> got "<text>" (a datagram of the protocol 32
    client's connection holds the text, as ASCII) or <client> nogot "<text>" (none does), or "" when it does"""
    if len(words) != 4 or not words[3].startswith('"'):  # noqa: PLR2004
        return "not a form of expect line"
    needle = unquote(words[3]).encode("latin-1")
    found = sum(needle in data for c, data in played.out if c == words[1])
    if words[2] == "nogot":
        return f"{found} datagrams hold it" if found else ""
    return "" if found else "no datagram holds it"


def ticks_expectation(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of the form <client> kpnp_ticks <n> (each snapshot the KPNP client
    read is of the tick n after the one before), or "" when it does"""
    if len(words) != 4 or not words[3].isdigit():  # noqa: PLR2004
        return "not a form of expect line"
    ticks = [int(m[1]) for c, t in played.kpnp if c == words[1] and (m := SNAP_TICK.match(t))]
    steps = sorted({b - a for a, b in itertools.pairwise(ticks)})
    if len(ticks) < 2:  # noqa: PLR2004
        return f"{len(ticks)} snapshots"
    return "" if steps == [int(words[3])] else f"the ticks of the snapshots step by {steps}"


def reach_expectation(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of the form <client> kpnp_reach <entity> <x> (a snapshot the KPNP
    client read lists the entity at an x of at least x units), or "" when it does"""
    if len(words) != 5 or not words[3].isdigit() or not words[4].lstrip("-").isdigit():  # noqa: PLR2004
        return "not a form of expect line"
    shown = re.compile(rf" {words[3]}:m-?\d+f-?\d+@(-?[0-9.]+),")
    xs = [float(m[1]) for c, t in played.kpnp if c == words[1] and t.startswith("snap ") for m in shown.finditer(t)]
    if not xs:
        return "no snapshot lists the entity"
    return "" if max(xs) >= int(words[4]) else f"the entity reaches x = {max(xs)}"


def trace_expectation(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of the form ge_count <n> "<text>"... (exactly n calls into the game
    hold every text) or ge_levels <n> <first> <last> "<text>"... (the same of the calls from the first's
    SpawnEntities to the last's levels, counted from 1), or "" when it does"""
    if not played.trace:
        return ""  # the play without the game-interface trace: the traced plays are checked
    ranged = words[1] == "ge_levels"
    head = 5 if ranged else 3
    numbers, texts = words[2:head], words[head:]
    if not texts or not all(w.isdigit() for w in numbers) or not all(w.startswith('"') for w in texts):
        return "not a form of expect line"
    first, last = (int(words[3]), int(words[4])) if ranged else (1, len(played.trace) + 1)
    texts, level, found = [unquote(w) for w in words[head:]], 0, 0
    for line in played.trace:
        level += line.startswith("ge SpawnEntities")
        found += first <= max(level, 1) <= last and all(t in line for t in texts)
    return "" if found == int(words[2]) else f"{found} calls hold them"


def status_pings(words: list[str], played: Played) -> list[int]:
    """the pings that the status replies to the client words[1] give the player words[3] (a quoted name), in order: the
    reply lists each player as a line of score, ping and quoted name"""
    # the log writes a line feed as \x0a
    line = re.compile(r'\\x0a-?[0-9]+ ([0-9]+) \\?"' + re.escape(unquote(words[3])))
    return [int(m[1]) for c, t in played.sent if c == words[1] and (m := line.search(t))]


def status_expectation(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line of the form <client> status_ping "<name>" <least> <most> (the last
    status reply to the client lists the player with a ping from least to most milliseconds) or <client> status_rtt
    "<name>" <within> (that ping is within that many milliseconds of the rtt_smoothed_us of the player's kpnp.closed
    event), or "" when it does"""
    ranged = words[2] == "status_ping"
    if len(words) != (6 if ranged else 5) or not words[3].startswith('"') or not all(w.isdigit() for w in words[4:]):
        return "not a form of expect line"
    pings = status_pings(words, played)
    if not pings:
        return "no status reply lists the player"
    if ranged:
        return "" if int(words[4]) <= pings[-1] <= int(words[5]) else f"the ping is {pings[-1]}"
    name = unquote(words[3])
    closed = [e for e in played.events if e.startswith("kpnp.closed") and f"client={name} " in e]
    rtt = [int(m[1]) / 1000 for e in closed if (m := re.search(r"rtt_smoothed_us=([0-9]+)", e))]
    return "" if rtt and abs(pings[-1] - rtt[-1]) <= int(words[4]) else f"the ping is {pings[-1]}, the rtt {rtt}"


def conn_expectation(words: list[str], played: Played) -> str:
    """why the events do not meet an expect line of the form <client> conn "<text>"... (for each connection the
    server's accepting answers to the client named, an event holds conn= with its identifier and every text), or ""
    when they do"""
    if len(words) < 4 or not all(w.startswith('"') for w in words[3:]):  # noqa: PLR2004
        return "not a form of expect line"
    cids = sorted({m[1] for c, t in played.sent if c == words[1] and (m := CID.match(t))})
    if not cids:
        return "the server accepted no KPNP connection of the client"
    texts = [unquote(w) for w in words[3:]]
    missing = [c for c in cids if not any(f"conn={c}" in e and all(t in e for t in texts) for e in played.events)]
    return f"no such log event for conn {','.join(missing)}" if missing else ""


def text_expectation_line(words: list[str], played: Played) -> str:
    """why the play does not meet an expect line that names texts (words, see expectation), or "" when it does"""
    quoted = all(w.startswith('"') for w in words[2:])
    if len(words) >= 3 and words[1] in ("con", "nocon", "log", "nolog") and quoted:  # noqa: PLR2004
        lines = played.console if words[1].endswith("con") else played.events
        return lines_expectation(words[1], lines, [unquote(w) for w in words[2:]])
    if words[1] == "log_count":
        return count_events_expectation(words, played.events)
    return kpnp_expectation_line(words, played)


# the forms of expect on the server's file list, by the word after expect
FILE_FORMS = ("file", "no_file", "file_count", "file_order")

# the forms of expect with a function of their own, by the word that names them (the second, or the first for ge_*)
FORMS: dict[str, Callable[[list[str], Played], str]] = {
    "got": out_expectation,
    "nogot": out_expectation,
    "ge_count": trace_expectation,
    "ge_levels": trace_expectation,
    "status_ping": status_expectation,
    "status_rtt": status_expectation,
    "kpnp_ticks": ticks_expectation,
    "kpnp_reach": reach_expectation,
}


def form_check(words: list[str]) -> Callable[[list[str], Played], str] | None:
    """the function of an expect line's form that has one: a form on the server's file list by the word after expect,
    the others by the word after the client's number, or the first (FORMS)"""
    if words[1] in FILE_FORMS:
        return files_expectation
    if len(words) >= 4:  # noqa: PLR2004
        return FORMS.get(words[2] if words[2] in FORMS else words[1])
    return None


def expectation(line: str, played: Played) -> str:
    """why the play does not meet the expect line, or "" when it does. The forms: "expect <client> <state> at <time>"
    (the server's record of the scripted client is in that state at that time; free when it has none), "expect
    <client> sent "<text>"" (a connectionless datagram to the client starts with text), "expect <client> repeated
    "<text>"" (more than one does, and they are all the same: an answer sent again), "expect <client> kpnp
    "<text>"" (a KPNP client's library told it something that starts with text: a kpnp line), "expect <client> nokpnp
    "<text>"" (none did), "expect <client> kpnp_count "<text>" <n>" (exactly n kpnp lines start with text), "expect
    <client> kpnp_order "<text>"..." (kpnp lines start with each text, in that order), "expect <client> kpnp_ticks
    <n>" (each snapshot the client read is of the tick n after the one before), "expect <client> kpnp_holds "<text>""
    (a kpnp line holds text anywhere), "expect <client> kpnp_reach <entity>
    <x>" (a snapshot the client read lists the entity at an x of at least x units), "expect con "<text>"..." (a
    console line holds every text), "expect nocon "<text>"..." (none does), "expect log "<text>"..." and "expect
    nolog "<text>"..." (the same of the events of the structured log, from the event's name on: the server's
    kpnp.closed is there and never on the console), "expect log_count <n> "<text>"..." (exactly n events hold every
    text), "expect <client> conn "<text>"..." (for each KPNP connection the server accepted for the client, by the cid=
    of its answers, an event holds conn= with that identifier and every text), the strings as the log writes them;
    "expect <client> gaps" (the client is not held to the datagram in every ten frames, see unsent), "expect
    <client> suppressed" (a cl line of the client has suppress above 0) and "expect <client> rate <rate> at <time>"
    (the server's rate for the scripted client at that time); and the forms "expect <client> sent_ends
    "<text>"" (a connectionless datagram to the client ends with text), "expect <client> nosent "<text>"" (none starts
    with it), "expect <client> got "<text>"" and "expect <client> nogot "<text>"" (a datagram of the protocol 32
    client's connection holds the bytes, or none does), "expect ge_count <n> "<text>"..." (exactly n calls into
    the game hold every text of the game-interface trace), "expect ge_levels <n> <first> <last> "<text>"..." (the same
    from the first to the last level the game started, a level being the calls from a SpawnEntities to the next),
    "expect <client> status_ping "<name>" <least> <most>" and "expect <client> status_rtt "<name>" <within>" (the last
    status reply to the client lists the player with a ping in that range, or within that many milliseconds of the
    rtt_smoothed_us its kpnp.closed event gives), and on the server's file list (the log's file lines) "expect file
    "<text>"..." (a line holds every text), "expect no_file "<text>"..." (none does), "expect file_count <n>
    "<text>"..." (exactly n do) and "expect file_order "<text>"..." (lines hold each text, in that order)"""
    words = cldiff.split_quoted(line)
    if len(words) >= 4 and words[2] == "conn":  # noqa: PLR2004
        return conn_expectation(words, played)
    if len(words) >= 3 and (check := form_check(words)):  # noqa: PLR2004
        return check(words, played)
    if len(words) == 3 and words[2] == "gaps":  # noqa: PLR2004
        return ""
    if len(words) == 3 and words[2] == "suppressed":  # noqa: PLR2004
        return "" if words[1] in played.clients.suppressed else "no frame was suppressed"
    rate = len(words) == 6 and words[2] == "rate"  # noqa: PLR2004
    if (len(words) == 5 or rate) and words[-2] == "at" and words[-1].isdigit():  # noqa: PLR2004
        t = int(words[-1])
        clients = played.clients
        found = clients.rates_at(t).get(words[1], "none") if rate else clients.at(t).get(words[1], "free")
        return "" if found == words[-3] else f"it is {found}"
    return text_expectation_line(words, played)


def expectations(scenario: Path, log: Path) -> list[str]:
    """the scenario's expect lines (see expectation) that the play does not meet, and the scripted KPNP clients that
    were never accepted"""
    lines = log.read_text(encoding="latin-1").splitlines()
    played = Played(
        read_clients(log),
        [(w[2], unquote(w[3])) for w in map(cldiff.split_quoted, (x for x in lines if x.startswith("oob out ")))],
        [unquote(x[4:]) for x in lines if x.startswith("con ")],
        [(w[1], unquote(w[2])) for w in map(cldiff.split_quoted, (x for x in lines if x.startswith("kpnp ")))],
        log_events(log.parent / "home"),
        [(m[1], bytes.fromhex(m[2])) for x in lines if (m := OUT_LINE.match(x))],
        [x for x in lines if x.startswith("ge ")],
        [x for x in lines if x.startswith("file ")],
    )
    expects = [x for x in scenario.read_text().splitlines() if x.startswith("expect ")]
    failed = [f"{x}: {why}" for x in expects if (why := expectation(x, played))]
    return failed + [f"client {n}: {why}" for n, why in unaccepted_kpnp(scenario, played.kpnp).items()]


def unaccepted_kpnp(scenario: Path, kpnp: list[tuple[str, str]]) -> dict[str, str]:
    """the scripted clients with the option kpnp whose library never took the server's answer (no kpnp line
    "accepted"), by number: such a client plays the scenario's moves over protocol 32 all the same. A scenario in which
    the client is never accepted says so: expect <client> nokpnp "accepted"."""
    lines = [x.split() for x in scenario.read_text().splitlines()]
    asked = [w[1] for w in lines if w[:1] == ["client"] and "kpnp" in w[7:]]
    never = {w[1] for w in lines if len(w) == 4 and w[0] == "expect" and w[2:] == ["nokpnp", '"accepted"']}  # noqa: PLR2004
    accepted = {c for c, t in kpnp if t.startswith("accepted")}
    return {n: "has the option kpnp and was not accepted as a KPNP client" for n in asked if n not in accepted | never}


def exempt_clients(scenario: Path) -> set[str]:
    """the scripted clients the scenario's "expect N gaps" lines exempt from unsent"""
    lines = (x.split() for x in scenario.read_text().splitlines() if x.startswith("expect "))
    return {w[1] for w in lines if len(w) == 3 and w[2] == "gaps"}  # noqa: PLR2004


def unsent(log: cldiff.Log, exempt: set[str]) -> list[str]:
    """the scripted clients, but those in exempt, that were in the game for ten server frames and were sent no datagram
    in them (a protocol 32 client's "out" line, a KPNP client's "kout" line)"""
    clients, spawned, failed = Clients(), list[set[str]](), list[str]()
    for g in log.groups:
        for line in g.state:
            clients.apply(line, 0)
        spawned.append({c for c, s in clients.states().items() if s == "spawned"})
    for i in range(0, len(log.groups) - cldiff.BLOCK + 1, cldiff.BLOCK):
        block = log.groups[i : i + cldiff.BLOCK]
        sent = {cldiff.wire_client(x) for g in block for x in g.wire if x.startswith(("out ", "kout "))}
        failed.extend(
            f"client {c} was sent nothing in frames {block[0].frame}..{block[-1].frame}"
            for c in sorted(set.intersection(*spawned[i : i + cldiff.BLOCK]) - sent - exempt)
        )
    return failed


# ---- the hash files ----


def hash_lines(log: cldiff.Log) -> dict[str, str]:
    """a play's handshake, wire, state and trace lines"""
    h = cldiff.server_hashes(log)
    lines: dict[str, str] = {}
    shakes = [x.split() for g in log.groups for x in g.state if x.startswith("hs ")]
    if shakes:
        packets = ",".join(f"{w[1]}:{w[2].removeprefix('packets=')}" for w in shakes)
        data = ",".join(f"{w[1]}:{w[3].removeprefix('data=')}" for w in shakes)
        lines["handshake"] = f"handshake packets={packets} data={data}"
    return lines | {
        "wire": f"wire clients={h['clients']} ticks={h['ticks']} all={h['all']} per={h['per']} "
        f"blocks={h['wire_blocks']}",
        "state": f"state ticks={h['ticks']} q={h['q']} ev={h['ev']} blocks={h['state_blocks']}",
        "trace": f"trace ticks={h['ticks']} calls={h['calls']} ge={h['ge']} gi={h['gi']} blocks={h['game_blocks']}",
    }


def line_key(line: str) -> str:
    """what a hash file line is found by: its first word, and for a file line the path after it too"""
    words = line.split()
    return " ".join(words[:2]) if words[0] == "file" else words[0]


def written_files(scenario: Path, out: Path, folders: list[str]) -> tuple[dict[str, str], str]:
    """the files the scenario's file lines name, by path, with the 16 hex digits of the SHA-256 of their bytes, read
    from the home folders of the plays in out; and why not, when a file is missing from a play or differs between
    them"""
    paths = [x.split(None, 1)[1] for x in scenario.read_text().splitlines() if x.startswith("file ")]
    found: dict[str, str] = {}
    for path in paths:
        sums = set()
        for folder in folders:
            f = out / folder / "home" / ".kingpin" / "main" / path
            if not f.is_file():
                return {}, f"the file {path} is missing from the play {folder}"
            sums.add(hashlib.sha256(f.read_bytes()).hexdigest()[:16])
        if len(sums) != 1:
            return {}, f"the file {path} differs between plays"
        found[path] = sums.pop()
    return found, ""


def check_hashes(name: str, log: cldiff.Log, hashes: play.Hashes, files: dict[str, str], *, trace: bool = True) -> str:
    """checks (or blesses) a play's log and the files it wrote against the scenario's hash file, without its trace line
    when trace is false (the trace holds the sizes of the game's edicts and clients, which follow the pointer size, so
    a play on another architecture than the blessing's gives another); returns "ok" or a failure"""
    unchecked = {"reference"} if trace else {"reference", "trace"}
    path = hashes.folder / f"{name}.svhash"
    old = path.read_text().splitlines() if path.is_file() else []
    if old and old[0] != SVHASH:
        return f"{path} is not a {SVHASH} file"
    held = {line_key(x): x for x in old[1:]}
    new = {"scenario": scenario_line(name), "content": "content generated", "game": "game stub"}
    new["reference"] = held.get("reference", play.reference_line(log.host))
    new["set"] = f"set profile={PROFILE} wake=any"
    new.update(hash_lines(log))
    new.update({f"file {p}": f"file {p} sha256={h}" for p, h in files.items()})
    if hashes.bless:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("\n".join([SVHASH, *new.values()]) + "\n")
        return "ok"
    if not old:
        return f"no hash file {path} (bless it with --bless)"
    for key, line in new.items():
        if key not in unchecked and held.get(key) != line:
            return f"{key} differs: {held.get(key)} in the hash file, {line} now" + play.first_block(
                held.get(key, ""), line
            )
    for key in held.keys() - new.keys() - unchecked:
        return f"the hash file has a line {held[key]} that this play does not give"
    return "ok"


# ---- checking a scenario ----


def hash_note(a: argparse.Namespace, hashes: play.Hashes | None) -> str:
    """what a scenario's ok line says of its hashes: blessed, or checked without the trace line"""
    if hashes and hashes.bless:
        return " (blessed)"
    return " (the trace hash not compared)" if hashes and a.no_trace_hash else ""


def check_scenario(a: argparse.Namespace, name: str, out: Path, hashes: play.Hashes | None) -> str:
    """plays the scenario twice under --wake every and once under --wake events, each in a new home folder, and once
    more under --wake every without the game-interface trace: every play must end without an error and meet the
    scenario's expect lines, the plays must write the same bytes in each file of the scenario's file lines, the two
    plays under the same schedule must give the same log, each client in the game must be sent a datagram in every ten
    server frames, the two schedules must give the same hashes, the play without the trace must give the same wire and
    state hashes as with it and hold no trace line, and the hashes (and the files') must be the hash file's. Returns
    "ok" or "fail"."""
    scenario = write_scenario(name, out)
    plays = {"play1": WAKES[0], "play2": WAKES[0], "events": WAKES[1], "untraced": WAKES[0]}
    times = []
    for folder, wake in plays.items():
        code, seconds = play_scenario(
            a.kphost,
            a.game,
            scenario,
            wake,
            out / folder,
            trace=folder != "untraced",
            library=a.game_library,
            settings=a.set,
            drop=a.drop_kpnp,
        )
        times.append(seconds)
        failed = [] if code else [x for x in (play.wall_clock_problem(out / folder / "svrec.txt"),) if x]
        failed += expectations(scenario, out / folder / "svrec.txt") if not code else []
        if code or failed:
            what = f"ended with {code} (see {out / folder / 'console.log'})" if code else "; ".join(failed)
            print(f"{name}: FAIL: the play {folder} (--wake {wake}) {what}")
            return "fail"
    if (out / "play1" / "svrec.txt").read_bytes() != (out / "play2" / "svrec.txt").read_bytes():
        print(f"{name}: FAIL: the two plays give different logs ({out / 'play1'}, {out / 'play2'})")
        lines: list[str] = []
        both = [cldiff.read_log(out / p / "svrec.txt") for p in ("play1", "play2")]
        cldiff.report(both[0], both[1], [], 10, lines)
        print("\n".join("  " + x for x in lines))
        return "fail"
    logs = {
        wake: cldiff.read_log(out / folder / "svrec.txt")
        for folder, wake in plays.items()
        if folder in ("play1", "events")
    }
    untraced = hash_lines(cldiff.read_log(out / "untraced" / "svrec.txt"))
    versions = {logged_version(log) for log in logs.values()}
    failed = [] if versions == {release_version()} else [f"the logs' version is {versions}, not {release_version()}"]
    files, why = written_files(scenario, out, list(plays))
    failed += [why] if why else []
    failed += unsent(logs[WAKES[0]], exempt_clients(scenario))
    if hash_lines(logs[WAKES[0]]) != hash_lines(logs[WAKES[1]]):
        failed.append("the wake schedules give different hashes (svplay.py wakes shows the difference)")
    if {k: v for k, v in untraced.items() if k != "trace"} != {
        k: v for k, v in hash_lines(logs[WAKES[0]]).items() if k != "trace"
    }:
        failed.append(
            "the trace changes the wire or the state (svplay.py hashes on the play1 and untraced logs shows the "
            "difference)"
        )
    if " calls=0 " not in untraced["trace"]:
        failed.append("the play without the trace holds trace lines")
    if failed:
        print(f"{name}: FAIL: {'; '.join(failed)}")
        return "fail"
    result = check_hashes(name, logs[WAKES[0]], hashes, files, trace=not a.no_trace_hash) if hashes else "ok"
    if result != "ok":
        print(f"{name}: FAIL: {result}")
        print(f"  svplay.py explain --kphost KPHOST --game DIR --scenario {name} --hashes {a.hashes} --out DIR")
        return "fail"
    took = f"{max(times):.2f} s"
    if a.max_seconds and max(times) > a.max_seconds:
        print(f"{name}: FAIL: a play took {took}, more than {a.max_seconds} s")
        return "fail"
    print(
        f"{name}: ok{hash_note(a, hashes)}: played twice and once under each wake schedule and once without the trace, "
        f"{logs[WAKES[0]].frames} frames, same log, the same hashes under both schedules and without the trace, "
        f"{took} at most"
    )
    return "ok"


def chosen(only: str) -> list[str] | None:
    """the scenarios of --only, separated by commas (all without it); None when one is unknown"""
    names = only.split(",") if only else list(svscenes.SCENARIOS)
    unknown = [n for n in names if n not in svscenes.SCENARIOS]
    if unknown:
        print(f"no such scenario: {' '.join(unknown)}")
        return None
    return names


def cmd_scenarios(a: argparse.Namespace) -> int:
    """checks the server scenarios (all, or those of --only); with --explain, a failed one is explained at once"""
    names = chosen(a.only)
    if names is None:
        return 2
    if a.drop_kpnp and a.bless:
        print("--drop-kpnp plays against the hash files as they are: it cannot bless them")
        return 2
    if a.bless and a.no_trace_hash:
        print("--bless with --no-trace-hash would write hash files without the trace line")
        return 2
    a.kphost = str(Path(a.kphost).resolve())  # it runs from the game folder
    a.game_library = str(Path(a.game_library).resolve()) if a.game_library else ""
    out = Path(a.out)
    hashes = play.Hashes(Path(a.hashes), generated=True, bless=a.bless) if a.hashes else None
    failed = []
    for name in names:
        shutil.rmtree(out / name, ignore_errors=True)
        if check_scenario(a, name, out / name, hashes) == "fail":
            failed.append(name)
            if a.explain and hashes and (hashes.folder / f"{name}.svhash").is_file():
                explain_scenario(a, name, WAKES[0], out / "explain" / name)
    print(
        f"{len(names) - len(failed)} of {len(names)} scenarios passed"
        + (f"; failed: {' '.join(failed)}" if failed else "")
    )
    return 1 if failed else 0


def explain_scenario(
    a: argparse.Namespace,
    name: str,
    wake: str,
    out: Path,
    *,
    commit: str = "",
    rules: str = "",
    normalise: bool = False,
) -> str:
    """the field diff of a scenario against kphost at its hash file's commit (or the given one), of the logs as they
    are or normalised (cldiff.normalised), printed and written to <out>.txt; the verdict"""
    out.mkdir(parents=True, exist_ok=True)
    scenario = write_scenario(name, out)
    lines, verdict = play.explain(
        a.kphost,
        Path(a.hashes) / f"{name}.svhash",
        out=out,
        cache=Path(a.out) / "cache",
        commit=commit,
        rules=cldiff.read_rules(Path(rules)) if rules else [],
        limit=a.limit,
        play=lambda exe, folder: play_scenario(exe, a.game, scenario, wake, folder)[0],
        log="svrec.txt",
        prepare=cldiff.normalised if normalise else None,
    )
    text = "\n".join([f"scenario {name} (--wake {wake}{', normalised' if normalise else ''})", *lines]) + "\n"
    out.with_suffix(".txt").write_text(text)
    print(text, end="")
    return verdict


def cmd_explain(a: argparse.Namespace) -> int:
    """plays a scenario in kphost built at the commit its hash file was last changed in and in the given kphost, and
    compares the two server logs field by field"""
    if a.scenario not in svscenes.SCENARIOS:
        print(f"no such scenario: {a.scenario}")
        return 2
    a.kphost = str(Path(a.kphost).resolve())
    verdict = explain_scenario(
        a, a.scenario, a.wake, Path(a.out), commit=a.commit, rules=a.rules, normalise=a.normalise
    )
    return 0 if verdict in ("SAME", "TINY", "EXPECTED") else 1


def cmd_wakes(a: argparse.Namespace) -> int:
    """plays each scenario (all, or those of --only) under both wake schedules and compares the two server logs field
    by field: what depends on how often the server wakes"""
    names = chosen(a.only)
    if names is None:
        return 2
    a.kphost = str(Path(a.kphost).resolve())
    same = True
    for name in names:
        out = Path(a.out) / name
        shutil.rmtree(out, ignore_errors=True)
        scenario = write_scenario(name, out)
        for wake in WAKES:
            code, _ = play_scenario(a.kphost, a.game, scenario, wake, out / wake)
            if code:
                print(f"{name}: --wake {wake} ended with {code} (see {out / wake / 'console.log'})")
                return 1
        lines = [f"scenario {name}: A --wake {WAKES[0]}, B --wake {WAKES[1]}"]
        logs = [cldiff.read_log(out / w / "svrec.txt") for w in WAKES]
        verdict = cldiff.report(logs[0], logs[1], [], a.limit, lines)
        same = same and verdict == "SAME"
        print("\n".join(lines) + "\n")
    return 0 if same else 1


def cmd_hashes(a: argparse.Namespace) -> int:
    """prints the wire, state and trace lines of server logs, of the logs as they are or normalised
    (cldiff.normalised)"""
    for path in a.logs:
        log = cldiff.read_log(Path(path))
        for line in hash_lines(cldiff.normalised(log) if a.normalise else log).values():
            print(f"{path}: {line}")
    return 0


def cmd_scenario(a: argparse.Namespace) -> int:
    """prints a scenario's files, or with --names the scenarios' names"""
    if a.names:
        print("\n".join(svscenes.SCENARIOS))
        return 0
    if a.name not in svscenes.SCENARIOS:
        print(f"no such scenario: {a.name}")
        return 2
    for file, text in svscenes.SCENARIOS[a.name]().files(a.name).items():
        print(f"==> {file}\n{text}", end="")
    return 0


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    sc = sub.add_parser("scenarios", help="check the server scenarios")
    ex = sub.add_parser("explain", help="compare a scenario's play at its hash file's commit with this kphost")
    wk = sub.add_parser("wakes", help="compare each scenario's plays under the two wake schedules")
    for s in (sc, ex, wk):
        s.add_argument("--kphost", required=True)
        s.add_argument("--game", required=True, help="the generated game folder (with main/)")
        s.add_argument("--out", required=True, help="where the plays' files go")
        s.add_argument("--limit", type=int, default=20, help="differences shown of each kind")
    for s in (sc, wk):
        s.add_argument("--only", default="", help="the scenarios to play, separated by commas (default: all)")
    sc.add_argument("--hashes", default="", help="the folder of the hash files (none: no hashes are checked)")
    sc.add_argument("--bless", action="store_true", help="write the hash files")
    sc.add_argument("--explain", action="store_true", help="explain a failed scenario (svplay.py explain) at once")
    sc.add_argument("--max-seconds", type=float, default=0, help="fail a scenario a play of which takes longer")
    sc.add_argument("--game-library", default="", help="the game library to play in place of the stub game")
    sc.add_argument(
        "--set",
        nargs=2,
        action="append",
        default=[],
        metavar=("NAME", "VALUE"),
        help="a setting for the server's command line, after the server profile (may be given more than once)",
    )
    sc.add_argument(
        "--drop-kpnp",
        action="store_true",
        help="leave the key kpnp out of the plays' logs, which a status reply holds with --set sv_kpnp 1",
    )
    sc.add_argument(
        "--no-trace-hash",
        action="store_true",
        help="leave the hash files' trace line out of the check (a play on another architecture than the blessing's)",
    )
    sc.set_defaults(run=cmd_scenarios)
    ex.add_argument("--scenario", required=True, help="the scenario's name (svscenes.py)")
    ex.add_argument("--hashes", required=True, help="the folder of its hash file")
    ex.add_argument("--wake", choices=WAKES, default=WAKES[0], help="the wake schedule both plays use")
    ex.add_argument("--commit", default="", help="the reference (default: the last commit of the hash file)")
    ex.add_argument("--rules", default="", help="the intended differences (cldiff.py)")
    ex.set_defaults(run=cmd_explain)
    hs = sub.add_parser("hashes", help="print the wire and state lines of server logs")
    hs.add_argument("logs", nargs="+")
    hs.set_defaults(run=cmd_hashes)
    for s in (ex, hs):
        s.add_argument("--normalise", action="store_true", help="challenges and spawn counts as symbols (cldiff.py)")
    wk.set_defaults(run=cmd_wakes)
    so = sub.add_parser("scenario", help="print a scenario's files")
    so.add_argument("name", nargs="?", default="")
    so.add_argument("--names", action="store_true", help="print the scenarios' names instead")
    so.set_defaults(run=cmd_scenario)
    a = p.parse_args()
    code: int = a.run(a)
    return code


if __name__ == "__main__":
    sys.exit(main())
