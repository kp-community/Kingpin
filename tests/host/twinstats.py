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


def read_events(play: Path) -> list[Event]:
    """the events of the structured log a play left in its home folder: each one's name and its keys"""
    found = sorted((play / "home").rglob(LOG))
    lines = found[0].read_text(errors="replace").splitlines() if found else []
    events = []
    for line in lines:
        if " ev=" not in line:
            continue
        keys = dict(w.split("=", 1) for w in cldiff.split_quoted(line) if "=" in w)
        events.append((keys.pop("ev"), keys))
    return events


def client_closed(kpnp: bool) -> Pick:  # noqa: FBT001
    """the client's close lines of the protocol: those with its counts"""
    if kpnp:
        return lambda ev, k: ev == "kpnp.closed" and "server" in k
    return lambda ev, k: ev == "client.disconnect" and k.get("protocol") == "32" and "bytes_sent" in k


def server_closed(kpnp: bool) -> Pick:  # noqa: FBT001
    """the server's close lines of the protocol"""
    if kpnp:
        return lambda ev, k: ev == "kpnp.closed" and "client" in k
    return lambda ev, k: ev == "client.closed" and k.get("protocol") == "32"


def windows(ev: str, _: dict[str, str]) -> bool:
    return ev == "perf.window"


def total(events: list[Event], pick: Pick, key: str, scale: float = 1.0) -> float | None:
    """the sum of a key over the events picked; None when no event has it"""
    values = [float(k[key]) * scale for ev, k in events if pick(ev, k) and key in k]
    return sum(values) if values else None


def last(events: list[Event], pick: Pick, key: str, scale: float = 1.0) -> float | None:
    """a key of the last event picked that has it; None when none has"""
    values = [float(k[key]) * scale for ev, k in events if pick(ev, k) and key in k]
    return values[-1] if values else None


def numbers(events: list[Event], *, kpnp: bool) -> list[tuple[str, float | None]]:
    """one play's rows: the client's view of the connection's traffic, the frames or snapshots it read, the server's
    time sending to it (its close line's, and its protocol's in the perf windows, with their seconds), and the round
    trip (protocol 32: the server's ping; KPNP: the client's smoothed round trip)"""
    cl, sv = client_closed(kpnp), server_closed(kpnp)
    send = "send_kpnp_ms" if kpnp else "send_p32_ms"
    return [
        ("bytes to the server", total(events, cl, "bytes_sent")),
        ("bytes from the server", total(events, cl, "bytes_received")),
        ("datagrams to the server", total(events, cl, "datagrams_sent")),
        ("datagrams from the server", total(events, cl, "datagrams_received")),
        ("frames received", total(events, cl, "snaps_received" if kpnp else "frames_received")),
        ("server send ms (close line)", total(events, sv, "send_ms")),
        ("server send ms (windows)", total(events, windows, send)),
        ("window seconds", total(events, windows, "seconds")),
        (
            "round trip ms",
            last(events, cl, "rtt_smoothed_us", 0.001) if kpnp else last(events, sv, "ping_ms"),
        ),
        ("connection seconds", total(events, cl, "seconds")),
    ]


def cell(value: float | None) -> str:
    if value is None:
        return "-"
    return f"{value:.0f}" if value.is_integer() else f"{value:.2f}"


def table(name: str, twin: Path, kpnp: Path) -> list[str]:
    """the comparison of a scene's two plays, one row a number: protocol 32 (the twin), KPNP, and KPNP's share"""
    rows = zip(numbers(read_events(twin), kpnp=False), numbers(read_events(kpnp), kpnp=True), strict=True)
    out = [
        f"{name}: protocol 32 (the twin) and KPNP, reported, not checked ('-': not in the log)",
        f"  {'':28} {'protocol 32':>12} {'KPNP':>12} {'KPNP/32':>8}",
    ]
    for (label, a), (_, b) in rows:
        ratio = f"{b / a:.2f}" if a and b is not None else "-"
        out.append(f"  {label:28} {cell(a):>12} {cell(b):>12} {ratio:>8}")
    return out


def report(name: str, folder: Path, kpnp: Path, twin: Path) -> list[str]:
    """the comparison of the scene's KPNP play with its twin: written to the scene's output folder and returned"""
    lines = table(name, twin, kpnp)
    (folder / TABLE).write_text("\n".join(lines) + "\n")
    return lines
