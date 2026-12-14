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
"""names.py: the sky's name (SKY-01 of the design): the client asks `FS_NameInGameUnder ("env/", name)` before it
registers the sky named in the game's configstring. A name that stays inside the game folders is taken, even with ".."
in it; a name that leaves them, or that names a drive or starts at the root, is refused with a line on the console.
The case's file holds the name; no game data is read."""

from collections.abc import Iterator

from loaders.cases import Case, Ok, Refuse

REFUSED = r"a name with .* not allowed"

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
