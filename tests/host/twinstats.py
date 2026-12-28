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
"""twinstats.py: what a KPNP scene's play and its protocol 32 twin carried and cost, side by side, from the events of
their structured logs (last-run.log): the client's close line (client.disconnect over protocol 32, kpnp.closed over
KPNP), the server's (client.closed, kpnp.closed) and the server's perf.window lines. The numbers are reported, never
checked: a difference between the protocols is information, not a failure."""

from collections.abc import Callable
from pathlib import Path

import cldiff

LOG = "last-run.log"
TABLE = "twinstats.txt"  # written into the scene's output folder

Event = tuple[str, dict[str, str]]
Pick = Callable[[str, dict[str, str]], bool]
Row = tuple[str, float | None, bool]  # the row's name, its value, and whether the two plays' values make a ratio


def log_lines(home: Path) -> list[str] | None:
    """the event lines of the structured log a play left in its home folder (the one reader of last-run.log), or None
    when it left none"""
    found = sorted(home.rglob(LOG))
    if not found:
        return None
    return [x for x in found[0].read_text(errors="replace").splitlines() if " ev=" in x]


def read_events(play: Path) -> list[Event]:
    """the events of the structured log a play left in its home folder: each one's name and its keys"""
    return events_in(play / "home")


def events_in(folder: Path) -> list[Event]:
    """the events of the structured log in folder or below it: each one's name and its keys"""
    events = []
    for line in log_lines(folder) or []:
        keys = dict(w.split("=", 1) for w in cldiff.split_quoted(line) if "=" in w)
        if "ev" in keys:  # (not a line with " ev=" only inside a quoted value)
            events.append((keys.pop("ev"), keys))
    return events


def client_closed(*, kpnp: bool) -> Pick:
    """the client's close lines of the protocol: those with its counts"""
    if kpnp:
        return lambda ev, k: ev == "kpnp.closed" and "server" in k
    return lambda ev, k: ev == "client.disconnect" and k.get("protocol") == "32" and "bytes_sent" in k


def server_closed(*, kpnp: bool) -> Pick:
    """the server's close lines of the protocol"""
    if kpnp:
        return lambda ev, k: ev == "kpnp.closed" and "client" in k
    return lambda ev, k: ev == "client.closed" and k.get("protocol") == "32"


def disconnects(ev: str, k: dict[str, str]) -> bool:
    """the client's client.disconnect lines with the frames it took in, on either protocol"""
    return ev == "client.disconnect" and "frames_received" in k


def windows(ev: str, _: dict[str, str]) -> bool:
    return ev == "perf.window"


def values(events: list[Event], pick: Pick, key: str, scale: float) -> list[float]:
    """a key's values in the events picked, as numbers (a value that is not one is left out)"""
    out = []
    for ev, k in events:
        if pick(ev, k) and key in k:
            try:
                out.append(float(k[key]) * scale)
            except ValueError:
                continue
    return out


def total(events: list[Event], pick: Pick, key: str, scale: float = 1.0) -> float | None:
    """the sum of a key over the events picked; None when no event has it"""
    found = values(events, pick, key, scale)
    return sum(found) if found else None


def last(events: list[Event], pick: Pick, key: str, scale: float = 1.0) -> float | None:
    """a key of the last event picked that has it; None when none has"""
    found = values(events, pick, key, scale)
    return found[-1] if found else None


def per(a: float | None, b: float | None) -> float | None:
    return a / b if a is not None and b else None


def numbers(events: list[Event], *, kpnp: bool) -> list[Row]:
    """one play's rows: the client's view of the connection's traffic and the frames it took in, the server's time
    sending to it (its close line's, which leaves out KPNP's tick, shared by all connections; its protocol's in the
    perf windows, the tick included, with their seconds and the two divided), and the server's round trip (protocol 32:
    its ping, from a frame to the command that acknowledges it; KPNP: the transport's smoothed round trip)"""
    cl, sv = client_closed(kpnp=kpnp), server_closed(kpnp=kpnp)
    send = total(events, windows, "send_kpnp_sum_ms" if kpnp else "send_p32_sum_ms")
    seconds = total(events, windows, "seconds")
    return [
        ("bytes to the server", total(events, cl, "bytes_sent"), True),
        ("bytes from the server", total(events, cl, "bytes_received"), True),
        ("datagrams to the server", total(events, cl, "datagrams_sent"), True),
        ("datagrams from the server", total(events, cl, "datagrams_received"), True),
        ("frames taken in", total(events, disconnects, "frames_received"), True),
        ("server send ms (close line; KPNP: without the tick)", total(events, sv, "send_ms"), False),
        ("server send ms (windows)", send, False),
        ("window seconds", seconds, False),
        ("server send ms per window second", per(send, seconds), True),
        (
            "round trip ms (server's: 32 the ping, KPNP the transport's)",
            last(events, sv, "rtt_smoothed_us", 0.001) if kpnp else last(events, sv, "ping_ms"),
            False,
        ),
        ("connection seconds", total(events, cl, "seconds"), False),
        # KPNP's own counts (a protocol 32 close line has none: '-'), which say how much was held back
        ("snapshots sent (server)", total(events, sv, "snaps_sent"), False),
        ("snapshots dropped (server)", total(events, sv, "snaps_dropped"), False),
        ("paced ms (server)", total(events, sv, "paced_ms"), False),
        ("window stalled ms (server)", total(events, sv, "window_stalled_ms"), False),
        ("snapshots missed (client)", total(events, cl, "snaps_missed"), False),
    ]


def cell(value: float | None) -> str:
    if value is None:
        return "-"
    return f"{value:.0f}" if value.is_integer() else f"{value:.2f}"


def table(name: str, twin: Path, kpnp: Path) -> list[str]:
    """the comparison of a scene's two plays, one row a number: protocol 32 (the twin), KPNP, and KPNP's share where
    the two values compare"""
    rows = list(zip(numbers(read_events(twin), kpnp=False), numbers(read_events(kpnp), kpnp=True), strict=True))
    width = max(len(label) for (label, _, _), _ in rows)
    out = [
        f"{name}: protocol 32 (the twin) and KPNP, reported, not checked ('-': not in the log, or no ratio)",
        f"  {'':{width}} {'protocol 32':>12} {'KPNP':>12} {'KPNP/32':>8}",
    ]
    for (label, a, ratio_wanted), (_, b, _) in rows:
        ratio = f"{b / a:.2f}" if ratio_wanted and a and b is not None else "-"
        out.append(f"  {label:{width}} {cell(a):>12} {cell(b):>12} {ratio:>8}")
    return out


def report(name: str, folder: Path, kpnp: Path, twin: Path) -> list[str]:
    """the comparison of the scene's KPNP play with its twin: written to the scene's output folder and returned"""
    lines = table(name, twin, kpnp)
    (folder / TABLE).write_text("\n".join(lines) + "\n")
    return lines
