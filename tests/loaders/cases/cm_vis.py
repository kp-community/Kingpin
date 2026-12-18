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
"""cm_vis.py: the clusters' visibility rows (CM_ClusterPVS and CM_ClusterPHS, CM_HeadnodeVisible), the clusters and
areas of leaves, the inline models, the counts and the surface table. The maps are the room (formats/cmworld.py) and
the cmv_* maps: a row of leaves, leaf 2 + k in cluster k, with the visibility lump the case gives, in the lump's own
bytes. A row is written as hex (its first and last 16 bytes and a digest when it is over 64 bytes, as cmquery.c
writes it)."""

import hashlib
from collections.abc import Iterator, Sequence

from loaders.cases import Case, Query, ctrace
from loaders.cases.cm_trace import room_case
from loaders.formats import bsp
from loaders.formats import cmquery as q
from loaders.formats import cmworld as w


def lump(clusters: int, rows: Sequence[tuple[int, int]], data: bytes) -> bytes:
    """a visibility lump of `clusters` clusters: cluster k has its PVS row at rows[k][0] and its PHS row at rows[k][1]
    (offsets into `data`, which follows the table of offsets)"""
    table = 4 + 8 * clusters
    return bsp.visibility(clusters, data=data, offsets=[(table + p, table + h) for p, h in rows])


def hexrow(data: bytes) -> str:
    return data.hex()


# nine clusters (a row of two bytes), the rows and runs of VIS-3 to VIS-5 and VIS-8, in one lump
ROWS = [
    bytes.fromhex("aaff"),  # 0: literal bytes, the second with bits of clusters that do not exist
    bytes.fromhex("1122"),  # 0's PHS
    bytes.fromhex("0000ccdd"),  # 1: a run of 0 zeros, then two bytes
    bytes.fromhex("0001ee"),  # 2: a run of one zero byte, then ee
    bytes.fromhex("0002"),  # 3: a run of two (the whole row)
    bytes.fromhex("0005"),  # 4: a run of five, cut at the row's end
    bytes.fromhex("3344"),  # the PHS of 1 to 8
    bytes.fromhex("7788"),  # 7 and 8
    bytes.fromhex("aa"),  # 5: the byte before the lump's last
    bytes.fromhex("00"),  # the lump's last byte: 5 reads aa and then it, 6 reads it alone
]


def nine() -> tuple[bsp.Bsp, dict[str, int]]:
    offsets = [0]
    for row in ROWS:
        offsets.append(offsets[-1] + len(row))
    at = {
        name: offsets[i]
        for i, name in enumerate(("lit", "phs0", "run0", "run1", "run2", "run5", "phs", "pair", "aa", "zero"))
    }
    rows = [
        (at["lit"], at["phs0"]),
        (at["run0"], at["phs"]),
        (at["run1"], at["phs"]),
        (at["run2"], at["phs"]),
        (at["run5"], at["phs"]),
        (at["aa"], at["phs"]),
        (at["zero"], at["phs"]),
        (at["pair"], at["phs"]),
        (at["pair"], at["phs"]),
    ]
    return w_vis(list(range(9)), lump(9, rows, b"".join(ROWS))), at


def w_vis(clusters: Sequence[int], data: bytes, models: Sequence[Sequence[int]] = ()) -> bsp.Bsp:
    return w.visibility(clusters, data, models=models)


def row_cases() -> Iterator[Case]:
    b, _ = nine()
    yield ctrace(
        "cm.vis.out_of_range",
        "CM-VIS-1",
        "a cluster that does not exist (-1, -2, the count, a million): a row of zeros the length of the clusters' row, "
        "two bytes for nine clusters",
        b,
        [Query(f"{kind} {c}", {"row": "0000"}) for c in (-1, -2, 9, 1000000) for kind in ("pvs", "phs")],
    )
    yield ctrace(
        "cm.vis.literal",
        "CM-VIS-3",
        "a row of literal bytes: the bits of the last byte past the last cluster are kept as the lump has them",
        b,
        [Query("pvs 0", {"row": "aaff"}), Query("pvs 7", {"row": "7788"}), Query("pvs 8", {"row": "7788"})],
    )
    yield ctrace(
        "cm.vis.runs",
        "CM-VIS-4",
        "zero runs: a count of 0 adds nothing and the bytes after it are the row; a count of 1 adds one zero byte; a "
        "count that fills the row ends it; a count past the row's end is cut",
        b,
        [
            Query("pvs 1", {"row": "ccdd"}),
            Query("pvs 2", {"row": "00ee"}),
            Query("pvs 3", {"row": "0000"}),
            Query("pvs 4", {"row": "0000"}),
        ],
    )
    yield ctrace(
        "cm.vis.lump_end",
        "CM-VIS-5",
        "a row the lump ends in the middle of (one byte of two left: the rest is zero) and a zero byte that is the "
        "lump's "
        "last (no count after it: the rest is zero)",
        b,
        [Query("pvs 5", {"row": "aa00"}), Query("pvs 6", {"row": "0000"})],
    )
    ends = lump(9, [(0, 0)] * 9, bytes.fromhex("aa"))
    yield ctrace(
        "cm.vis.lump_ends_after_literal",
        "CM-VIS-5",
        "a row whose first byte is the lump's last: the lump has no more bytes, so the rest of the row is zero",
        w_vis(list(range(9)), ends),
        [Query("pvs 0", {"row": "aa00"}), Query("phs 8", {"row": "aa00"})],
    )
    yield ctrace(
        "cm.vis.phs",
        "CM-VIS-8",
        "the hearing rows come from their own offsets: cluster 0's PHS is not its PVS",
        b,
        [Query("phs 0", {"row": "1122"}), Query("pvs 0", {"row": "aaff"}), Query("phs 3", {"row": "3344"})],
    )


def length_cases() -> Iterator[Case]:
    for count, query, name in ((1, 0, "one"), (8, 7, "eight"), (9, 8, "nine"), (32767, 32766, "most")):
        size = (count + 7) >> 3
        row = bytes(7 * i % 255 + 1 for i in range(size))  # no zero byte: a zero starts a run
        table = 4 + 8 * count
        data = lump(count, [(0, 0)] * count, row)
        del table
        b = w_vis([0, count - 1], data)
        if size <= 64:  # noqa: PLR2004 (cmquery.c writes a longer row as its length, digest and ends)
            want = hexrow(row)
        else:
            want = f"len{size}:{hashlib.sha256(row).hexdigest()[:16]}:{row[:16].hex()}.{row[-16:].hex()}"
        yield ctrace(
            f"cm.vis.rows_of_{name}",
            "CM-VIS-6",
            f"a map of {count} clusters has rows of {size} byte(s): the row is the lump's",
            b,
            [Query(f"pvs {query}", {"row": want}), Query(f"phs {query}", {"row": want})],
        )
    # the lump says 16 clusters, the leaves use 3: the row is as long as the leaves' clusters need
    rows = lump(16, [(0, 0)] * 16, bytes.fromhex("a5"))
    yield ctrace(
        "cm.vis.fewer_clusters",
        "CM-VIS-7",
        "leaves that use 3 clusters of the 16 the lump has: a row is 1 byte, not 2",
        w_vis([0, 2], rows),
        [Query("pvs 0", {"row": "a5"}), Query("pvs 2", {"row": "a5"}), Query("pvs 3", {"row": "00"})],
    )


def head_cases() -> Iterator[Case]:
    b = w_vis([0, 1, 2, -1], b"")
    # nodes: 0 is the root (children 1 and 2); 1 has leaf 5 (cluster -1) in front and leaf 4 (cluster 2) behind; 2 has
    # leaf 3
    # (cluster 1) in front and leaf 2 (cluster 0) behind
    assert [n.children for n in b.nodes] == [[1, 2], [-6, -5], [-4, -3]]  # noqa: S101
    yield ctrace(
        "cm.hv.leaf",
        "CM-HV-1",
        "a leaf as the head node: cluster -1 is not visible, a cluster whose bit is set is, one whose bit is clear "
        "is not",
        b,
        [
            Query("hvis -6 ff", {"vis": "0"}),
            Query("hvis -3 01", {"vis": "1"}),
            Query("hvis -3 02", {"vis": "0"}),
        ],
    )
    yield ctrace(
        "cm.hv.node",
        "CM-HV-2",
        "a node: visible when its first child is (the second is not looked at), when its second is, not when "
        "neither is",
        b,
        [
            Query("hvis 2 02", {"vis": "1"}),  # leaf 3, cluster 1, in front
            Query("hvis 2 01", {"vis": "1"}),  # the first child's cluster is clear, the second's (cluster 0) is set
            Query("hvis 1 04", {"vis": "1"}),  # the first child has no cluster, the second is cluster 2
            Query("hvis 0 00", {"vis": "0"}),
            Query("hvis 0 04", {"vis": "1"}),
        ],
    )
    nine_map, _ = nine()
    with_models = w.visibility(list(range(9)), nine_map.visibility, models=[[4, 6], [5, 6]])
    heads = [m.headnode for m in with_models.models]
    yield ctrace(
        "cm.hv.world_model",
        "CM-HV-3",
        "the world and two models against cluster 0's row (aa ff: clusters 1, 3, 5, 7 and 8 to 15 are set): the world "
        "sees it, the model of clusters 4 and 6 does not, the one of clusters 5 and 6 does",
        with_models,
        [
            Query(f"hvis {heads[0]} aaff", {"vis": "1"}),
            Query(f"hvis {heads[1]} aaff", {"vis": "0"}),
            Query(f"hvis {heads[2]} aaff", {"vis": "1"}),
        ],
    )


def leaf_cases() -> Iterator[Case]:
    b, _ = nine()
    yield ctrace(
        "cm.lc.leaves",
        "CM-LC-1",
        "the cluster and the area of leaves: the two leaves outside have no cluster, leaf 2 + k is cluster k, the last "
        "leaf is cluster 8; every leaf is in area 0",
        b,
        [Query(f"cluster {n}", {"n": str(max(n - 2, -1) if n > 1 else -1)}) for n in (0, 1, 2, 3, 10)]
        + [Query(f"area {n}", {"n": "0"}) for n in (0, 1, 10)],
    )
    yield ctrace(
        "cm.lc.refused",
        "CM-LC-2",
        "a leaf number that is not a leaf: -1 and the count (the box hull's leaf comes after the map's) are refused",
        b,
        [
            Query("cluster -1", {"drop": "1", "msg": "CM_LeafCluster: bad number"}),
            Query("cluster 11", {"drop": "1", "msg": "CM_LeafCluster: bad number"}),
            Query("area -1", {"drop": "1", "msg": "CM_LeafArea: bad number"}),
            Query("area 11", {"drop": "1", "msg": "CM_LeafArea: bad number"}),
        ],
    )


def model_cases() -> Iterator[Case]:
    room = w.room()
    got = []
    for number, model in enumerate(room.models[1:], start=1):
        lo, hi = (v - 1 for v in model.mins), (v + 1 for v in model.maxs)
        del lo, hi
        got.append(
            Query(
                f"inline *{number}",
                {
                    "mins": q.vbits(*(v - 1 for v in model.mins)),
                    "maxs": q.vbits(*(v + 1 for v in model.maxs)),
                    "origin": q.vbits(0, 0, 0),
                    "head": str(model.headnode),
                },
            )
        )
    yield room_case(
        "cm.im.models",
        "CM-IM-1",
        "the room's models *1 and *2: the box a pixel larger than the file's, the origin, the head node (a node for "
        "*1, a "
        "leaf for *2)",
        got,
    )
    msg = "CM_InlineModel: bad number: {}, map 'MAP' has 3 brush models"
    bad = "CM_InlineModel: bad name"
    yield room_case(
        "cm.im.refused",
        "CM-IM-2",
        "names that are not an inline model of the room: NULL, no star, a star and nothing, *0, *3 (the count), *-1 "
        "and "
        "*abc",
        [
            Query("inline -", {"drop": "1", "msg": bad}),
            Query("inline 1", {"drop": "1", "msg": bad}),
            Query("inline *", {"drop": "1", "msg": msg.format("*")}),
            Query("inline *0", {"drop": "1", "msg": msg.format("*0")}),
            Query("inline *3", {"drop": "1", "msg": msg.format("*3")}),
            Query("inline *-1", {"drop": "1", "msg": msg.format("*-1")}),
            Query("inline *abc", {"drop": "1", "msg": msg.format("*abc")}),
        ],
    )
    one = room.models[1]
    same = {
        "mins": q.vbits(*(v - 1 for v in one.mins)),
        "maxs": q.vbits(*(v + 1 for v in one.maxs)),
        "origin": q.vbits(0, 0, 0),
        "head": str(one.headnode),
    }
    yield room_case(
        "cm.im.atoi",
        "CM-IM-3",
        "the number is read as C's atoi reads it: a name that goes on after the number, a leading zero and a plus sign "
        "are model 1",
        [Query("inline *1x", same), Query("inline *01", same), Query("inline *+1", same), Query("inline *1.9", same)],
    )
    fields = room.cm_fields(room.build())
    yield room_case(
        "cm.cnt.room",
        "CM-CNT-1",
        "the room's counts: no cluster, three models, its entity string, 107 texinfos",
        [
            Query(
                "counts",
                {
                    "clusters": fields["numclusters"],
                    "models": fields["numcmodels"],
                    "entlen": fields["entlen"],
                    "entsha": fields["entsha"],
                    "texinfo": fields["numtexinfo"],
                },
            )
        ],
    )
    surface = {"n": str(len(room.texinfo))}
    for i, t in enumerate(room.texinfo):
        name = t.texture.split(b"\0")[0].decode()
        surface[f"s{i}"] = f"{name[:15]}:{name[:31]}:{t.flags:x}:{t.value}"
    yield room_case(
        "cm.sf.room",
        "CM-SF-1",
        "the surface table of the room: each texinfo's name cut at 15 characters (the trace's surface) and at 31 (the "
        "name the client's texture list reads), its flags and its value",
        [Query("surfaces", surface)],
    )


def cases() -> Iterator[Case]:
    yield from row_cases()
    yield from length_cases()
    yield from head_cases()
    yield from leaf_cases()
    yield from model_cases()
