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
"""vfs.py: what the file system says of a file it finds: the rank of the game folder it is in (the rank replacements by
name go by: FS_FileGamedir), and the origin exec gives it, which says whether a server could have sent it. VFS-01: the
rank of a file in a pak and a loose file of one game folder, of a later game folder, of a link, and of a name that is
not there. VFS-02: the origin of a loose file (one of a type the game downloads, the file a download writes while it
arrives, a file a redownload moved aside, one of neither), of a file in a pak, in a downloaded pak and of a link's file.
Each name is reported as name=rank:length:origin (rank: 1 for the case's game folder, 2 for the folder mounted after it,
0 for a link, -1 for none; origin: S a server could have sent it, L not, - no such file). VFS-03: a name the files of a
server's level tie (fs_store.c) opens the store's content before the folders, a link and a module's source, ranked as
the game folder in play and run by exec as the server's; with its store file gone it is not found at all."""

from collections.abc import Iterator, Sequence
from dataclasses import replace

from loaders.cases import Case, Ok
from loaders.cases.pak import make as pak_make
from loaders.formats.memsource import LOCAL, mem, spec, src
from loaders.formats.pak import Entry, Pak


def make(
    name: str,
    part: str,
    doc: str,
    expected: Sequence[tuple[str, int, int, str]],
    *,
    pak: Pak | None = None,
    more: dict[str, bytes] | None = None,
    marker: Sequence[str] = (),
    over: str = "",
    link: str = "",
    tie: str = "",
    tiegone: str = "",
    assets: str = "",
) -> Case:
    """a case of the folder's files (pak0.pak holds pak, the files beside it more), the names to ask about and what is
    said of each: (name, rank, length, origin); over: the folder mounted after the case's, link: the name of a link to
    the folder's linked/ folder; tie: NAME:FILE,... the names tied to the content of the case's files, tiegone: names
    tied to content the store does not hold; assets: the asset sources' spec (memsource.py)"""
    case = pak_make(
        name,
        part,
        doc,
        Ok({"found": ",".join(f"{n}={r}:{length}:{o}" for n, r, length, o in expected)}),
        "n/a",
        pak or Pak(),
        look=[n for n, _, _, _ in expected],
        marker=marker,
        more=more,
    )
    args = {
        k: v for k, v in (("over", over), ("link", link), ("tie", tie), ("tiegone", tiegone), ("assets", assets)) if v
    }
    return replace(case, engine_loader="vfs", args={**case.args, **args})


def body(name: str) -> bytes:
    """the bytes of a file: its own name, so that its length tells which file was found"""
    return name.encode()


def rank_cases() -> Iterator[Case]:
    yield make(
        "vfs.rank.pak_and_loose_share_the_folder",
        "VFS-01",
        "a file in pak0 and a loose file of one game folder have its rank; a name that is not there has -1",
        [("a.txt", 1, 5, "L"), ("b.txt", 1, 5, "L"), ("none.txt", -1, -1, "-")],
        pak=Pak([Entry("a.txt", body("a.txt"))]),
        more={"b.txt": body("b.txt")},
    )
    yield make(
        "vfs.rank.later_folder_wins",
        "VFS-01",
        "a file only in a later game folder has its rank, and one in both is the later one's (its length)",
        [("c.txt", 2, 5, "L"), ("both.txt", 2, 8, "L")],
        more={"both.txt": b"one", "over/c.txt": body("c.txt"), "over/both.txt": b"eight888"},
        over="over",
    )
    yield make(
        "vfs.rank.pak_of_the_earlier_folder",
        "VFS-01",
        "a file in the earlier folder's pak is that folder's, though a later folder holds other files",
        [("a.txt", 1, 5, "L"), ("c.txt", 2, 5, "L")],
        pak=Pak([Entry("a.txt", body("a.txt"))]),
        more={"over/c.txt": body("c.txt")},
        over="over",
    )
    yield make(
        "vfs.rank.link_is_zero",
        "VFS-01",
        "the file of a link has rank 0; a name the link covers but its folder lacks is not found",
        [("lnk1/x.txt", 0, 5, "L"), ("lnk1/none.txt", -1, -1, "-")],
        more={"linked/x.txt": body("x.txt")},
        link="lnk1/",
    )
    yield make(
        "vfs.rank.link_before_the_path",
        "VFS-01",
        "a link is tried before the search path: the name is found only through it",
        [("lnk2/y.txt", 0, 5, "L")],
        pak=Pak([Entry("lnk2/y.txt", b"pak!!!")]),
        more={"lnk2/y.txt": b"loose", "linked/y.txt": body("y.txt")},
        link="lnk2/",
    )
    yield make(
        "vfs.rank.downloaded_config_has_none",
        "VFS-01",
        "the config file of a downloaded pak has no rank, and no length of FS_LoadFile: only exec finds it",
        [("default.cfg", -1, -1, "S")],
        more={"pak1.pak": Pak([Entry("default.cfg", b"set a 1\n")]).build()},
        marker=["pak1.pak"],
    )


def origin_cases() -> Iterator[Case]:
    loose = {
        "maps/x.bsp": "S",  # a type the game downloads
        "models/x/a.md2": "S",
        "players/skinfolder.txt": "S",
        "x.pak": "S",
        "scripts/y.cfg": "L",  # a type it does not
        "x.txt": "L",
        "maps/x.bsp.tmp": "S",  # the file a download writes while it arrives
        "z.tm2": "S",
        "maps/w.bsp.new": "S",  # a pak waiting for the next start, as it is for a type the game downloads
        "q.new": "L",
        "maps/v.bsp.bak": "S",  # a file a redownload moved aside
        "maps/u.bsp.bak12": "S",
        "maps/t.bsp.bakx": "L",
        "y.bak": "L",
    }
    yield make(
        "vfs.origin.loose_files",
        "VFS-02",
        "loose files: the types the game downloads and a download's .tmp, .new and .bak are a server's, others not",
        [(n, 1, len(body(n)), o) for n, o in loose.items()],
        more={n: body(n) for n in loose},
    )
    yield make(
        "vfs.origin.loose_files_upper_case",
        "VFS-02",
        "a loose file asked for in other letters than it is spelt in: the same origin",
        [("MAPS/X.BSP", 1, 10, "S"), ("SCRIPTS/Y.CFG", 1, 13, "L")],
        more={"maps/x.bsp": b"maps/x.bsp", "scripts/y.cfg": b"scripts/y.cfg"},
    )
    yield make(
        "vfs.origin.pak",
        "VFS-02",
        "a file in a pak that did not arrive by download is the player's, whatever its type",
        [("maps/p.bsp", 1, 10, "L"), ("scripts/p.cfg", 1, 13, "L")],
        pak=Pak([Entry("maps/p.bsp", body("maps/p.bsp")), Entry("scripts/p.cfg", body("scripts/p.cfg"))]),
    )
    yield make(
        "vfs.origin.downloaded_pak",
        "VFS-02",
        "a file in a downloaded pak is a server's, and its config file is found by exec only",
        [("maps/p.bsp", 1, 10, "S"), ("scripts/p.cfg", -1, -1, "S")],
        pak=Pak([Entry("maps/p.bsp", body("maps/p.bsp")), Entry("scripts/p.cfg", body("scripts/p.cfg"))]),
        marker=["pak0.pak"],
    )
    yield make(
        "vfs.origin.loose_over_downloaded_pak_config",
        "VFS-02",
        "a loose file of the name of a downloaded pak's config file is the one found, as a loose file: the player's",
        [("scripts/p.cfg", 1, 13, "L")],
        pak=Pak([Entry("scripts/p.cfg", b"in the pak")]),
        more={"scripts/p.cfg": body("scripts/p.cfg")},
        marker=["pak0.pak"],
    )
    yield make(
        "vfs.origin.link_files",
        "VFS-02",
        "the file of a link has the origin of a loose file by the name asked for (a link covers the names that start "
        "with its own): a pak in the root, a .tmp and a .bak of a pak are a server's",
        [
            ("lnk3x.pak", 0, 5, "S"),
            ("lnk3x.tmp", 0, 5, "S"),
            ("lnk3x.pak.bak3", 0, 5, "S"),
            ("lnk3x.txt", 0, 5, "L"),
            ("lnk3x.bak", 0, 5, "L"),
        ],
        more={f"linked/{n}": b"12345" for n in ("x.pak", "x.tmp", "x.pak.bak3", "x.txt", "x.bak")},
        link="lnk3",
    )


def tie_cases() -> Iterator[Case]:
    tied = {"tied/a.txt": b"the server's a", "tied/b.txt": b"the server's b", "tied/z.txt": b"the server's z"}
    yield make(
        "vfs.tie.before_the_folder_and_its_pak",
        "VFS-03",
        "a tied name opens the store's content, not the pak's or the loose file of that name; exec runs it as the "
        "server's; a name not tied is the folder's",
        [("a.txt", 1, 14, "S"), ("B.TXT", 1, 14, "S"), ("c.txt", 1, 5, "L")],
        pak=Pak([Entry("a.txt", body("a.txt"))]),
        more={"b.txt": body("b.txt"), "c.txt": body("c.txt"), **tied},
        tie="a.txt:tied/a.txt,b.txt:tied/b.txt",
    )
    yield make(
        "vfs.tie.player_config_runs_as_the_server",
        "VFS-03",
        "a tied name over the player's own config file: exec reads the store's content and runs it as the server's",
        [("x.cfg", 1, 14, "S")],
        more={"x.cfg": b"bind x quit", **tied},
        tie="x.cfg:tied/a.txt",
    )
    yield make(
        "vfs.tie.before_a_link",
        "VFS-03",
        "a tied name a link covers opens the store's content, ranked as the game folder in play, not as a link's file",
        [("lnk3/z.txt", 1, 14, "S")],
        more={"linked/z.txt": body("z.txt"), **tied},
        link="lnk3/",
        tie="lnk3/z.txt:tied/z.txt",
    )
    yield make(
        "vfs.tie.store_file_gone",
        "VFS-03",
        "a tied name whose content the store does not hold is not found, though the folder has a file of that name",
        [("b.txt", -1, -1, "-")],
        more={"b.txt": body("b.txt")},
        tiegone="b.txt",
    )
    yield make(
        "vfs.tie.rank_of_the_folder_in_play",
        "VFS-03",
        "with a later game folder mounted, a tied name ranks as that folder",
        [("a.txt", 2, 14, "S"), ("c.txt", 2, 5, "L")],
        more={"over/c.txt": body("c.txt"), **tied},
        over="over",
        tie="a.txt:tied/a.txt",
    )
    yield make(
        "vfs.tie.before_a_module_source",
        "VFS-03",
        "a tied name opens the store's content before a module's source in front of the folders",
        [("a.txt", 1, 14, "S"), ("m.txt", 1, 11, "L")],
        more=tied,
        tie="a.txt:tied/a.txt",
        assets=spec(mem("a.txt", LOCAL, "from memory"), mem("m.txt", LOCAL, "memory only"), src(0)),
    )


def cases() -> Iterator[Case]:
    yield from rank_cases()
    yield from origin_cases()
    yield from tie_cases()
