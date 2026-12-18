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
"""cm_nomap.py: the collision queries in an engine that has never loaded a map (its own group, so that nothing has run
before it in the program): the box hull is built where the map's arrays are still empty, and a trace and a point have no
map to meet. Only the queries that need no map's variables are asked (the area queries read a variable the first load
makes)."""

from collections.abc import Iterator

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_trace import trace
from loaders.formats import bsp
from loaders.formats import cmquery as q


def cases() -> Iterator[Case]:
    yield ctrace(
        "cm.nm.never_loaded",
        "CM-NM-2",
        "before any map: the head node of a box is node 0 (there are no nodes), a trace has fraction 1 and the end "
        "point "
        "zero, a point has no contents",
        bsp.minimal(),
        [
            Query(q.box((-16, -16, -16), (16, 16, 16)), {"head": "0"}),
            Query(trace((0, 0, 0), (64, 0, 0), head="0"), q.nohit((0, 0, 0))),
            Query(trace((0, 0, 0), (64, 0, 0), head="box"), q.nohit((0, 0, 0))),
            Query(q.point((0, 0, 0), head="0"), {"ct": "0"}),
        ],
        load=False,
    )
