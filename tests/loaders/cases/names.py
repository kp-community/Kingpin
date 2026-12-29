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
"""names.py: the file name rules. The sky's name (SKY-01): the client asks `FS_NameInGameUnder ("env/",
name)` before it registers the sky named in the game's configstring. A name that stays inside the game folders is
taken, even with ".." in it; a name that leaves them, or that names a drive or starts at the root, is refused with a
line on the console. NAME-01 to NAME-03: the same rule for the names commands are given (`FS_NameInGame`, which allows
no ".." at all), the rule under a folder with other prefixes and the length of the joined path, and the names a server
may send as downloads (`FS_DownloadAllowed`, which says nothing when it refuses). The case's file holds the name; no
game data is read."""

from collections.abc import Iterator

from loaders.cases import Case, Ok, Refuse
from loaders.cases.pak import TYPES

REFUSED = r"a name that leaves the game folders, or with .*, a backslash or a leading slash, is not allowed"
REFUSED_IN_GAME = r"a name with .* not allowed"  # FS_NameInGame keeps its own text

INSIDE = (
    ("none", "", "no sky"),
    ("plain", "unit1", "a plain name"),
    ("upper_case", "UNIT1", "a name in upper case"),
    ("with_path", "sky/unit1", "a name with a folder"),
    ("with_extension", "unit1.tga", "a name with an extension"),
    ("two_extensions", "unit1.tar.pcx", "a name with two dots in it"),
    ("path_up_to_textures", "../textures/sky/unit1", "a path to the textures folder, by one .."),
    ("path_up_and_down", "../env/unit1", "a path up and down again"),
    ("up_one", "../unit1", "a path up to the game folder"),
    ("up_to_the_root", "..", "the game folder itself"),
    ("down_and_up", "a/b/../../c", "down two folders and up two"),
    ("down_and_up_to_the_root", "a/../../c", "down one folder and up two: the game folder is the top"),
    ("this_folder", "./unit1", "a name of the current folder"),
    ("this_folder_inside", "a/./b", "a current folder in the middle"),
    ("dots_in_a_name", "a..b", "two dots inside a name"),
    ("four_dots_in_a_name", "a....b", "four dots inside a name"),
    ("dots_before_a_name", "...x", "three dots before letters"),
    ("space", "a b", "a space in a name"),
)
OUTSIDE = (
    ("up_two", "../../unit1", "two .. from env/: out of the game folder"),
    ("up_many", "../../../../x", "four .. from env/"),
    ("up_after_down", "a/../../../c", "down one, up three"),
    ("up_at_the_end", "unit1/../../..", "the folders climbed at the end of the name"),
    ("leading_slash", "/unit1", "a name from the root"),
    ("leading_slash_up", "/../x", "a root name with .."),
    ("backslash", "a\\b", "a backslash"),
    ("leading_backslash", "\\unit1", "a name from the root, with a backslash"),
    ("backslash_up", "..\\..\\x", ".. with backslashes"),
    ("colon", "unit1:stream", "a colon: a stream"),
    ("drive", "c:x", "a drive"),
    ("drive_path", "c:/x", "a drive and a path"),
    ("dots_component", "...", "a component of three dots"),
    ("dots_component_inside", "a/.../b", "a component of three dots between two names"),
    ("four_dots_component", "....", "a component of four dots"),
    ("dots_after_down", "a/b/...", "a component of three dots after two names"),
    ("long_name", "a" * 200, "a name longer than the path the engine builds"),
)


def cases() -> Iterator[Case]:
    for label, name, doc in INSIDE:
        yield Case(
            f"sky.name.inside_{label}",
            "SKY-01",
            f"the sky name {name!r}: {doc}",
            name.encode(),
            None,
            "accept",
            engine=Ok({"console": ""}),
            engine_loader="names",
            folder="names",
            ext="txt",
        )
    for label, name, doc in OUTSIDE:
        yield Case(
            f"sky.name.outside_{label}",
            "SKY-01",
            f"the sky name {name[:40]!r}: {doc}",
            name.encode(),
            None,
            "accept-unsafe",  # 1.21 looks the file up outside the game folders
            engine=Refuse(REFUSED),
            engine_loader="names",
            folder="names",
            ext="txt",
        )
    yield from command_cases()
    yield from under_cases()
    yield from download_cases()


def name_case(
    name: str, part: str, doc: str, text: str, loader: str, *, ok: bool, args: dict[str, str] | None = None
) -> Case:
    """a case of a name the loader checks: taken (ok, as 1.21 does) or refused (as 1.21 does not: it reads or writes
    outside the game folders then)"""
    return Case(
        name,
        part,
        doc,
        text.encode(),
        None,
        "accept" if ok else "accept-unsafe",
        engine=Ok({"console": ""})
        if ok
        else Refuse(r"^$" if loader == "namedl" else REFUSED_IN_GAME if loader == "nameingame" else REFUSED),
        engine_loader=loader,
        folder="names",
        ext="txt",
        args=args or {},
    )


# ---- NAME-01: FS_NameInGame, the names of commands (exec and the others) ----

COMMAND_NAMES = (
    (True, "plain", "default.cfg", "a plain name"),
    (True, "upper_case", "DEFAULT.CFG", "a name in upper case"),
    (True, "subfolders", "a/b/c.cfg", "a name with two folders"),
    (True, "this_folder", ".", "the current folder"),
    (True, "this_folder_first", "./a.cfg", "a name that starts with the current folder"),
    (True, "this_folder_middle", "a/./b", "the current folder in the middle"),
    (True, "empty", "", "no name"),
    (True, "space", "a b", "a space in a name"),
    (True, "dot_at_the_end", "a.", "a dot at the end"),
    (True, "dot_first", ".a", "a name that starts with a dot"),
    (True, "hidden_folder", ".x/y", "a folder that starts with a dot"),
    (True, "trailing_slash", "a/", "a folder"),
    (True, "backslash_inside", "a\\b", "a backslash that is not the first character"),
    (False, "dot_dot", "..", "the folder above"),
    (False, "dot_dot_first", "../x", ".. first"),
    (False, "dot_dot_middle", "a/../b", ".. that stays inside the game folders"),
    (False, "dot_dot_end", "a/..", ".. at the end"),
    (False, "dot_dot_in_a_name", "a..b", "two dots inside a name"),
    (False, "three_dots", "...", "three dots"),
    (False, "three_dots_folder", ".../x", "a folder of three dots"),
    (False, "leading_slash", "/x", "a name from the root"),
    (False, "slash_only", "/", "the root"),
    (False, "leading_backslash", "\\x", "a name from the root, with a backslash"),
    (False, "backslash_only", "\\", "a backslash"),
    (False, "colon_only", ":", "a colon"),
    (False, "drive", "c:x", "a drive"),
    (False, "drive_path", "c:/x", "a drive and a path"),
    (False, "stream", "a:b", "a colon in a name: a stream"),
    (False, "colon_in_a_folder", "a/b:c", "a colon in a folder's name"),
)


def command_cases() -> Iterator[Case]:
    for ok, label, text, doc in COMMAND_NAMES:
        yield name_case(
            f"name.ingame.{'valid' if ok else 'refused'}_{label}",
            "NAME-01",
            f"the name {text!r}: {doc}",
            text,
            "nameingame",
            ok=ok,
        )


# ---- NAME-02: FS_NameInGameUnder with other prefixes, and the length of the joined path ----

UNDER = (
    # prefix, label, name, taken, what
    ("env/", "empty_components", "a//b", True, "empty components"),
    ("env/", "dot_slash_dot", "././x", True, "the current folder twice"),
    ("env/", "trailing_slash", "a/", True, "a folder"),
    ("env/", "up_at_the_end", "../", True, "up to the game folder, and a slash"),
    ("env/", "deep_down_and_up", "a/b/c/../../../d", True, "down three folders and up three"),
    ("env/", "joined_127", "a" * 123, True, "a joined path of 127 characters"),
    ("env/", "joined_128", "a" * 124, False, "a joined path of 128 characters"),
    ("env/", "joined_129", "a" * 125, False, "a joined path of 129 characters"),
    ("env/", "joined_127_with_up", "../" + "a" * 120, True, "a joined path of 127 characters that climbs one folder"),
    ("env/", "up_one_too_many", "../../x", False, "up above the game folder"),
    ("env/", "up_exact_end", "../..", False, "up to just above the game folder"),
    ("env/", "three_dots_after_up", "../.../x", False, "a component of three dots after .."),
    ("env/", "colon_after_up", "../x:y", False, "a colon after .."),
    ("env/", "slash_only", "/", False, "the root"),
    ("env/", "backslash_up", "..\\textures", False, ".. with a backslash"),
    ("textures/sky/", "up_two", "../../x", True, "up two folders from a prefix two folders deep"),
    ("textures/sky/", "up_three", "../../../x", False, "up three folders from a prefix two folders deep"),
    ("textures/sky/", "joined_127", "a" * 114, True, "a joined path of 127 characters under a long prefix"),
    ("textures/sky/", "joined_128", "a" * 115, False, "a joined path of 128 characters under a long prefix"),
    ("sound/", "up_and_over", "../pics/x.pcx", True, "to another folder of the game"),
    ("", "plain", "x/y", True, "no prefix, a name"),
    ("", "down_and_up", "x/../y", True, "no prefix, down and up"),
    ("", "up", "../x", False, "no prefix, up"),
    ("", "up_alone", "..", False, "no prefix, the folder above"),
    ("", "joined_127", "a" * 127, True, "no prefix, a name of 127 characters"),
    ("", "joined_128", "a" * 128, False, "no prefix, a name of 128 characters"),
)


def under_cases() -> Iterator[Case]:
    for prefix, label, text, ok, doc in UNDER:
        folder = prefix.strip("/").replace("/", "_") or "none"
        yield name_case(
            f"name.under_{folder}.{'inside' if ok else 'refused'}_{label}",
            "NAME-02",
            f"the name {text[:40]!r} under {prefix!r}: {doc}",
            text,
            "nameunder",
            ok=ok,
            args={"prefix": prefix},
        )


# ---- NAME-03: FS_DownloadAllowed, what a server may send ----

REFUSED_DOWNLOADS = (
    # label, name, what
    ("bsp_in_the_root", "x.bsp", "a map outside maps/"),
    ("bsp_in_models", "models/x.bsp", "a map in models/"),
    ("md2_in_maps", "maps/x.md2", "a model in maps/"),
    ("wav_in_maps", "maps/x.wav", "a sound in maps/"),
    ("tga_in_sound", "sound/x.tga", "a picture in sound/"),
    ("wav_in_textures", "textures/x.wav", "a sound in textures/"),
    ("tga_in_the_root", "x.tga", "a picture in the root"),
    ("wav_in_the_root", "x.wav", "a sound in the root"),
    ("md2_in_the_root", "x.md2", "a model in the root"),
    ("glb_in_sprites", "sprites/x.glb", "a glTF model in sprites/"),
    ("glb_in_textures", "textures/x.glb", "a glTF model in textures/"),
    ("md3_in_maps", "maps/x.md3", "an MD3 model in maps/"),
    ("frames_in_the_root", "x.frames", "a frame mapping in the root"),
    ("eject_in_sound", "sound/x.eject", "a casing file in sound/"),
    ("gltf_in_models", "models/x.gltf", "a glTF model whose data are in other files"),
    ("props_in_models", "models/x/tris.mdx.props", "a model's rendering properties"),
    ("props_bare_in_models", "models/x/tris.props", "a model's rendering properties"),
    ("pak_in_a_folder", "models/x.pak", "a pak in a folder"),
    ("pak_in_maps", "maps/x.pak", "a pak in maps/"),
    ("folder_only_maps", "maps/", "a folder, no file"),
    ("no_type_in_maps", "maps/x", "a name with no type"),
    ("no_type_in_the_root", "x", "a name with no type in the root"),
    ("no_type_deep", "models/gen/x", "a name with no type, deep"),
    ("dot_at_the_end", "maps/x.", "a name that ends in a dot"),
    ("type_in_a_folder_name", "maps/a.bsp/c", "a type in a folder's name only"),
    ("trailing_slash", "maps/x.bsp/", "a type and a slash"),
    ("type_then_space", "maps/x.bsp ", "a type and a space"),
    ("dll", "gamex86.dll", "a program library"),
    ("dll_in_models", "models/x.dll", "a program library in a folder of models"),
    ("dll_upper_case", "GAME.DLL", "a program library in upper case"),
    ("exe", "x.exe", "a program"),
    ("so", "game.so", "a shared library"),
    ("dylib", "game.dylib", "a shared library"),
    ("cfg", "default.cfg", "a config file"),
    ("cfg_in_maps", "maps/x.cfg", "a config file in maps/"),
    ("bat", "run.bat", "a script"),
    ("sh", "setup.sh", "a script"),
    ("other_text", "players/a/notes.txt", "a text file that is not a player list"),
    ("readme", "readme.txt", "a text file in the root"),
    ("skinfolder_in_the_root", "skinfolder.txt", "a player list in the root"),
    ("skinfolder_in_models", "models/skinfolder.txt", "a player list in models/"),
    ("extras_in_the_root", "extras.txt", "a player list in the root"),
    ("skinfolder_backup", "players/a/skinfolder.txt.bak", "a backup of a player list"),
    ("empty", "", "no name"),
    ("dot_dot", "../x.tga", "a name that climbs"),
    ("dot_dot_inside", "maps/../x.bsp", ".. that stays inside the game folders"),
    ("dot_dot_in_a_name", "textures/a..b.tga", "two dots inside a name"),
    ("dot_dot_alone", "..", "the folder above"),
    ("leading_slash", "/maps/x.bsp", "a name from the root"),
    ("leading_backslash", "\\x.tga", "a backslash first"),
    ("backslash", "maps\\x.bsp", "a backslash in a name"),
    ("colon", "textures/x:y.tga", "a colon in a name"),
    ("drive", "c:x.tga", "a drive"),
)


def download_cases() -> Iterator[Case]:
    def case(label: str, text: str, doc: str, *, ok: bool) -> Case:
        return name_case(
            f"name.download.{'allowed' if ok else 'refused'}_{label}",
            "NAME-03",
            f"the name {text!r}: {doc}",
            text,
            "namedl",
            ok=ok,
        )

    for ext, folders in TYPES:
        for folder in folders:
            yield case(f"{ext[1:]}_in_{folder}", f"{folder}/x{ext}", f"a {ext} file in {folder}/", ok=True)
        yield case(f"{ext[1:]}_deep", f"{folders[0]}/a/b/x{ext}", f"a {ext} file in folders of {folders[0]}/", ok=True)
        yield case(f"{ext[1:]}_upper_case", f"{folders[0].upper()}/X{ext.upper()}", "the same in upper case", ok=True)
        yield case(f"{ext[1:]}_mixed_case", f"{folders[0].title()}/x{ext.title()}", "the same in mixed case", ok=True)
    yield case("pak_in_the_root", "x.pak", "a pak in the game folder", ok=True)
    yield case("pak_upper_case", "X.PAK", "a pak in the game folder, in upper case", ok=True)
    yield case("skinfolder_in_players", "players/skinfolder.txt", "a player list in players/", ok=True)
    yield case("skinfolder_in_a_player", "players/a/skinfolder.txt", "a player list of a model", ok=True)
    yield case("extras_in_a_player", "players/a/extras.txt", "a player list of a model", ok=True)
    yield case("extras_upper_case", "Players/A/EXTRAS.TXT", "a player list of a model, in upper case", ok=True)
    for label, text, doc in REFUSED_DOWNLOADS:
        yield case(label, text, doc, ok=False)
