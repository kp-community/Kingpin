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
"""pak.py: pak files on the engine's loader (FS_LoadPackFile, through the mounting of a game folder): the header, the
directory, the entries, the pak that arrived by download (a marker file beside it) and the order the search path reads
paks and loose files in. Each case's folder holds the pak (and more files beside it); the names in its look.txt are
looked up through the search path, and the files found (name=length:sha8), the names only exec finds, and the number of
files a downloaded pak ignored are what the loader reports."""

from collections.abc import Iterator, Sequence

from loaders.cases import BESIDE, Case, Expect, Ok, Refuse
from loaders.formats.pak import INT_MAX, INT_MIN, MAX_FILES, NAME_SIZE, Entry, Pak, content, found

NOT_PACK = r"is not a packfile and is not used"
WHOLE = r"has a directory that is not a whole number of entries and is not used"
TOO_MANY = r"has too many files and is not used"
DIR_OUTSIDE = r"has a directory outside the file and is not used"
FILE_OUTSIDE = r"has a file outside it and is not used"


def ok(
    files: Sequence[tuple[str, bytes]] = (),
    execs: Sequence[str] = (),
    ignored: int = 0,
    of: int = 0,
    refused: int = 0,
) -> Ok:
    """the pak is mounted: the files a lookup finds, the names only exec finds, the downloaded pak's ignored count (of
    how many) and the paks refused; the console holds nothing else unless a pak was refused"""
    fields = {
        "files": found(files),
        "exec": ",".join(execs) or "-",
        "ignored": str(ignored),
        "of": str(of),
        "refused": str(refused),
    }
    return Ok(fields if refused else {**fields, "console": ""})


def make(  # noqa: PLR0917 (a case is named, described, expected, and has files beside it)
    name: str,
    part: str,
    doc: str,
    engine: Expect,
    was: str,
    p: Pak | None = None,
    *,
    data: bytes | None = None,
    look: Sequence[str] = (),
    marker: Sequence[str] = (),
    more: dict[str, bytes] | None = None,
    leaf: str = "pak0.pak",
    known: str = "",
) -> Case:
    """a case of one pak (or the bytes in data) named leaf in its folder, the names to look up, the paks to mark as
    downloaded and the files beside it"""
    built = data if data is not None else (p or Pak()).build()
    files = {BESIDE + k: v for k, v in {"look.txt": "\n".join(look).encode(), **(more or {})}.items()}
    return Case(
        name,
        part,
        doc,
        built,
        None,
        was,
        engine=engine,
        engine_loader="pak",
        folder="paks",
        ext="pak",
        leaf=leaf,
        files=files,
        args={"marker": ",".join(marker)} if marker else {},
        known=known,
    )


def entries(names: Sequence[str], size: int = 8) -> Pak:
    """a pak holding a file for each name, each of the file's own name's bytes"""
    return Pak([Entry(n, content(n, size)) for n in names])


def kept(p: Pak, names: Sequence[str] | None = None) -> list[tuple[str, bytes]]:
    """the files a lookup of the names (all of the pak's) finds in the pak as built"""
    found = p.found_entries()
    return [(n, e.data) for n in (names or p.names()) if (e := found.get(n.lower()))]


# ---- PAK-01: the header ----


def header_cases() -> Iterator[Case]:
    p = entries(["models/gen/x.md2"])
    data = p.build()
    yield make("pak.header.valid", "PAK-01", "a pak of one file", ok(kept(p)), "accept", p, look=p.names())
    for n in (0, 1, 4, 8, 11):
        yield make(
            f"pak.header.length_{n}",
            "PAK-01",
            f"the first {n} bytes of a pak: the header is not whole",
            Refuse(NOT_PACK),
            "fatal",
            data=data[:n],
        )
    for ident in (b"PACL", b"pack", b"KCAP", b"\0\0\0\0", b"IWAD", b"IDP2", b"PAC\0", b"APCK"):
        label = ident.hex()
        yield make(
            f"pak.header.ident_{label}",
            "PAK-01",
            f"a pak that starts with {ident!r}",
            Refuse(NOT_PACK),
            "fatal",
            data=ident + data[4:],
        )


# ---- PAK-02: the directory ----


def counted(count: int) -> Pak:
    return entries([f"models/n{i:04d}.md2" for i in range(count)], 4)


def directory_cases() -> Iterator[Case]:
    for count in (0, 1, 2, 10, 11, 100, 101, 1000, MAX_FILES):
        p = counted(count)
        yield make(
            f"pak.dir.entries_{count}",
            "PAK-02",
            f"a pak of {count} files",
            ok(kept(p)),
            "accept",
            p,
            look=p.names(),
        )
    for count in (MAX_FILES + 1, MAX_FILES + 2, 5000):
        yield make(
            f"pak.dir.entries_{count}",
            "PAK-02",
            f"a pak of {count} files",
            Refuse(TOO_MANY),
            "fatal",
            counted(count),
        )
    for dirlen in ((MAX_FILES + 1) * 64, 0x7FFFFFC0):
        yield make(
            f"pak.dir.length_{dirlen}_no_directory",
            "PAK-02",
            f"a header that says its directory is {dirlen} bytes: more files than a pak holds, and no directory",
            Refuse(TOO_MANY),
            "fatal",
            data=Pak(header={"dirofs": 12, "dirlen": dirlen}).build(),
        )
    p = entries(["models/gen/x.md2", "sound/gen/x.wav", "pics/gen/x.pcx"])
    for extra in (1, 2, 63, 65, 100, 127):
        yield make(
            f"pak.dir.length_not_a_multiple_plus_{extra}",
            "PAK-02",
            f"a directory of 3 entries and {extra} bytes more",
            Refuse(WHOLE),
            "accept",
            p,
            data=Pak(p.entries, trailing=bytes(extra), header={"dirlen": 3 * 64 + extra}).build(),
            look=p.names(),
            known="D-12",
        )
    for dirlen in (1, 63, 65):
        yield make(
            f"pak.dir.length_{dirlen}_no_entries",
            "PAK-02",
            f"a pak whose directory is {dirlen} bytes",
            Refuse(WHOLE),
            "accept",
            data=Pak(trailing=bytes(dirlen), header={"dirlen": dirlen}).build(),
            known="D-12",
        )
    for dirlen in (-1, -64, -65, INT_MIN, INT_MAX):
        label = f"{dirlen}".replace("-", "minus_")
        yield make(
            f"pak.dir.length_{label}",
            "PAK-02",
            f"a header that says its directory is {dirlen} bytes",
            Refuse(WHOLE),
            "accept-unsafe",
            data=p.build({"dirlen": dirlen}),
        )
    data = p.build()
    for label, ofs in (
        ("at_the_end", len(data)),
        ("one_entry_short", len(data) - 63),
        ("minus_1", -1),
        ("int_min", INT_MIN),
        ("int_max", INT_MAX),
        ("past_the_file", len(data) + 1000),
    ):
        yield make(
            f"pak.dir.offset_{label}",
            "PAK-02",
            f"a pak whose directory starts at {ofs} ({len(data)} bytes in the file)",
            Refuse(DIR_OUTSIDE),
            "accept-unsafe",
            data=p.build({"dirofs": ofs}),
        )
    yield make(
        "pak.dir.last_byte_cut",
        "PAK-02",
        "a pak without the last byte of its directory",
        Refuse(DIR_OUTSIDE),
        "accept-unsafe",
        data=data[:-1],
    )
    yield make(
        "pak.dir.header_only_with_entries",
        "PAK-02",
        "the 12 bytes of a pak's header, which says it has a directory",
        Refuse(DIR_OUTSIDE),
        "accept-unsafe",
        data=data[:12],
    )
    empty = Pak()
    yield make(
        "pak.dir.empty_offset_at_the_end",
        "PAK-02",
        "a pak of no files whose directory offset is the file's length",
        ok(),
        "accept",
        data=empty.build({"dirofs": 12}),
    )
    yield make(
        "pak.dir.empty_offset_past_the_end",
        "PAK-02",
        "a pak of no files whose directory offset is past the file's end",
        Refuse(DIR_OUTSIDE),
        "accept-unsafe",
        data=empty.build({"dirofs": 13}),
    )
    first = Pak(p.entries, directory_first=True)
    yield make(
        "pak.dir.before_the_files",
        "PAK-02",
        "a pak whose directory comes right after the header, before the files",
        ok(kept(p)),
        "accept",
        data=first.build(),
        look=p.names(),
    )
    gap = Pak(p.entries, gap=b"gap bytes")
    yield make(
        "pak.dir.gap_before_the_directory",
        "PAK-02",
        "a pak with bytes between the last file and the directory",
        ok(kept(p)),
        "accept",
        data=gap.build(),
        look=p.names(),
    )
    yield make(
        "pak.dir.trailing_bytes",
        "PAK-02",
        "a pak with bytes after the directory",
        ok(kept(p)),
        "accept",
        data=Pak(p.entries, trailing=b"trailing").build(),
        look=p.names(),
    )


# ---- PAK-03: the entries ----

FOLDERS = ("models", "players/male_x", "sound", "pics", "textures", "sprites", "env", "maps", "")


def entry_cases() -> Iterator[Case]:
    for folder in FOLDERS:
        name = f"{folder}/gen/x.dat" if folder else "x.dat"
        p = entries([name])
        yield make(
            f"pak.entry.folder_{folder.split('/')[0] or 'root'}",
            "PAK-03",
            f"a pak whose file is {name}",
            ok(kept(p)),
            "accept",
            p,
            look=p.names(),
        )
    names = [(f"{f}/gen/x{i}.dat" if f else f"x{i}.dat") for i, f in enumerate(FOLDERS)]
    p = entries(names)
    yield make(
        "pak.entry.every_folder",
        "PAK-03",
        "a pak with a file in each folder the game keeps files in, and one in the root",
        ok(kept(p)),
        "accept",
        p,
        look=names,
    )
    upper = Pak(
        [
            Entry("MODELS/GEN/X.MD2", content("a", 8)),
            Entry("Sound/Gen/Y.Wav", content("b", 8)),
            Entry("PICS/GEN/z.pcx", content("c", 8)),
        ]
    )
    lower = ["models/gen/x.md2", "sound/gen/y.wav", "pics/gen/z.pcx"]
    yield make(
        "pak.entry.upper_case_names",
        "PAK-03",
        "a pak whose names are in upper and mixed case, looked up in lower case",
        ok([(n, e.data) for n, e in zip(lower, upper.entries, strict=True)]),
        "accept",
        upper,
        look=lower,
    )
    yield make(
        "pak.entry.looked_up_in_upper_case",
        "PAK-03",
        "a pak whose names are in lower case, looked up in upper case",
        ok([("MODELS/GEN/X.MD2", content("models/gen/x.md2", 8))]),
        "accept",
        entries(["models/gen/x.md2"]),
        look=["MODELS/GEN/X.MD2"],
    )
    # the name field is 56 bytes: 55 characters and the end
    for length in (1, 54, 55):
        name = ("m/" + "a" * length)[:length]
        p = entries([name, "after.dat"])
        yield make(
            f"pak.entry.name_{length}_characters",
            "PAK-03",
            f"a pak whose first file has a name of {length} characters, and a file after it",
            ok(kept(p)),
            "accept",
            p,
            look=p.names(),
        )
    full = bytes(range(0x41, 0x41 + NAME_SIZE))
    p = Pak([Entry("", content("full", 8), raw=full), Entry("after.dat", content("after.dat", 8))])
    cut = full[: NAME_SIZE - 1].decode()
    yield make(
        "pak.entry.name_without_an_end",
        "PAK-03",
        "a pak whose first name fills its 56 bytes with no zero: the name is its first 55 characters",
        ok([(cut, p.entries[0].data), ("after.dat", p.entries[1].data)]),
        "accept",
        p,
        look=[cut, "after.dat"],
    )
    p = Pak([Entry("same.dat", b"first one"), Entry("SAME.dat", b"second one")])
    yield make(
        "pak.entry.same_name_twice",
        "PAK-03",
        "a pak with two files of one name, the second in other letters: the first is the one found",
        ok([("same.dat", b"first one")]),
        "accept",
        p,
        look=["same.dat"],
    )
    p = Pak([Entry("empty.dat", b""), Entry("after.dat", b"after")])
    yield make(
        "pak.entry.no_bytes",
        "PAK-03",
        "a pak with a file of no bytes",
        ok(kept(p)),
        "accept",
        p,
        look=p.names(),
    )
    # an entry inside the file in other places
    size = len(Pak([Entry("a.dat", b"alpha"), Entry("b.dat", b"bravo")]).build())
    cases = (
        ("over_the_header", 0, 12, "the pak's own header"),
        ("over_the_directory", size - 128, 128, "the directory"),
        ("of_the_whole_file", 0, size, "the whole file"),
        ("last_byte", size - 1, 1, "the last byte"),
        ("at_the_end_no_bytes", size, 0, "the end of the file, no bytes"),
        ("same_bytes_as_another", 12, 5, "the bytes of the first file"),
    )
    for label, pos, length, doc in cases:
        p = Pak([Entry("a.dat", b"alpha"), Entry("b.dat", b"bravo", pos=pos, length=length)])
        built = p.build()
        yield make(
            f"pak.entry.inside_{label}",
            "PAK-03",
            f"a pak whose second file is {doc}",
            ok([("a.dat", b"alpha"), ("b.dat", p.data_of("b.dat", built))]),
            "accept",
            p,
            look=["a.dat", "b.dat"],
        )


def outside_cases() -> Iterator[Case]:
    good = [Entry("a.dat", b"alpha"), Entry("c.dat", b"charlie")]
    size = len(Pak([*good, Entry("b.dat", b"bravo")]).build())
    for label, pos, length, doc in (
        ("length_one_past", size - 5, 6, "its length runs one byte past the end"),
        ("position_past", size + 1, 0, "its position is one past the end"),
        ("position_far", 0x100000, 5, "its position is far past the end"),
        ("position_minus_1", -1, 5, "its position is -1"),
        ("position_int_min", INT_MIN, 5, "its position is INT_MIN"),
        ("position_int_max", INT_MAX, 0, "its position is INT_MAX"),
        ("length_minus_1", 12, -1, "its length is -1"),
        ("length_int_min", 12, INT_MIN, "its length is INT_MIN"),
        ("length_int_max", 12, INT_MAX, "its length is INT_MAX"),
        ("both_large", INT_MAX, INT_MAX, "its position and length are INT_MAX"),
    ):
        bad = Entry("b.dat", b"bravo", pos=pos, length=length)
        for where, order in (("first", [bad, *good]), ("middle", [good[0], bad, good[1]]), ("last", [*good, bad])):
            if label not in ("length_one_past", "position_far") and where != "last":
                continue
            p = Pak(order)
            yield make(
                f"pak.entry.outside_{label}_{where}",
                "PAK-03",
                f"a pak of three files, the {where} of which is outside the file: {doc}",
                Refuse(FILE_OUTSIDE),
                "accept",
                p,
                look=["a.dat", "c.dat"],
                known="D-12",
            )
    # the boundary that is inside
    last = Pak([*good, Entry("b.dat", b"bravo")])
    yield make(
        "pak.entry.ends_at_the_end_of_the_file",
        "PAK-03",
        "a pak whose last file ends exactly where the directory begins and whose directory ends the file",
        ok(kept(last)),
        "accept",
        last,
        look=last.names(),
    )
    yield make(
        "pak.entry.no_bytes_at_the_end",
        "PAK-03",
        "a pak with a file of no bytes whose position is the file's length",
        ok([("a.dat", b"alpha"), ("e.dat", b"")]),
        "accept",
        Pak(
            [
                Entry("a.dat", b"alpha"),
                Entry("e.dat", b"", pos=len(Pak([Entry("a.dat", b"alpha"), Entry("e.dat")]).build()), length=0),
            ]
        ),
        look=["a.dat", "e.dat"],
    )


def cases() -> Iterator[Case]:
    yield from header_cases()
    yield from directory_cases()
    yield from entry_cases()
    yield from outside_cases()
    yield from downloaded_cases()
    yield from order_cases()


# ---- PAK-04: a pak that arrived by download ----

# the folders each type of download is kept in (FS_DownloadAllowed)
MODEL_FOLDERS = ("models", "players", "sprites")
MESH_FOLDERS = ("models", "players")
NEW_MODEL_TYPES = (".glb", ".md3", ".frames", ".eject")  # hidden in a downloaded pak while an original is installed
IMAGE_FOLDERS = ("textures", "env", "pics", "models", "players", "sprites")
TYPES: tuple[tuple[str, tuple[str, ...]], ...] = (
    (".bsp", ("maps",)),
    *((e, MODEL_FOLDERS) for e in (".md2", ".mdx", ".sp2")),
    *((e, MESH_FOLDERS) for e in NEW_MODEL_TYPES),
    *((e, IMAGE_FOLDERS) for e in (".tga", ".pcx", ".png", ".jpg")),
    *((e, ("sound",)) for e in (".wav", ".ogg")),
)


def one(name: str, look: str | None = None) -> tuple[Pak, str]:
    """a pak of one file: the file's name and the name to look it up by"""
    return entries([name]), look or name


def downloaded(
    name: str, doc: str, p: Pak, look: Sequence[str], engine: Expect, *, was: str = "n/a", **kw: object
) -> Case:
    return make(name, "PAK-04", doc, engine, was, p, look=look, marker=["pak0.pak"], **kw)  # type: ignore[arg-type]


def downloaded_cases() -> Iterator[Case]:
    # every type of download in each of its folders: kept, found as any file is
    for ext, folders in TYPES:
        for folder in folders:
            name = f"{folder}/gen/x{ext}"
            p, look = one(name)
            yield downloaded(
                f"pak.download.keeps_{ext[1:]}_in_{folder}",
                f"a downloaded pak with {name}",
                p,
                [look],
                ok(kept(p)),
            )
    p, look = one("x.pak")
    yield downloaded("pak.download.keeps_pak_in_the_root", "a downloaded pak with x.pak", p, [look], ok(kept(p)))
    for name in ("players/male_x/skinfolder.txt", "players/male_x/extras.txt", "players/skinfolder.txt"):
        p, look = one(name)
        yield downloaded(
            f"pak.download.keeps_{name.rsplit('/', 1)[1].replace('.', '_')}_{name.count('/')}",
            f"a downloaded pak with {name}",
            p,
            [look],
            ok(kept(p)),
        )
    # the letters of a name and its type do not matter
    for name, low in (
        ("MAPS/GEN/X.BSP", "maps/gen/x.bsp"),
        ("Models/Gen/X.Md2", "models/gen/x.md2"),
        ("players/male_x/SkinFolder.TXT", "players/male_x/skinfolder.txt"),
        ("X.PAK", "x.pak"),
    ):
        p = entries([name])
        yield downloaded(
            f"pak.download.keeps_{low.rsplit('/', 1)[-1].replace('.', '_')}_in_upper_case",
            f"a downloaded pak with {name}",
            p,
            [low],
            ok([(low, p.entries[0].data)]),
        )
    # a file that is not a download type but may be a mod's config: kept for exec only, which reads it as the server's
    for label, name in (
        ("cfg_in_the_root", "default.cfg"),
        ("cfg_in_a_folder", "maps/gen/x.cfg"),
        ("cfg_upper_case", "DEFAULT.CFG"),
        ("bat", "run.bat"),
        ("script", "tools/setup.sh"),
        ("no_type", "readme"),
        ("no_type_in_a_folder", "maps/gen/readme"),
        ("other_text", "players/male_x/notes.txt"),
        ("skinfolder_in_models", "models/skinfolder.txt"),
        ("bsp_in_the_root", "x.bsp"),
        ("bsp_in_models", "models/x.bsp"),
        ("wav_in_maps", "maps/x.wav"),
        ("md2_in_sound", "sound/x.md2"),
        ("tga_in_maps", "maps/x.tga"),
        ("tga_in_the_root", "x.tga"),
        ("pak_in_a_folder", "maps/x.pak"),
        ("type_in_a_folder_name", "maps/x.bsp/readme"),
        ("program_type_before_the_name", "x.dll.cfg"),
        ("program_type_in_a_folder_name", "x.dll/readme"),
        ("a_dot_only", "maps/gen/x."),
        ("hidden", ".config"),
    ):
        p, look = one(name)
        yield downloaded(
            f"pak.download.exec_only_{label}",
            f"a downloaded pak with {name}: not a file the game downloads, kept for exec",
            p,
            [look],
            ok(execs=[look]),
        )
    # a program or anything that leaves the game folders is ignored
    for label, name in (
        ("dll", "gamex86.dll"),
        ("dll_in_a_folder", "gamedll/gamex86.dll"),
        ("dll_upper_case", "GAME.DLL"),
        ("exe", "tools/run.exe"),
        ("so", "game.so"),
        ("dylib", "game.dylib"),
        ("dll_beside_the_types", "models/gen/x.dll"),
    ):
        p, look = one(name)
        yield downloaded(
            f"pak.download.ignores_{label}",
            f"a downloaded pak with {name}: a program",
            p,
            [look],
            ok(ignored=1, of=1),
        )
    for label, name in (
        ("dot_dot", "../x.tga"),
        ("dot_dot_inside", "maps/../x.bsp"),
        ("dot_dot_in_a_name", "textures/a..b.tga"),
        ("dot_dot_alone", ".."),
        ("three_dots", "textures/.../x.tga"),
        ("leading_slash", "/x.tga"),
        ("leading_slash_folder", "/textures/x.tga"),
        ("backslash_leading", "\\x.tga"),
        ("backslash", "maps\\x.bsp"),
        ("colon", "textures/x:y.tga"),
        ("drive", "c:x.tga"),
        ("config_dot_dot", "../autoexec.cfg"),
    ):
        p = entries([name])
        yield downloaded(
            f"pak.download.ignores_{label}",
            f"a downloaded pak with {name!r}: a name that can leave the game folders",
            p,
            [],
            ok(ignored=1, of=1),
        )
    p = Pak([Entry("", b"nameless")])
    yield downloaded(
        "pak.download.ignores_empty_name", "a downloaded pak with a file with no name", p, [], ok(ignored=1, of=1)
    )
    # a pak of every kind: the count says how many were left out
    names = [
        "maps/a.bsp",
        "models/a.md2",
        "default.cfg",
        "gamex86.dll",
        "../b.tga",
        "sound/a.wav",
        "pics/a.pcx",
        "run.bat",
        "textures/a.tga",
        "tools/a.exe",
        "/c.wav",
        "readme",
    ]
    p = entries(names)
    safe = [n for n in names if ".." not in n and not n.startswith("/")]
    kept_names = ["maps/a.bsp", "models/a.md2", "sound/a.wav", "pics/a.pcx", "textures/a.tga"]
    execs = ["default.cfg", "run.bat", "readme"]
    yield downloaded(
        "pak.download.mixed",
        "a downloaded pak of twelve names: five downloads, three for exec, a program, an exe, and two names that "
        "leave the game folders",
        p,
        safe,
        ok(kept(p, kept_names), execs, ignored=4, of=12),
    )
    # the marker belongs to its pak
    plain = entries(["gamex86.dll", "default.cfg", "maps/a.bsp"])
    marked = entries(["gamex86.dll", "default.cfg", "maps/b.bsp"])
    yield make(
        "pak.download.marker_for_the_other_pak",
        "PAK-04",
        "pak0 plain and pak1 downloaded: only pak1 is filtered",
        ok(
            [
                *kept(plain, ["gamex86.dll", "default.cfg", "maps/a.bsp"]),
                *kept(marked, ["maps/b.bsp"]),
            ],
            ignored=1,
            of=3,
        ),
        "n/a",
        plain,
        look=["gamex86.dll", "default.cfg", "maps/a.bsp", "maps/b.bsp"],
        marker=["pak1.pak"],
        more={"pak1.pak": marked.build()},
    )
    # the same entries as any pak: nothing is filtered
    p = entries(["gamex86.dll", "default.cfg", "run.bat", "readme", "maps/a.bsp"])
    yield make(
        "pak.download.not_marked_keeps_every_file",
        "PAK-04",
        "the same names in a pak that was not downloaded: all are files a lookup finds",
        ok(kept(p)),
        "accept",
        p,
        look=p.names(),
    )
    yield downloaded(
        "pak.download.empty",
        "a downloaded pak of no files",
        Pak(),
        [],
        ok(),
    )
    yield from beside_cases()


def beside_cases() -> Iterator[Case]:
    """a downloaded pak's model in the renderer's other formats, or a file beside one (.glb .md3 .frames .eject), is
    found only while no original of its model (.mdx, .md2) is installed in any folder or pak, the pak itself included:
    a download never stands in for an installed model for good. A hidden file does not end the search."""
    glb, frames, eject = "models/gen/x.glb", "models/gen/x.frames", "models/gen/x.eject"
    p = entries([glb, frames, eject])
    yield downloaded(
        "pak.download.beside_found_with_no_original",
        "a downloaded pak of a model only in glTF, with its .frames and .eject, and no original installed: all found",
        p,
        [glb, frames, eject, "models/gen/x.mdx"],
        ok(kept(p)),
    )
    mdx = {"models/gen/x.mdx": b"the installed original"}
    yield downloaded(
        "pak.download.beside_hidden_by_an_installed_mdx",
        "the same pak beside an installed models/gen/x.mdx: none of the three is found, the original is",
        p,
        [glb, frames, eject, "models/gen/x.mdx"],
        ok([("models/gen/x.mdx", mdx["models/gen/x.mdx"])]),
        more=mdx,
    )
    yield downloaded(
        "pak.download.frames_hidden_by_an_installed_md2",
        "a downloaded pak's models/gen/x.frames beside an installed models/gen/x.md2: not found",
        entries([frames]),
        [frames],
        ok([]),
        more={"models/gen/x.md2": b"the installed original"},
    )
    both = entries(["models/gen/x.mdx", "models/gen/x.md3"])
    yield downloaded(
        "pak.download.beside_hidden_by_its_own_mdx",
        "a downloaded pak with models/gen/x.mdx and models/gen/x.md3: the .md3 is hidden by the pak's own original",
        both,
        ["models/gen/x.mdx", "models/gen/x.md3"],
        ok(kept(both, ["models/gen/x.mdx"])),
    )
    own = {"models/gen/x.mdx": b"the installed original", glb: b"the player's own glb"}
    yield downloaded(
        "pak.download.beside_hidden_finds_the_loose_one",
        "a downloaded pak's models/gen/x.glb hidden by an installed original: the search goes on to the player's own "
        "loose models/gen/x.glb",
        entries([glb]),
        [glb],
        ok([(glb, own[glb])]),
        more=own,
    )
    yield make(
        "pak.download.beside_not_marked_keeps_both",
        "PAK-04",
        "the same model and replacement in a pak that was not downloaded: both are found",
        ok(kept(both)),
        "n/a",
        both,
        look=both.names(),
    )


# ---- PAK-05: the order of the paks and loose files ----


def versions(names: Sequence[str]) -> dict[str, bytes]:
    return {n: f"from {n}".encode() for n in names}


def order_cases() -> Iterator[Case]:
    # the file x.txt is in every source; each holds its own bytes
    def pak_with(label: str, extra: Sequence[str] = ()) -> Pak:
        return Pak([Entry("x.txt", f"in {label}".encode()), *(Entry(n, f"{n} of {label}".encode()) for n in extra)])

    yield make(
        "pak.order.pak_over_loose",
        "PAK-05",
        "pak0 and a loose file hold x.txt: the pak's is found",
        ok([("x.txt", b"in pak0")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt"],
        more={"x.txt": b"in the loose file"},
    )
    yield make(
        "pak.order.loose_when_not_in_a_pak",
        "PAK-05",
        "a loose file and a pak with another file: both are found",
        ok([("y.txt", b"in pak0"), ("x.txt", b"in the loose file")]),
        "accept",
        Pak([Entry("y.txt", b"in pak0")]),
        look=["y.txt", "x.txt"],
        more={"x.txt": b"in the loose file"},
    )
    yield make(
        "pak.order.pak1_over_pak0",
        "PAK-05",
        "pak0 and pak1 hold x.txt: pak1's is found",
        ok([("x.txt", b"in pak1")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt"],
        more={"pak1.pak": pak_with("pak1").build()},
    )
    yield make(
        "pak.order.pak9_over_the_rest",
        "PAK-05",
        "pak0 to pak9 and a loose file hold x.txt: pak9's is found",
        ok([("x.txt", b"in pak9")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt"],
        more={**{f"pak{i}.pak": pak_with(f"pak{i}").build() for i in range(1, 10)}, "x.txt": b"loose"},
    )
    yield make(
        "pak.order.gaps_in_the_numbers",
        "PAK-05",
        "pak0, pak3 and pak7 hold x.txt and only pak3 holds y.txt: the highest holder of each is found",
        ok([("x.txt", b"in pak7"), ("y.txt", b"y.txt of pak3")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt", "y.txt"],
        more={"pak3.pak": pak_with("pak3", ["y.txt"]).build(), "pak7.pak": pak_with("pak7").build()},
    )
    yield make(
        "pak.order.each_pak_adds_its_files",
        "PAK-05",
        "pak0, pak1 and pak2 each hold a file of their own: all are found",
        ok([("a.txt", b"a.txt of pak0"), ("b.txt", b"b.txt of pak1"), ("c.txt", b"c.txt of pak2")]),
        "accept",
        Pak([Entry("a.txt", b"a.txt of pak0")]),
        look=["a.txt", "b.txt", "c.txt"],
        more={
            "pak1.pak": Pak([Entry("b.txt", b"b.txt of pak1")]).build(),
            "pak2.pak": Pak([Entry("c.txt", b"c.txt of pak2")]).build(),
        },
    )
    yield make(
        "pak.order.pak10_is_not_read",
        "PAK-05",
        "a file named pak10.pak beside pak0: only pak0 to pak9 are read",
        ok([("x.txt", b"in pak0")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt", "only10.txt"],
        more={"pak10.pak": pak_with("pak10", ["only10.txt"]).build()},
    )
    yield make(
        "pak.order.other_names_are_not_read",
        "PAK-05",
        "files named pak.pak, pak0.pak.bak and mypak1.pak beside pak0 are not read",
        ok([("x.txt", b"in pak0")]),
        "accept",
        pak_with("pak0"),
        look=["x.txt", "z.txt"],
        more={n: Pak([Entry("z.txt", b"z")]).build() for n in ("pak.pak", "pak0.pak.bak", "mypak1.pak")},
    )
    yield make(
        "pak.order.refused_pak_is_skipped",
        "PAK-05",
        "pak1 is not a pak: pak0 is still read",
        ok([("x.txt", b"in pak0")], refused=1),
        "fatal",
        pak_with("pak0"),
        look=["x.txt"],
        more={"pak1.pak": b"not a pak"},
    )
    # downloaded paks in the order
    loose_cfg = {"default.cfg": b"loose config"}
    yield make(
        "pak.order.downloaded_file_over_pak0",
        "PAK-05",
        "a downloaded pak1 and pak0 hold x.txt as maps/x.bsp: pak1's is found",
        ok([("maps/x.bsp", b"bsp of pak1")]),
        "n/a",
        Pak([Entry("maps/x.bsp", b"bsp of pak0")]),
        look=["maps/x.bsp"],
        marker=["pak1.pak"],
        more={"pak1.pak": Pak([Entry("maps/x.bsp", b"bsp of pak1")]).build()},
    )
    yield make(
        "pak.order.downloaded_config_under_loose",
        "PAK-05",
        "a downloaded pak's default.cfg and a loose default.cfg: the loose file is the one exec reads, as a file",
        ok([("default.cfg", b"loose config")]),
        "n/a",
        Pak([Entry("x.txt", b"in pak0")]),
        look=["default.cfg"],
        marker=["pak1.pak"],
        more={"pak1.pak": Pak([Entry("default.cfg", b"server config")]).build(), **loose_cfg},
    )
    yield make(
        "pak.order.downloaded_config_alone",
        "PAK-05",
        "a downloaded pak's default.cfg and nothing else of that name: only exec finds it",
        ok(execs=["default.cfg"]),
        "n/a",
        Pak([Entry("x.txt", b"in pak0")]),
        look=["default.cfg"],
        marker=["pak1.pak"],
        more={"pak1.pak": Pak([Entry("default.cfg", b"server config")]).build()},
    )
    yield make(
        "pak.order.config_of_pak0_over_downloaded",
        "PAK-05",
        "pak0 (not downloaded) and a downloaded pak1 hold default.cfg: pak0's is found as a file",
        ok([("default.cfg", b"config of pak0")]),
        "n/a",
        Pak([Entry("default.cfg", b"config of pak0")]),
        look=["default.cfg"],
        marker=["pak1.pak"],
        more={"pak1.pak": Pak([Entry("default.cfg", b"server config")]).build()},
    )
