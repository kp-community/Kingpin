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
"""assets.py: the asset sources (qcommon/kpassets.h) through the file system's lookups, on the engine's loaders. The
test host registers sources of its own (tests/loaders/assets.c, spec in loaders/formats/memsource.py) over the case's
folder: a memory source of named assets, and folders and paks inserted and moved as a module does. SRC-01: the order of
the lookups, the rank and the length of an asset; SRC-02: the origin it declares and what the server-origin filter and
exec make of it, and a source that does not do what it said; SRC-03: the folders and paks a module inserts, moves and
lists; SRC-04: the streamed open, which does not ask a module source; SRC-05: the sources laid again at a change of game
folder; SRC-06: a source that reads the sources after it and what a source's lookups find; SRC-07: the sound loader
thread; SRC-08: the list assembled again at a module's request. The case's folder holds pak0.pak and the files beside
it (a.txt and the rest), as for the pak group."""

from collections.abc import Iterator, Mapping, Sequence
from dataclasses import replace

from gen import bsp as gen_bsp
from loaders.cases import Case, Ok
from loaders.cases.bsp_header import base as bsp_base
from loaders.cases.pak import make as pak_make
from loaders.formats import wav
from loaders.formats.common import block_checksum
from loaders.formats.memsource import (
    LOCAL,
    SERVER,
    base,
    folder,
    home_folder,
    home_pack,
    join,
    lookup,
    mem,
    memfile,
    move,
    named,
    pack,
    raw_folder,
    raw_pack,
    read,
    spec,
    src,
)
from loaders.formats.pak import Entry, Pak, found, sha8
from loaders.formats.vorbis import silence

SAFE = {"failed": "0", "thread": "0"}  # no operation of the spec was refused, and no thread asked a source


def make(  # noqa: PLR0917 (a case is named, described, expected and has the sources of its spec)
    name: str,
    part: str,
    doc: str,
    loader: str,
    expected: Mapping[str, str],
    asset_spec: str,
    *,
    look: Sequence[str] = (),
    more: Mapping[str, bytes] | None = None,
    pak: Pak | None = None,
    marker: Sequence[str] = (),
    args: Mapping[str, str] | None = None,
    beside: Mapping[str, bytes] | None = None,
) -> Case:
    """a case of the engine's loader (vfs, pak, assetopen or assetgame) on the case's folder with the sources of the
    spec laid over it, and what the loader must report; beside: files below the game's folder (a game folder's, written
    beside main)"""
    case = pak_make(
        name, part, doc, Ok(dict(expected)), "n/a", pak or Pak(), look=look, marker=marker, more=dict(more or {})
    )
    return replace(
        case,
        engine_loader=loader,
        args={**case.args, "assets": asset_spec, **(args or {})},
        files={**case.files, **{f"../{k}": v for k, v in (beside or {}).items()}},
    )


def items(*rows: tuple[str, int, int, str]) -> str:
    """what the vfs loader reports: name=rank:length:origin for each (rank -1 and length -1: not there; origin S a
    server could have sent it, L not, - no file for exec)"""
    return ",".join(f"{n}={r}:{length}:{o}" for n, r, length, o in rows)


# ---- SRC-01: the order of the lookups, the rank and the length ----


def order_cases() -> Iterator[Case]:
    a_loose, a_mem = b"loose", b"from memory"
    yield make(
        "assets.order.memory_in_front",
        "SRC-01",
        "a source in front of the folders is asked first: its asset has the name, not the folder's file of it; a name "
        "neither has is not there",
        "vfs",
        {"found": items(("a.txt", 1, len(a_mem), "L"), ("none.txt", -1, -1, "-")), **SAFE},
        spec(mem("a.txt", LOCAL, a_mem), src(0)),
        look=["a.txt", "none.txt"],
        more={"a.txt": a_loose},
    )
    yield make(
        "assets.order.memory_behind",
        "SRC-01",
        "a source after the folders is asked when no folder has the name: the folder's file wins, the source's asset "
        "has the names the folders lack",
        "vfs",
        {"found": items(("a.txt", 1, len(a_loose), "L"), ("m.txt", 0, 11, "L")), **SAFE},
        spec(mem("a.txt", LOCAL, a_mem), mem("m.txt", LOCAL, "memory only"), src("end")),
        look=["a.txt", "m.txt"],
        more={"a.txt": a_loose},
    )
    yield make(
        "assets.order.source_between",
        "SRC-01",
        "a source inserted after the case's pak and before its folder: a pak's file is found first, then the source's "
        "asset, then the folder's file",
        "vfs",
        {"found": items(("p.txt", 1, 3, "L"), ("a.txt", 1, len(a_mem), "L"), ("l.txt", 1, 5, "L")), **SAFE},
        spec(mem("p.txt", LOCAL, "mem"), mem("a.txt", LOCAL, a_mem), src(1)),
        look=["p.txt", "a.txt", "l.txt"],
        pak=Pak([Entry("p.txt", b"pak")]),
        more={"a.txt": a_loose, "l.txt": b"loose"},
    )
    yield make(
        "assets.order.move_pak_below_the_source",
        "SRC-01",
        "the case's pak moved to the end: the folder's file is found before the pak's, and the pak is a group of its "
        "own, "
        "ranked below",
        "vfs",
        {"found": items(("a.txt", 1, len(a_loose), "L"), ("p.txt", -1, 3, "L")), **SAFE},
        spec(src(0), move("pak:pak0.pak", "last")),
        look=["a.txt", "p.txt"],
        pak=Pak([Entry("a.txt", b"pak"), Entry("p.txt", b"pak")]),
        more={"a.txt": a_loose},
    )


def rank_cases() -> Iterator[Case]:
    yield make(
        "assets.rank.source_in_front_has_the_top_rank",
        "SRC-01",
        "a source in front takes the rank of the group after it: a .png it holds is of the rank of the folder's .pcx, "
        "so that FS_FileGamedir's replacement rule uses it",
        "vfs",
        {"found": items(("x.pcx", 1, 4, "L"), ("x.png", 1, 6, "L")), **SAFE},
        spec(mem("x.png", LOCAL, "png!!!"), src(0)),
        look=["x.pcx", "x.png"],
        more={"x.pcx": b"pcxx"},
    )
    yield make(
        "assets.rank.source_behind_has_the_last_rank",
        "SRC-01",
        "a source after every folder takes the rank of the group before it: a .png it holds is below the folder's .pcx",
        "vfs",
        {"found": items(("x.pcx", 1, 4, "L"), ("x.png", 0, 6, "L")), **SAFE},
        spec(mem("x.png", LOCAL, "png!!!"), src("end")),
        look=["x.pcx", "x.png"],
        more={"x.pcx": b"pcxx"},
    )
    yield make(
        "assets.rank.over_folder",
        "SRC-01",
        "with a later game folder mounted, a source in front has the later folder's rank",
        "vfs",
        {"found": items(("y.pcx", 2, 4, "L"), ("y.png", 2, 6, "L"), ("z.pcx", 1, 4, "L")), **SAFE},
        spec(mem("y.png", LOCAL, "png!!!"), src(0)),
        look=["y.pcx", "y.png", "z.pcx"],
        more={"over/y.pcx": b"pcxx", "z.pcx": b"pcxx"},
        args={"over": "over"},
    )
    ins = Pak([Entry("x.pcx", b"pcxx")])
    docs = {
        False: "a pak and a loose folder a module inserted are groups of their own: the pak ranks above the folder, "
        "so a .png in the folder is not used for a .pcx in the pak",
        True: "a pak a module joins to the group of the loose folder beside it shares its rank: a .png in the folder "
        "is used for a .pcx in the pak",
    }
    for joined, ranks in ((False, (3, 2)), (True, (2, 2))):
        yield make(
            "assets.rank.pack_and_folder_" + ("joined" if joined else "apart"),
            "SRC-01",
            docs[joined],
            "vfs",
            {"found": items(("x.pcx", ranks[0], 4, "L"), ("x.png", ranks[1], 6, "L")), **SAFE},
            spec(pack(0, "ins.pak", LOCAL), folder(1, "insdir", LOCAL), *([join(0, 1)] if joined else [])),
            look=["x.pcx", "x.png"],
            more={"ins.pak": ins.build(), "insdir/x.png": b"png!!!"},
        )
    yield make(
        "assets.rank.length_only",
        "SRC-01",
        "a lookup of the length alone gives the length the source said and does not ask it for the bytes",
        "vfs",
        {"found": items(("a.txt", 1, 11, "-")), "load": "0", "release": "0", **SAFE},
        spec(mem("a.txt", LOCAL, "from memory"), src(0)),
        look=["a.txt"],
        args={"lengthonly": "1"},
    )


# ---- SRC-02: the origin an asset declares ----


def origin_cases() -> Iterator[Case]:
    names = ["maps/m.bsp", "models/x/a.md2", "scripts/y.cfg", "main.cfg", "x.dll", "x.so", "../out.cfg"]
    size = {n: len(f"s:{n}") for n in names}
    mems = [mem(n, SERVER, f"s:{n}") for n in names[:6] + names[6:]]
    yield make(
        "assets.origin.server_filter",
        "SRC-02",
        "a server-origin asset of a type the game downloads is found by every lookup and runs as the server's text; "
        "one of "
        "another type (a script, a config) is found only by exec; a program never; a name that is not a game name is "
        "not "
        "asked",
        "vfs",
        {
            "found": items(
                ("maps/m.bsp", 1, size["maps/m.bsp"], "S"),
                ("models/x/a.md2", 1, size["models/x/a.md2"], "S"),
                ("scripts/y.cfg", -1, -1, "S"),
                ("main.cfg", -1, -1, "S"),
                ("x.dll", -1, -1, "-"),
                ("x.so", -1, -1, "-"),
                ("../out.cfg", -1, -1, "-"),
            ),
            **SAFE,
        },
        spec(*mems, src(0)),
        look=names,
    )
    yield make(
        "assets.origin.local",
        "SRC-02",
        "a local-origin asset of the same names is found by every lookup, a program too, and runs as the player's text",
        "vfs",
        {
            "found": items(
                ("maps/m.bsp", 1, len("s:maps/m.bsp"), "L"),
                ("scripts/y.cfg", 1, len("s:scripts/y.cfg"), "L"),
                ("main.cfg", 1, len("s:main.cfg"), "L"),
                ("x.dll", 1, len("s:x.dll"), "L"),
            ),
            **SAFE,
        },
        spec(*(mem(n, LOCAL, f"s:{n}") for n in ("maps/m.bsp", "scripts/y.cfg", "main.cfg", "x.dll")), src(0)),
        look=["maps/m.bsp", "scripts/y.cfg", "main.cfg", "x.dll"],
    )
    yield make(
        "assets.origin.server_config_behind_a_file",
        "SRC-02",
        "a server-origin config file of a source behind a loose file of its name: the loose file is found, as the "
        "player's text",
        "vfs",
        {"found": items(("main.cfg", 1, 5, "L")), **SAFE},
        spec(mem("main.cfg", SERVER, "server"), src("end")),
        look=["main.cfg"],
        more={"main.cfg": b"loose"},
    )


def bad_cases() -> Iterator[Case]:
    bad = {
        "length": "bad=len",
        "origin": "bad=origin",
        "none": "bad=none",
        "fails": "bad=zero",
    }
    for label, flag in bad.items():
        yield make(
            f"assets.bad.load_{label}",
            "SRC-02",
            "a source whose Load does not give what its Has said (a longer length, the other origin, no origin, no "
            "asset) "
            "leaves the asset missing, with a line, and no source after it is asked",
            "vfs",
            {
                "found": items(("a.txt", 1, -1, "-")),
                "looked": "re:asset sources: host_mem (loaded a.txt as length|has a.txt but cannot load it)",
                "frombad": "0",  # FS_LoadFileFrom says no file where the load failed
                **SAFE,
            },
            spec(mem("a.txt", LOCAL, "from memory", flag), src(0)),
            look=["a.txt"],
            more={"a.txt": b"loose"},
        )


# ---- SRC-03: inserted folders and paks, moves and the path command ----


def insert_cases() -> Iterator[Case]:
    ins_files = {
        "models/x/a.md2": b"model",
        "scripts/s.cfg": b"script",
        "x.dll": b"program",
    }
    ins = Pak([Entry(n, d) for n, d in ins_files.items()])
    md2 = ins_files["models/x/a.md2"]
    yield make(
        "assets.insert.pack_local",
        "SRC-03",
        "a pak a module names is read by the file system and put in the list: its files are found, and a program in it "
        "too, as the player's own",
        "pak",
        {
            "files": found(list(ins_files.items())),
            "exec": "-",
            "looked": "",
            **SAFE,
        },
        spec(pack(0, "ins.pak", LOCAL)),
        look=list(ins_files),
        more={"ins.pak": ins.build()},
    )
    yield make(
        "assets.insert.pack_server",
        "SRC-03",
        "a pak inserted with the server's origin is filtered as a pak that arrived by download: a type the game "
        "downloads is found, a config file only by exec, a program not at all",
        "pak",
        {
            "files": found([("models/x/a.md2", md2)]),
            "exec": "scripts/s.cfg",
            "built": "re:ins.pak: 1 of 3 files ignored",
            **SAFE,
        },
        spec(pack(0, "ins.pak", SERVER)),
        look=list(ins_files),
        more={"ins.pak": ins.build()},
    )
    yield make(
        "assets.insert.pack_marker",
        "SRC-03",
        "a pak inserted as local that has a download marker is filtered as a downloaded one",
        "pak",
        {
            "files": found([("models/x/a.md2", md2)]),
            "exec": "scripts/s.cfg",
            "built": "re:ins.pak: 1 of 3 files ignored",
            **SAFE,
        },
        spec(pack(0, "ins.pak", LOCAL)),
        look=list(ins_files),
        marker=["ins.pak"],
        more={"ins.pak": ins.build()},
    )
    yield make(
        "assets.insert.pack_not_a_pak",
        "SRC-03",
        "a file that is not a pak is refused by the pak's own checks, with the line they print, and nothing is "
        "inserted",
        "pak",
        {"files": "-", "exec": "-", "built": "re:ins.pak is not a packfile and is not used", "failed": "1"},
        spec(pack(0, "ins.pak", LOCAL)),
        look=["models/x/a.md2"],
        more={"ins.pak": b"not a pak at all"},
    )
    yield make(
        "assets.insert.folder_front",
        "SRC-03",
        "a folder inserted in front of the case's own entries: its file wins over the folder's and the pak's, and it "
        "is a group of "
        "its own, above the case's",
        "vfs",
        {"found": items(("a.txt", 2, 4, "L"), ("b.txt", 2, 6, "L")), **SAFE},
        spec(folder(0, "insdir", LOCAL)),
        look=["a.txt", "b.txt"],
        pak=Pak([Entry("b.txt", b"pak!!")]),
        more={"a.txt": b"loose", "insdir/a.txt": b"ins!", "insdir/b.txt": b"ins!!!"},
    )
    yield make(
        "assets.insert.folder_behind",
        "SRC-03",
        "a folder inserted behind the case's entries: only its names that they lack are found",
        "vfs",
        {"found": items(("a.txt", 1, 5, "L"), ("c.txt", -1, 4, "L")), **SAFE},
        spec(folder("end", "insdir", LOCAL)),
        look=["a.txt", "c.txt"],
        more={"a.txt": b"loose", "insdir/a.txt": b"ins!", "insdir/c.txt": b"ins!"},
    )
    yield make(
        "assets.insert.folder_server",
        "SRC-03",
        "a folder inserted with the server's origin is filtered as a pak that arrived by download: a type the game "
        "downloads is found, as a server's, a config file only by exec, as the server's text, and a program not at all",
        "vfs",
        {
            "found": items(("maps/f.bsp", 2, 3, "S"), ("scripts/y.cfg", -1, -1, "S"), ("x.dll", -1, -1, "-")),
            **SAFE,
        },
        spec(folder(0, "insdir", SERVER)),
        look=["maps/f.bsp", "scripts/y.cfg", "x.dll"],
        more={"insdir/maps/f.bsp": b"map", "insdir/scripts/y.cfg": b"cfg", "insdir/x.dll": b"program"},
    )
    yield make(
        "assets.insert.folder_local",
        "SRC-03",
        "a folder inserted with the local origin: a type the game downloads is a server's, as in the game's own "
        "folders, "
        "a script the player's",
        "vfs",
        {"found": items(("maps/f.bsp", 2, 3, "S"), ("scripts/y.cfg", 2, 3, "L")), **SAFE},
        spec(folder(0, "insdir", LOCAL)),
        look=["maps/f.bsp", "scripts/y.cfg"],
        more={"insdir/maps/f.bsp": b"map", "insdir/scripts/y.cfg": b"cfg"},
    )
    yield make(
        "assets.insert.path_command",
        "SRC-03",
        "the path command lists the assembled list: the inserted pak, the case's pak and folder, an inserted folder "
        "and the "
        "memory source, each where it stands",
        "pak",
        {
            "path": "ins.pak (3 files)|host_mem (module source)|pak0.pak (1 files)|.|----------|insdir",
            **SAFE,
        },
        spec(pack(0, "ins.pak", LOCAL), src(1), folder("end", "insdir", LOCAL)),
        look=[],
        more={"ins.pak": ins.build(), "insdir/a.txt": b"x"},
        pak=Pak([Entry("p.txt", b"pak")]),
        args={"path": "1"},
    )


# ---- SRC-04: the streamed open ----


def stream_cases() -> Iterator[Case]:
    a_loose, a_mem = b"loose", b"from memory"
    yield make(
        "assets.stream.skips_the_source",
        "SRC-04",
        "the streamed open (a cinematic, a server's demo playback) does not ask a module source: it opens the "
        "folder's file "
        "of a name the source holds too, and finds nothing for a name only the source holds; FS_LoadFile finds both",
        "assetopen",
        {
            "streamed": f"a.txt={len(a_loose)}:{sha8(a_loose)},m.txt=-1",
            "loaded": f"a.txt={len(a_mem)}:{sha8(a_mem)},m.txt=11:{sha8(b'memory only')}",
            "load": "re:^[1-9]",
            **SAFE,
        },
        spec(mem("a.txt", LOCAL, a_mem), mem("m.txt", LOCAL, "memory only"), src(0)),
        look=["a.txt", "m.txt"],
        more={"a.txt": a_loose},
    )


# ---- SRC-05: a change of game folder ----


def gamedir_cases() -> Iterator[Case]:
    a_mem = b"from memory"
    yield make(
        "assets.gamedir.laid_again",
        "SRC-05",
        "the list is made again at a change of game folder, once the new folder's entries are in place: the "
        "registration sees "
        "the new game folder, its source and its inserted folder stand over the new folder, and the old folder's "
        "files are gone",
        "assetgame",
        {
            "before": f"m.txt={len(a_mem)}:{sha8(a_mem)},old.txt=3:{sha8(b'old')},mod.txt=-1,a.txt=4:{sha8(b'ins!')}",
            "after": f"m.txt={len(a_mem)}:{sha8(a_mem)},old.txt=-1,mod.txt=3:{sha8(b'mod')},a.txt=4:{sha8(b'ins!')}",
            "game": "zz_assets_mod",
            "asm": "2",
            "active": "11",
            **SAFE,
        },
        spec(mem("m.txt", LOCAL, a_mem), src(0), folder(0, "insdir", LOCAL)),
        look=["m.txt", "old.txt", "mod.txt", "a.txt"],
        more={"old.txt": b"old", "insdir/a.txt": b"ins!"},
        beside={"zz_assets_mod/mod.txt": b"mod"},
        args={"game": "zz_assets_mod"},
    )


def gamedir_removed_cases() -> Iterator[Case]:
    yield make(
        "assets.gamedir.no_registration_no_list",
        "SRC-05",
        "a registration removed while its list stands: the list is still there until the next assembly, which at the "
        "change of game folder has no registration to make it again, so the lookups after it walk the folders alone",
        "assetgame",
        {
            "before": f"m.txt=11:{sha8(b'from memory')},old.txt=3:{sha8(b'old')},mod.txt=-1",
            "after": f"m.txt=-1,old.txt=-1,mod.txt=3:{sha8(b'mod')}",
            "active": "10",
            **SAFE,
        },
        spec(mem("m.txt", LOCAL, "from memory"), src(0)),
        look=["m.txt", "old.txt", "mod.txt"],
        more={"old.txt": b"old"},
        beside={"zz_assets_mod/mod.txt": b"mod"},
        args={"game": "zz_assets_mod", "remove": "1"},
    )


# ---- SRC-06: a source that reads the sources after it, and what a lookup of a source finds ----


def read_cases() -> Iterator[Case]:
    yield make(
        "assets.read.origin_is_the_lesser",
        "SRC-06",
        "a source that makes an asset from another through the read declares the lesser origin: from a loose file of a "
        "name a download writes, a server's; from another loose file, the one it declared",
        "vfs",
        {
            "found": items(("maps/made_s.bsp", 1, 6, "S"), ("made_l.cfg", 1, 6, "L")),
            **SAFE,
        },
        spec(read("maps/made_s.bsp", LOCAL, "players/skinfolder.txt"), read("made_l.cfg", LOCAL, "plain.cfg"), src(0)),
        look=["maps/made_s.bsp", "made_l.cfg"],
        more={"players/skinfolder.txt": b"server", "plain.cfg": b"player"},
    )
    yield make(
        "assets.read.declared_server_stays",
        "SRC-06",
        "a source that declares the server's origin for an asset made from a local file keeps it (the lesser of the "
        "two)",
        "vfs",
        {"found": items(("maps/made_s.bsp", 1, 6, "S")), **SAFE},
        spec(read("maps/made_s.bsp", SERVER, "plain.cfg"), src(0)),
        look=["maps/made_s.bsp"],
        more={"plain.cfg": b"player"},
    )
    yield make(
        "assets.read.sees_no_config_entry",
        "SRC-06",
        "the read of a source is an ordinary lookup: it does not see the config file of a pak that arrived by "
        "download, so "
        "an asset made from one is not there",
        "vfs",
        {"found": items(("made.cfg", -1, -1, "-")), **SAFE},
        spec(read("made.cfg", LOCAL, "main.cfg"), src(0)),
        look=["made.cfg"],
        pak=Pak([Entry("main.cfg", b"text")]),
        marker=["pak0.pak"],
    )
    yield make(
        "assets.reenter.lookup_in_a_source",
        "SRC-06",
        "the engine's own lookup while a source's Has or Load runs finds nothing, though the file is there: a source "
        "reads "
        "other sources only through its read",
        "vfs",
        {"found": items(("a.txt", 1, 11, "L")), "reentry": "-1", **SAFE},
        spec(mem("a.txt", LOCAL, "from memory", "reenter=look.txt"), src(0)),
        look=["a.txt"],
    )
    yield make(
        "assets.reenter.lookup_in_assembly",
        "SRC-06",
        "the engine's own lookup while the list is made finds nothing, though the file is there",
        "vfs",
        {"found": items(("a.txt", 1, 11, "L")), "reentry": "-1", **SAFE},
        spec(mem("a.txt", LOCAL, "from memory"), lookup("look.txt"), src(0)),
        look=["a.txt"],
    )
    yield make(
        "assets.reenter.memory_file",
        "SRC-06",
        "an asset the memory source holds from a file of the case's folder",
        "vfs",
        {"found": items(("m.bin", 1, 4, "L")), **SAFE},
        spec(memfile("m.bin", LOCAL, "mem.dat"), src(0)),
        look=["m.bin"],
        more={"mem.dat": b"data"},
    )


# ---- SRC-07: the sound loader thread ----

RATE = 22050  # the host's mixer rate
FRAMES = 1300  # the frames of a sound: the Ogg's are the nearest multiple of 128 below
LOOP = 300  # where the WAV's loop starts


def sound_case(  # noqa: PLR0917 (a case is named, described, expected, and has its sources, its file and its sound)
    name: str,
    doc: str,
    wanted: Mapping[str, str],
    asset_spec: str,
    path: str,
    data: bytes,
    ask: str,
    sound: str,
    *,
    files: Mapping[str, bytes] | None = None,
    extras: Mapping[str, bytes] | None = None,
) -> Case:
    """a sound loaded through the thread's own function and through the queue (loader sound_async): path is the case's
    own file (data), sound the name loaded, files and extras the others below main"""
    return Case(
        name,
        "SRC-07",
        doc,
        data,
        None,
        "n/a",
        engine=Ok(dict(wanted)),
        engine_loader="sound_async",
        path=path,
        ask=ask,
        files=files or {},
        extras=extras or {},
        args={"assets": asset_spec, "sound": sound},
    )


def sound_cases() -> Iterator[Case]:
    looped = wav.wav([wav.fmt(rate=RATE, bits=16), wav.cue(LOOP), wav.data(wav.pcm_data(FRAMES))])
    plain = wav.simple(FRAMES, rate=RATE)
    ogg = silence(FRAMES, RATE)
    ogg_frames = (FRAMES // 128) * 128
    elsewhere = mem("sound/mem/other.wav", LOCAL, b"unrelated")
    base = {"failed": "0", "thread": "0", "console": ""}  # the thread never calls a source or prints
    dropped = {**base, "how": "onmain", "tlog": "0", "tlength": "-1"}  # and a load it drops has logged nothing
    yield sound_case(
        "assets.sound.replacement_through_the_rank_lookup",
        "an .ogg beside its .wav in an upstream folder, with a source in front: the thread's rank lookup of the .ogg "
        "meets "
        "the source before a hit, so its load is dropped and prints nothing; the main thread's load uses the .ogg (its "
        "rank is the .wav's) with the .wav's loop point",
        {**dropped, "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(elsewhere, src(0)),
        "sound/mem/rank.wav",
        looped,
        "wav",
        "sound/mem/rank.wav",
        extras={"ogg": ogg},
    )
    yield sound_case(
        "assets.sound.supplied_by_the_source",
        "a sound the source supplies: the thread's lookup meets the source and answers 'load on the main thread', and "
        "the main thread loads the sound from the source, with its loop point",
        {**dropped, "length": str(FRAMES), "loopstart": str(LOOP)},
        spec(memfile("sound/mem/memory.wav", LOCAL, "sound/mem/memory.dat"), src(0)),
        "sound/mem/memory.dat",
        looped,
        "dat",
        "sound/mem/memory.wav",
    )
    yield sound_case(
        "assets.sound.ogg_upstream_wav_in_the_source",
        "the .ogg in an upstream folder and its .wav (with the loop point) in the source: the thread decodes nothing, "
        "it "
        "meets the source at the .wav's rank and drops the whole load, so that no part of it is kept (an .ogg with no "
        "loop "
        "point); the main thread's load keeps the .wav's loop point",
        {**dropped, "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(memfile("sound/mem/split.wav", LOCAL, "sound/mem/split.dat"), src(0)),
        "sound/mem/split.ogg",
        ogg,
        "wav",
        "sound/mem/split.wav",
        files={"sound/mem/split.dat": looped},
    )
    yield sound_case(
        "assets.sound.image_source_in_front",
        "a source for images (the prefix pics/) in front of everything, with a .wav and its .ogg in the game's "
        "folders: the thread's lookups pass the source without a call, so the thread loads the sound as it does "
        "with no source",
        {**base, "how": "loaded", "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(mem("pics/mem/other.tga", LOCAL, b"unrelated"), src(0, "pics/")),
        "sound/mem/pics_front.wav",
        looped,
        "wav",
        "sound/mem/pics_front.wav",
        extras={"ogg": ogg},
    )
    yield sound_case(
        "assets.sound.sound_source_in_front",
        "the same with a source whose prefix is sound/: the thread's lookup meets it before a hit, so its load is "
        "dropped and the main thread loads the sound",
        {**dropped, "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(elsewhere, src(0, "sound/")),
        "sound/mem/sound_front.wav",
        looped,
        "wav",
        "sound/mem/sound_front.wav",
        extras={"ogg": ogg},
    )
    yield sound_case(
        "assets.sound.in_an_inserted_folder",
        "a sound in a folder the module inserted, and no module source in the list: the thread reads the folder with "
        "upstream's own code and loads the sound",
        {**base, "how": "loaded", "length": str(FRAMES), "loopstart": str(LOOP)},
        spec(folder(0, "insfolder", LOCAL)),
        "insfolder/sound/mem/inserted.wav",
        looped,
        "wav",
        "sound/mem/inserted.wav",
    )
    yield sound_case(
        "assets.sound.in_an_inserted_folder_source_behind",
        "an .ogg and its .wav in a folder the module inserted, with a source behind it: every lookup of the thread "
        "has its hit "
        "before the source, so the thread loads the sound, the .ogg with the .wav's loop point",
        {**base, "how": "loaded", "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(folder(0, "insfolder", LOCAL), elsewhere, src("end")),
        "insfolder/sound/mem/inserted2.wav",
        looped,
        "wav",
        "sound/mem/inserted2.wav",
        extras={"ogg": ogg},
    )
    yield sound_case(
        "assets.sound.in_the_folders_with_a_source_behind",
        "an .ogg and its .wav in the game's folders, with a source behind them: the thread's lookups have their hits "
        "before "
        "the source, and it loads the sound",
        {**base, "how": "loaded", "length": str(ogg_frames), "loopstart": str(LOOP)},
        spec(elsewhere, src("end")),
        "sound/mem/upstream.wav",
        looped,
        "wav",
        "sound/mem/upstream.wav",
        extras={"ogg": ogg},
    )
    yield sound_case(
        "assets.sound.a_miss_reaches_the_source",
        "a .wav alone in a folder with a source behind it: the thread's lookup of the .ogg that is not there reaches "
        "the source, "
        "so the sound is loaded on the main thread (the cost of a source in the list)",
        {**dropped, "length": str(FRAMES), "loopstart": "-1"},
        spec(elsewhere, src("end")),
        "sound/mem/alone.wav",
        plain,
        "wav",
        "sound/mem/alone.wav",
    )
    yield sound_case(
        "assets.sound.no_source",
        "a list with no module source in it: the thread loads the sound as it does with no list",
        {**base, "how": "loaded", "length": str(FRAMES), "loopstart": "-1"},
        spec(folder("end", "insfolder", LOCAL)),
        "sound/mem/plain.wav",
        plain,
        "wav",
        "sound/mem/plain.wav",
    )


# ---- SRC-03: the path of an inserted folder or pak, and the name of a folder ----

BOUND = 117  # MAX_OSPATH - 11: the longest path of a folder as the engine opens it
PACK_BOUND = 127  # MAX_OSPATH - 1: the longest path of a pack


def path_cases() -> Iterator[Case]:
    ins_files = {"models/x/a.md2": b"model", "scripts/s.cfg": b"script", "x.dll": b"program"}
    ins = Pak([Entry(n, d) for n, d in ins_files.items()])
    opened = {"files": found(list(ins_files.items())), "exec": "-", "looked": "", **SAFE}
    refused = {"files": "-", "exec": "-", "failed": "1"}
    yield make(
        "assets.path.relative_to_the_base_folder",
        "SRC-03",
        "a path that is not absolute is taken from the base folder (here a folder of the case, not the program's own)",
        "pak",
        opened,
        spec(base("bd"), raw_pack(0, "ins.pak", LOCAL)),
        look=list(ins_files),
        more={"bd/ins.pak": ins.build()},
    )
    yield make(
        "assets.path.absolute",
        "SRC-03",
        "an absolute path is opened as it is",
        "pak",
        opened,
        spec(home_pack(0, "ins.pak", LOCAL)),
        look=list(ins_files),
        more={"ins.pak": ins.build()},
    )
    yield make(
        "assets.path.trailing_slash_and_name",
        "SRC-03",
        "a folder given with trailing slashes is opened, and its name in the list is its last component",
        "vfs",
        {"found": items(("a.txt", 2, 4, "L")), **SAFE},
        spec(base("bd"), raw_folder(0, "sub/dir//", LOCAL), named(0, "dir")),
        look=["a.txt"],
        more={"bd/sub/dir/a.txt": b"ins!"},
    )
    yield make(
        "assets.path.name_of_a_folder",
        "SRC-03",
        "an inserted folder is named by its last component, trailing slash or not",
        "vfs",
        {"found": items(("a.txt", 2, 4, "L")), **SAFE},
        spec(folder(0, "insdir/", LOCAL), named(0, "insdir")),
        look=["a.txt"],
        more={"insdir/a.txt": b"ins!"},
    )
    yield make(
        "assets.path.roots",
        "SRC-03",
        "a path of separators only, and a bare drive, is refused with a line of its own for each (a root is not a "
        "folder or pack)",
        "pak",
        {**refused, "built": "re:is a root, not a folder or pack", "failed": "6"},
        spec(
            raw_pack(0, "/", LOCAL),
            raw_folder(0, "\\", LOCAL),
            raw_folder(0, "//", LOCAL),
            raw_pack(0, "C:", LOCAL),
            raw_folder(0, "C:/", LOCAL),
            raw_folder(0, "C:\\", LOCAL),
        ),
        look=["models/x/a.md2"],
    )
    yield make(
        "assets.path.trailing_backslash",
        "SRC-03",
        "a folder given with trailing backslashes is opened as one with slashes is",
        "vfs",
        {"found": items(("a.txt", 2, 4, "L")), **SAFE},
        spec(base("bd"), raw_folder(0, "sub/dir\\/\\", LOCAL)),
        look=["a.txt"],
        more={"bd/sub/dir/a.txt": b"ins!"},
    )
    yield make(
        "assets.path.a_file_is_not_a_folder",
        "SRC-03",
        "a folder path that names a file is refused, with the path",
        "vfs",
        {
            "found": items(("zz.txt", -1, -1, "-")),
            "built": "re:afile.txt is not a folder",
            "failed": "1",
            "thread": "0",
        },
        spec(folder(0, "afile.txt", LOCAL)),
        look=["zz.txt"],
        more={"afile.txt": b"x"},
    )
    long = "d" * (PACK_BOUND - 2 - 4) + ".pak"  # with "./" in front: PACK_BOUND characters
    yield make(
        "assets.path.at_the_bound",
        "SRC-03",
        "a pack path whose resolved form has the most characters allowed passes the bound (the file is not there)",
        "pak",
        {**refused, "built": "re:does not exist"},
        spec(raw_pack(0, long, LOCAL)),
        look=["models/x/a.md2"],
    )
    yield make(
        "assets.path.past_the_bound",
        "SRC-03",
        "a pack path whose resolved form has one character more is refused, with the resolved path (cut at the buffer),"
        " its length and the limit",
        "pak",
        {**refused, "built": f"re:the path +./{long} +has {len(long) + 3} characters, the limit is {PACK_BOUND}"},
        spec(raw_pack(0, long + "x", LOCAL)),
        look=["models/x/a.md2"],
    )
    folder_long = "d" * (BOUND - 2)  # with "./" in front: BOUND characters
    yield make(
        "assets.path.folder_at_the_bound",
        "SRC-03",
        "a folder path whose resolved form has the most characters allowed passes the bound (the folder is not there)",
        "pak",
        {**refused, "built": "re:does not exist"},
        spec(raw_folder(0, folder_long, LOCAL)),
        look=["models/x/a.md2"],
    )
    yield make(
        "assets.path.folder_past_the_bound",
        "SRC-03",
        "a folder path with one character more is refused, with the resolved path, its length and the limit",
        "pak",
        {**refused, "built": f"re:the path +./{folder_long}x +has {BOUND + 1} characters, the limit is {BOUND}"},
        spec(raw_folder(0, folder_long + "x", LOCAL)),
        look=["models/x/a.md2"],
    )
    name = "n" * 63
    yield make(
        "assets.path.long_folder_long_name",
        "SRC-03",
        "a folder whose path has the most characters allowed holds a file of a name of 63 characters, and it is found",
        "vfs",
        {"found": items((name, 2, 4, "L")), **SAFE},
        spec(home_folder(0, name, LOCAL, "long.bin", BOUND)),
        look=[name],
        more={"long.bin": b"ins!"},
    )


# ---- SRC-08: the list assembled again at a module's request ----


def reassemble_cases() -> Iterator[Case]:
    a_loose, a_mem = b"loose", b"from memory"
    yield make(
        "assets.reassemble.winner_changes",
        "SRC-08",
        "a source in front of the folders supplies a.txt; the spec then puts it behind them and "
        "KP_AssetSourcesReassemble has the list assembled again: the call returns 1 and prints nothing, the "
        "registration is called once more, and the same lookup now gives the folder's file",
        "vfs",
        {
            "found": items(("a.txt", 1, len(a_mem), "L")),
            "then": items(("a.txt", 1, len(a_loose), "L")),
            "returned": "1",
            "reassembled": "",
            "asm": "2",
            **SAFE,
        },
        spec(mem("a.txt", LOCAL, a_mem), src(0)),
        look=["a.txt"],
        more={"a.txt": a_loose},
        args={"then": spec(mem("a.txt", LOCAL, a_mem), src("end"))},
    )


# the fs.sources event of a reassembly of the host's registration, which lays a memory source and the registration's own
# marker: upstream's four entries and the source; the times are left out
SOURCES_DONE = (
    r"re:^why=reassemble result=done server=0 entries=5 modules=1 folders=0 packs=0 registrations=1 "
    r"refused=0 warnings=0 errors=0 $"
)


def reassemble_list_cases() -> Iterator[Case]:
    """what a reassembly lays and takes away: a pack, the server-origin filter, and the order of what it does"""
    pack_files = {"models/x/a.md2": b"model", "scripts/s.cfg": b"script"}
    ins = Pak([Entry(n, d) for n, d in pack_files.items()])
    other = mem("z.txt", LOCAL, "z")
    yield make(
        "assets.reassemble.pack_in_and_out",
        "SRC-08",
        "a pak a reassembly inserts is found and held open; the next reassembly without it closes it (the file is "
        "not held any more) and its files are gone",
        "vfs",
        {
            "found": items(("models/x/a.md2", -1, -1, "-"), ("scripts/s.cfg", -1, -1, "-")),
            "then": items(("models/x/a.md2", 2, 5, "L"), ("scripts/s.cfg", 2, 6, "L")),
            "returned": "1",
            "held": "01",
            "later": items(("models/x/a.md2", -1, -1, "-"), ("scripts/s.cfg", -1, -1, "-")),
            "laterreturned": "1",
            "laterheld": "10",
            "failed": "0",
        },
        spec(other, src(0)),
        look=list(pack_files),
        more={"ins.pak": ins.build()},
        args={
            "then": spec(other, pack(0, "ins.pak", LOCAL), src(0)),
            "later": spec(other, src(0)),
            "closes": "ins.pak",
        },
    )
    names = ["scripts/y.cfg", "scripts/m.cfg", "models/x/y.md2", "models/x/m.md2"]
    yield make(
        "assets.reassemble.server_filter_holds",
        "SRC-08",
        "after a reassembly the server-origin filter holds as at the first assembly: a config file of a folder or a "
        "source with the server's origin is found only by exec, a model file by every lookup",
        "vfs",
        {
            "found": items(*((n, -1, -1, "-") for n in names)),
            "then": items(
                ("scripts/y.cfg", -1, -1, "S"),
                ("scripts/m.cfg", -1, -1, "S"),
                ("models/x/y.md2", 2, 4, "S"),
                ("models/x/m.md2", 2, 4, "S"),
            ),
            "returned": "1",
            "failed": "0",
        },
        spec(other, src(0)),
        look=names,
        more={"sdir/scripts/y.cfg": b"yyyy", "sdir/models/x/y.md2": b"yyyy"},
        args={
            "then": spec(
                folder(0, "sdir", SERVER),
                mem("scripts/m.cfg", SERVER, "mmmm"),
                mem("models/x/m.md2", SERVER, "mmmm"),
                src(0),
            )
        },
    )
    yield make(
        "assets.reassemble.order",
        "SRC-08",
        "what a reassembly makes of the log, in order: the registration's assembly, the renderer's image free, and "
        "its own event, which says what it did; no game-folder event, and the collision map is marked to read its "
        "file again",
        "vfs",
        {
            "found": items(("a.txt", 1, 3, "L")),
            "then": items(("a.txt", 1, 6, "L")),
            "returned": "1",
            "stale": "1",
            "events": r"re:^host\.assets\.assembling host\.freeimages fs\.sources $",
            "sources": SOURCES_DONE,
            "failed": "0",
        },
        spec(mem("a.txt", LOCAL, "one"), src(0)),
        look=["a.txt"],
        args={"then": spec(mem("a.txt", LOCAL, "second"), src(0))},
    )
    yield make(
        "assets.reassemble.refused_event",
        "SRC-08",
        "a reassembly refused (the quit has begun) is one fs.sources event with the result refused and the problem, "
        "and the registration is not called again",
        "vfs",
        {
            "found": items(("a.txt", 1, 3, "L")),
            "then": items(("a.txt", 1, 3, "L")),
            "returned": "0",
            "reassembled": "asset sources: a reassembly is refused once the quit has begun ",
            "events": "fs.sources ",
            "sources": "why=reassemble result=refused problem='once the quit has begun' server=0 warnings=0 errors=0 ",
            "asm": "1",
            **SAFE,
        },
        spec(mem("a.txt", LOCAL, "one"), src(0)),
        look=["a.txt"],
        args={"then": spec(mem("a.txt", LOCAL, "second"), src(0)), "quit": "1"},
    )
    yield Case(
        "assets.reassemble.model_sound_cache",
        "SRC-08",
        "the existence of a player model's own sound is cached; a reassembly whose source brings the sound clears the "
        "cache: the model's sound is found after it, the male's before",
        b"",
        None,
        "n/a",
        engine=Ok(
            {
                "returned": "1",
                "before": "actors/player/male/pain25_1.wav",
                "after": "actors/player/mdlx/pain25_1.wav",
            }
        ),
        engine_loader="sound_model",
        path="sound/mem/modelsnd.dat",
        args={
            "assets": spec(other, src(0)),
            "then": spec(memfile("sound/actors/player/mdlx/pain25_1.wav", LOCAL, "sound/mem/modelsnd.dat"), src(0)),
        },
    )


def reassemble_map_case() -> Case:
    """a map loaded with flushmap 0, then the memory source supplies another map under its name and the list is
    assembled again: the collision map reads the name again, so the load that follows is the new file"""
    b = bsp_base()
    data = b.build()
    other = gen_bsp.two_rooms()
    return Case(
        "assets.reassemble.cm_reloads",
        "SRC-08",
        "a map loaded with flushmap 0, then a source supplies another map of the same name and the list is assembled "
        "again: the same name loaded again is the new file, not the cached one",
        data,
        None,
        "n/a",
        engine=Ok(
            {"returned": "1", "checksum": str(block_checksum(data)), "checksum_again": str(block_checksum(other))}
        ),
        engine_loader="cmap_reassemble",
        extras={"alt": other},
    )


def map_check_cases() -> Iterator[Case]:
    """the check of the map's file the registration makes after a change of the sources, for a client of another
    program's server (this program runs none): a drop ends the connection and leaves this program with no server to
    stop"""
    data = bsp_base().build()

    def case(name: str, doc: str, args: Mapping[str, str], expected: Mapping[str, str]) -> Case:
        return Case(
            f"assets.reassemble.map_check_{name}",
            "SRC-08",
            doc,
            data,
            None,
            "n/a",
            engine=Ok({"server": "00", **expected}),
            engine_loader="mapcheck",
            args=args,
        )

    yield case("same", "the file is the server's: the check passes", {"sum": "file"}, {"dropped": "0"})
    yield case(
        "differs",
        "the file is not the one the server checked: the connection ends with the precache's message, and no server of "
        "this program is involved",
        {"sum": "7"},
        {"dropped": "1", "msg": "re:^Local map version differs from server: -?[0-9]+ != '7'"},
    )
    yield case(
        "missing",
        "the file is not there (a source hides it): the same message, with checksum 0",
        {"sum": "7", "missing": "1"},
        {"dropped": "1", "msg": "re:^Local map version differs from server: 0 != '7'"},
    )


def reassemble_sound_case(
    name: str,
    doc: str,
    wanted: Mapping[str, str],
    first: bytes,
    second: bytes,
    *,
    map_in_play: bool = False,
) -> Case:
    """a sound registered as a module registers one and loaded from the first file, which the memory source supplies
    under its name; the spec then supplies the same name from the second, and KP_AssetSourcesReassemble is called
    (loader sound_reassemble): what the sound holds before the call, right after it, and once it is started"""
    key = name.rsplit(".", 1)[1]  # the files of one case are its own: the cases share the folder
    name_in_game = f"sound/mem/{key}.wav"
    return Case(
        name,
        "SRC-08",
        doc,
        first,
        None,
        "n/a",
        engine=Ok({"returned": "1", "same": "1", **wanted}),
        engine_loader="sound_reassemble",
        path=f"sound/mem/{key}_a.dat",
        files={f"sound/mem/{key}_b.dat": second},
        args={
            "assets": spec(memfile(name_in_game, LOCAL, f"sound/mem/{key}_a.dat"), src(0)),
            "then": spec(memfile(name_in_game, LOCAL, f"sound/mem/{key}_b.dat"), src(0)),
            "sound": name_in_game,
            **({"map": "1"} if map_in_play else {}),
        },
    )


def reassemble_sound_cases() -> Iterator[Case]:
    short, long = wav.simple(300, rate=RATE), wav.simple(700, rate=RATE)
    yield reassemble_sound_case(
        "assets.reassemble.sound_refused_loads",
        "a sound the sources refuse (not a WAV file) is refused once and not tried again; after the reassembly the "
        "name is supplied by a good file and the same sound loads it when it is started",
        {"before": "-1", "refused": "100", "after": "-1", "started": "700", "console": "re:rejected"},
        b"not a wave file",
        long,
    )
    yield reassemble_sound_case(
        "assets.reassemble.sound_handle_plays",
        "the handle S_RegisterSound gave before the reassembly is the sound's after it, and starting it plays the new "
        "file: the data freed by the call is loaded again from the new list when the sound is first played",
        {"before": "300", "refused": "000", "after": "-1", "started": "700"},
        short,
        long,
    )
    yield reassemble_sound_case(
        "assets.reassemble.sound_with_map",
        "with a map in play the sound is loaded again by the call itself, at once, from the new file",
        {"before": "300", "refused": "000", "after": "700", "started": "700"},
        short,
        long,
        map_in_play=True,
    )


def cases() -> Iterator[Case]:
    yield from sound_cases()
    yield from order_cases()
    yield from rank_cases()
    yield from origin_cases()
    yield from bad_cases()
    yield from insert_cases()
    yield from path_cases()
    yield from stream_cases()
    yield from gamedir_cases()
    yield from gamedir_removed_cases()
    yield from read_cases()
    yield from reassemble_cases()
    yield from reassemble_sound_cases()
    yield from reassemble_list_cases()
    yield from map_check_cases()
    yield reassemble_map_case()
