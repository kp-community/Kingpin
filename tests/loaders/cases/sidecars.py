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
# ruff: noqa: C901, PLR0912, PLR0915, PLR2004, B007, PERF102, E501
"""sidecars.py: this project's own text files on their parsers: `.props` of the
four kinds (RM_PropsParse), `.frames` (RM_AnimParse), `.eject` (CAS_Parse) and sound sets (SS_Parse). A case is the text
of a file and what its parser returns, reports and holds. The parsers have no 1.21 counterpart (was is n/a). Where the
code does something the kp-docs pages do not say, or something odd, the case says what the code does."""

import re
from collections.abc import Iterator, Sequence

from loaders.cases import Case, Ok, Refuse
from loaders.formats import sidecar, wav
from loaders.formats.alias import quote
from loaders.formats.sidecar import KINDS, Found, blend, findings, g, keys, names_arg, pline, plines, state

FIX = sidecar.fixtures()
Item = tuple[str, int]  # a key and its line


def props(
    name: str,
    part: str,
    doc: str,
    text: str,
    kind: str = "model",
    *,
    ret: int = 0,
    accepted: Sequence[Item] | None = None,
    lines: Sequence[str] | None = None,
    found: Sequence[Found] = (),
    num: int | None = None,
) -> Case:
    """a .props text of a kind and what RM_PropsParse returns, which lines it keeps and what it reports"""
    want = {"ret": str(ret), "kind": str(KINDS[kind]), "findings": findings(found)}
    if accepted is not None:
        want["keys"] = keys(*accepted)
        want["num"] = str(len(accepted))
    if lines is not None:
        want["lines"] = plines(*lines)
    if num is not None:
        want["num"] = str(num)
    return Case(
        name,
        part,
        doc,
        text.encode("latin-1"),
        Ok(want),
        "n/a",
        loader="props",
        folder="models/gen",
        ext="props",
        args={"kind": str(KINDS[kind])},
    )


def slug(k: str) -> str:
    """a key line as a case name part"""
    return k.partition("=")[0].strip().replace(" ", "_")


def bad(line: int, text: str) -> Found:
    return Found(line, text)


def props_shape_cases() -> Iterator[Case]:
    ok = [("lighting", 1)]
    yield props("props.shape.empty", "PROPS-02", "an empty text", "", accepted=[])
    yield props("props.shape.blank_lines", "PROPS-02", "blank lines only", "\n\n  \n\t\n", accepted=[])
    yield props("props.shape.comments_only", "PROPS-02", "comment lines only", "# one\n   # two\n#\n", accepted=[])
    yield props(
        "props.shape.valid_one",
        "PROPS-01",
        "one line",
        "lighting = flat\n",
        accepted=ok,
        lines=[pline("lighting", 1, ival=2)],
    )
    yield props("props.shape.no_newline", "PROPS-04", "the last line has no newline", "lighting = flat", accepted=ok)
    yield props(
        "props.shape.crlf",
        "PROPS-04",
        "CRLF line ends",
        "lighting = flat\r\nnormals = file\r\n",
        accepted=[("lighting", 1), ("normals", 2)],
    )
    yield props("props.shape.tabs", "PROPS-04", "tabs around the key and the =", "lighting\t=\tflat\n", accepted=ok)
    yield props(
        "props.shape.lone_cr",
        "PROPS-04",
        "a lone CR does not end a line: one line, line 1",
        "lighting = flat\rnormals = file\r",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown value")],
    )
    yield props(
        "props.shape.nul_ends", "PROPS-04", "a NUL ends the text", "lighting = flat\n\0normals = file\n", accepted=ok
    )
    yield props("props.shape.bom", "PROPS-05", "a UTF-8 BOM at the start", "\xef\xbb\xbflighting = flat\n", accepted=ok)
    yield props(
        "props.shape.bom_before_comment",
        "PROPS-05",
        "a BOM before a comment",
        "\xef\xbb\xbf# c\nlighting = flat\n",
        accepted=[("lighting", 2)],
    )
    yield props(
        "props.shape.bom_later",
        "PROPS-05",
        "a BOM that is not at the start is part of the key",
        "# c\n\xef\xbb\xbflighting = flat\n",
        ret=1,
        accepted=[],
        found=[bad(2, "unknown key")],
    )
    yield props(
        "props.shape.comment_after", "PROPS-03", "a comment after a value", "lighting = flat # sleek\n", accepted=ok
    )
    yield props(
        "props.shape.comment_cuts_value",
        "PROPS-03",
        "a # inside a value cuts it",
        "skin = a#b.tga\n",
        accepted=[("skin", 1)],
        lines=[pline("skin", 1, ival=2, path="a")],
    )
    yield props(
        "props.shape.comment_hides_value",
        "PROPS-03",
        "a value that is only a comment is no value",
        "lighting = # flat\n",
        ret=1,
        accepted=[],
        found=[bad(1, "no value")],
    )
    yield props(
        "props.shape.no_equals",
        "PROPS-10",
        "a line with no =",
        "lighting flat\n",
        ret=1,
        accepted=[],
        found=[bad(1, "expected 'key = value'")],
    )
    yield props(
        "props.shape.empty_key",
        "PROPS-10",
        "no key before the =",
        "= flat\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown key")],
    )
    yield props(
        "props.shape.empty_value",
        "PROPS-10",
        "no value after the =",
        "lighting =\n",
        ret=1,
        accepted=[],
        found=[bad(1, "no value")],
    )
    yield props(
        "props.shape.second_equals",
        "PROPS-10",
        "a second = stays in the value",
        "skin = a=b.tga\n",
        accepted=[("skin", 1)],
        lines=[pline("skin", 1, ival=2, path="a=b.tga")],
    )
    yield props(
        "props.shape.spaces_free",
        "PROPS-10",
        "any spaces around the key and the =",
        "  lighting   =   flat  \n",
        accepted=ok,
    )
    yield props("props.shape.no_spaces", "PROPS-10", "no spaces at all", "lighting=flat\n", accepted=ok)
    yield props(
        "props.shape.case_and_spaces",
        "PROPS-11",
        "a multi-word key in capitals with runs of spaces",
        "LIGHTING   Directional = lights\n",
        accepted=[("lighting directional", 1)],
    )
    yield props(
        "props.shape.key_glued",
        "PROPS-11",
        "words of a key run together",
        "lightingrgb = 1, 2, 3\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown key")],
    )
    yield props(
        "props.shape.key_dashed",
        "PROPS-11",
        "a dash for the space of a key",
        "lighting-rgb = 1, 2, 3\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown key")],
    )
    yield props(
        "props.shape.key_long",
        "PROPS-11",
        "a key of 70 characters",
        "a" * 70 + " = 1\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown key")],
    )
    for k in ("bogus", "trim", "trim vertices", "normal texture", "normal scale", "occlusion strength"):
        yield props(
            f"props.unknown.{k.replace(' ', '_')}",
            "PROPS-12",
            f"the key {k!r} is not one",
            f"{k} = 1\n",
            ret=1,
            accepted=[],
            found=[bad(1, "unknown key")],
        )
    yield props(
        "props.unknown.empty_value",
        "PROPS-12",
        "an unknown key with no value is still an unknown key",
        "bogus =\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown key")],
    )
    yield props(
        "props.dup.twice",
        "PROPS-13",
        "a key written twice: both lines are kept",
        "lighting = flat\nlighting = table\n",
        accepted=[("lighting", 1), ("lighting", 2)],
        lines=[pline("lighting", 1, ival=2), pline("lighting", 2, ival=0)],
    )
    yield props(
        "props.dup.skin_n",
        "PROPS-13",
        "two lines for skin 1",
        "skin 1 = a.tga\nskin 1 = b.tga\n",
        accepted=[("skin N", 1), ("skin N", 2)],
    )


def props_limit_cases() -> Iterator[Case]:
    line_511 = "skin = " + "a" * 400 + ".tga"
    yield props(
        "props.limit.line_511",
        "PROPS-06",
        "a line of 511 characters that is cut nowhere (the path is too long)",
        "# " + "x" * 508 + "\nlighting = flat\n",
        accepted=[("lighting", 2)],
    )
    cut = "lighting = flat" + " " * 600 + "# tail\n"
    yield props(
        "props.limit.line_512_silent_cut",
        "PROPS-06",
        "a line over 511 characters is cut where it is: the value is judged without its tail",
        "lighting = fla" + " " * 497 + "t\n",
        ret=1,
        accepted=[],
        found=[bad(1, "unknown value")],
    )
    del line_511, cut
    yield props(
        "props.limit.cut_keeps_next_line_number",
        "PROPS-06",
        "the line after a cut line is still the next line number",
        "# " + "x" * 600 + "\nlighting = flat\n",
        accepted=[("lighting", 2)],
    )
    for n, label in ((256, "256"), (257, "257")):
        text = "".join("lighting = flat\n" for _ in range(n))
        if n == 256:
            yield props(
                f"props.limit.lines_{label}",
                "PROPS-08",
                "256 accepted lines",
                text,
                accepted=[("lighting", i + 1) for i in range(256)],
            )
        else:
            yield props(
                f"props.limit.lines_{label}",
                "PROPS-08",
                "the 257th accepted line: an error, and the parse stops",
                text,
                ret=1,
                accepted=[("lighting", i + 1) for i in range(256)],
                found=[bad(257, "more than 256 lines")],
            )
    padded = "# c\n\n" * 300 + "lighting = flat\n"
    yield props(
        "props.limit.comments_do_not_count",
        "PROPS-08",
        "300 comment lines and a blank each do not count toward 256",
        padded,
        accepted=[("lighting", 601)],
    )
    rejected = "bogus = 1\n" * 40
    yield props(
        "props.limit.errors_32_kept",
        "PROPS-09",
        "40 bad lines: 40 errors, 32 kept",
        rejected,
        ret=40,
        accepted=[],
        num=0,
        found=[bad(i + 1, "unknown key") for i in range(32)],
    )
    after = "".join("lighting = flat\n" for _ in range(256)) + "lighting = flat\nbogus = 1\n"
    yield props(
        "props.limit.stop_hides_later_errors",
        "PROPS-08",
        "after the 257th accepted line the parse stops: a bad line after it is never seen",
        after,
        ret=1,
        num=256,
        found=[bad(257, "more than 256 lines")],
    )
    yield props(
        "props.limit.block_headers_not_counted",
        "PROPS-08",
        "material block headers do not count toward 256",
        "material a:\n" * 300 + "lighting = flat\n",
        ret=1,
        found=[bad(301, "a model key inside a material block")],
    )


def value_case(
    label: str, part: str, text: str, kind: str = "model", *, why: str = "", name_key: str = "", line: int = 1
) -> Case:
    """a one-line file: accepted (why empty) or refused with the text why"""
    k = name_key
    if why:
        return props(
            f"props.value.{label}",
            part,
            f"{text.strip()!r}: refused",
            text,
            kind,
            ret=1,
            accepted=[],
            found=[bad(line, why)],
        )
    return props(f"props.value.{label}", part, f"{text.strip()!r}: accepted", text, kind, accepted=[(k, line)])


def props_value_cases() -> Iterator[Case]:
    yield from [
        value_case(f"enum_{k.replace(' ', '_')}_{v.lower().replace(' ', '_')}", "PROPS-14", f"{k} = {v}\n", name_key=k)
        for k, v in (
            ("lighting", "table"),
            ("lighting", "DIRECTIONAL"),
            ("lighting directional", "retail"),
            ("normals", "smooth"),
            ("shadow", "mdx"),
            ("shell normals", "own"),
            ("shading", "pbr"),
        )
    ]
    for i, (k, v) in enumerate(
        (("lighting", "sideways"), ("lighting", "table, flat"), ("normals", "x"), ("shell normals", "retail own"))
    ):
        yield value_case(f"enum_bad_{k.replace(' ', '_')}_{i}", "PROPS-14", f"{k} = {v}\n", why="unknown value")
    yield value_case("shading_bad", "PROPS-14", "shading = shiny\n", why="expected 'retail' or 'pbr'")
    yield value_case("texscale_gamma", "PROPS-14", "texture scale = gamma\n", "image", name_key="texture scale")
    yield value_case("dlight_on", "PROPS-14", "dlight = on\n", "image", name_key="dlight")
    yield value_case("wrap_clamp", "PROPS-14", "texture wrap = clamp\n", "image", name_key="texture wrap")
    yield value_case("blend_add", "PROPS-14", "blend = add\n", "effects", name_key="blend")
    yield value_case("fog_fade", "PROPS-14", "fog = fade\n", "effects", name_key="fog")
    yield value_case("flip_off", "PROPS-14", "flip = off\n", "effects", name_key="flip")
    # numbers
    for label, text, why in (
        ("num_hex", "lighting ambient = 0x1\n", ""),
        ("num_exp", "lighting ambient = 1e-1\n", ""),
        ("num_dot", "lighting ambient = .5\n", ""),
        ("num_neg_zero", "lighting ambient = -0\n", ""),
        ("num_nan", "lighting ambient = nan\n", "expected numbers"),
        ("num_inf", "lighting ambient = inf\n", "expected numbers"),
        ("num_overflow", "lighting ambient = 1e400\n", "expected numbers"),
        ("num_trailing", "lighting ambient = 1x\n", "expected numbers"),
        ("num_semicolon", "lighting ambient = 1;2\n", "expected numbers"),
        ("num_big", "reflection los = 2e9\n", "expected numbers"),
    ):
        yield value_case(label, "PROPS-15", text, why=why, name_key=text.split("=")[0].strip())
    yield props(
        "props.value.num_separators",
        "PROPS-15",
        "the numbers of a key separated by commas and spaces, repeated",
        "lighting rgb = 1,, 2 ,3,\n",
        accepted=[("lighting rgb", 1)],
        lines=[pline("lighting rgb", 1, f=(1, 2, 3))],
    )
    # counts
    yield value_case("count_one_two", "PROPS-16", "lighting ambient = 1, 2\n", why="expected one number")
    yield value_case("count_rgb_two", "PROPS-16", "lighting rgb = 1, 2\n", why="expected three numbers")
    yield value_case("count_lights_three", "PROPS-16", "lighting lights = 1, 1, 1\n", why="wrong count of numbers")
    yield value_case("count_frames_one", "PROPS-16", "frames = 2\n", "effects", why="expected two numbers")
    yield value_case(
        "count_ramp_nine", "PROPS-16", "ramp = 1, 2, 3, 4, 5, 6, 7, 8, 9\n", "effects", why="expected ten numbers"
    )
    # ranges, both ends
    ranges = (
        ("lighting ambient", 0, 1),
        ("lighting min", 0, 1),
        ("specular floor", 0, 1),
        ("metallic", 0, 1),
        ("roughness", 0, 1),
        ("env strength", 0, 1),
        ("lighting point scale", 0, 4),
        ("lighting fullbright", 0, 4),
        ("lighting dim", 0, 4),
        ("reflection strength", 0, 4),
        ("env gain", 0, 8),
        ("shell offset", 0, 64),
        ("reflection los", 0, 100000),
    )
    for k, lo, hi in ranges:
        tag = k.replace(" ", "_")
        yield props(
            f"props.range.{tag}_ends",
            "PROPS-17",
            f"{k} at both ends of its range",
            f"{k} = {lo}\n{k} = {hi}\n",
            accepted=[(k, 1), (k, 2)],
        )
        yield value_case(f"range_{tag}_below", "PROPS-17", f"{k} = {lo - 1}\n", why="number out of range")
        yield value_case(f"range_{tag}_above", "PROPS-17", f"{k} = {hi + 1}\n", why="number out of range")
    yield props(
        "props.range.float_rounding",
        "PROPS-17",
        "1.00000001 rounds to the float 1 and passes",
        "lighting ambient = 1.00000001\n",
        accepted=[("lighting ambient", 1)],
    )
    yield value_case("range_ambient_just_over", "PROPS-17", "lighting ambient = 1.0001\n", why="number out of range")
    yield props(
        "props.range.rgb_ends",
        "PROPS-18",
        "a colour at 0 and at 1024",
        "lighting rgb = 0, 512, 1024\n",
        accepted=[("lighting rgb", 1)],
        lines=[pline("lighting rgb", 1, f=(0, 512, 1024))],
    )
    yield value_case("range_rgb_over", "PROPS-18", "lighting rgb = 1, 2, 1025\n", why="number out of range")
    yield value_case("range_rgb_negative", "PROPS-18", "lighting rgb = -1, 2, 3\n", why="number out of range")
    yield props("props.range.glow_ends", "PROPS-18", "glow at 0 and 100", "glow = 0, 100, 50\n", accepted=[("glow", 1)])
    yield value_case("range_glow_over", "PROPS-18", "glow = 0, 101, 50\n", why="number out of range")
    yield props(
        "props.range.specular_0_1",
        "PROPS-19",
        "specular 0 and 1",
        "specular = 0\nspecular = 1\n",
        accepted=[("specular", 1), ("specular", 2)],
    )
    yield value_case("specular_half", "PROPS-19", "specular = 0.5\n", why="expected 0 or 1")
    yield value_case("specular_two", "PROPS-19", "specular = 2\n", why="number out of range")
    yield props(
        "props.range.lights_ok",
        "PROPS-20",
        "lighting lights 12 and 3, and 2 and 2",
        "lighting lights = 12, 3\nlighting lights = 2, 2\nlighting lights = 0\n",
        accepted=[("lighting lights", 1), ("lighting lights", 2), ("lighting lights", 3)],
        lines=[
            pline("lighting lights", 1, f=(12, 3)),
            pline("lighting lights", 2, f=(2, 2)),
            pline("lighting lights", 3, f=(0,)),
        ],
    )
    for label, text, why in (
        ("lights_fraction", "lighting lights = 2.5\n", "expected 'lights"),
        ("lights_static_over_lights", "lighting lights = 1, 2\n", "expected 'lights"),
        ("lights_static_over_3", "lighting lights = 12, 4\n", "expected 'lights"),
        ("lights_thirteen", "lighting lights = 13\n", "number out of range"),
        ("lights_negative", "lighting lights = -1\n", "number out of range"),
    ):
        yield value_case(label, "PROPS-20", text, why=why)
    yield props(
        "props.range.maxsize_ends",
        "PROPS-21",
        "texture max size at 16 and 16384",
        "texture max size = 16\ntexture max size = 16384\n",
        "image",
        accepted=[("texture max size", 1), ("texture max size", 2)],
    )
    yield value_case("maxsize_8", "PROPS-21", "texture max size = 8\n", "image", why="number out of range")
    yield value_case("maxsize_20000", "PROPS-21", "texture max size = 20000\n", "image", why="number out of range")
    yield value_case(
        "maxsize_fraction", "PROPS-21", "texture max size = 100.5\n", "image", why="expected a whole number"
    )
    clarity: tuple[tuple[str, float, float], ...] = (
        ("texture clarity", 0, 4),
        ("texture clarity radius", 0.5, 8),
        ("texture sharpen", 0, 4),
    )
    for ck, clo, chi in clarity:
        tag = ck.replace(" ", "_")
        yield props(
            f"props.range.{tag}_ends",
            "PROPS-22",
            f"{ck} at both ends",
            f"{ck} = {clo}\n{ck} = {chi}\n",
            "image",
            accepted=[(ck, 1), (ck, 2)],
        )
        yield value_case(f"range_{tag}_below", "PROPS-22", f"{ck} = {clo - 1}\n", "image", why="number out of range")
        yield value_case(f"range_{tag}_above", "PROPS-22", f"{ck} = {chi + 1}\n", "image", why="number out of range")
    # alpha
    yield props(
        "props.alpha.forms",
        "PROPS-23",
        "the forms of alpha",
        "alpha = auto\nalpha = opaque\nalpha = mask\nalpha = mask 0.25\nalpha = blend\nalpha = blend 0.5\n",
        accepted=[("alpha", i) for i in range(1, 7)],
        lines=[
            pline("alpha", 1, ival=0),
            pline("alpha", 2, ival=1),
            pline("alpha", 3, ival=2, f=()),
            pline("alpha", 4, ival=2, f=(0.25,)),
            pline("alpha", 5, ival=3),
            pline("alpha", 6, ival=3, f=(0.5,)),
        ],
    )
    for label, text in (
        ("opaque_number", "alpha = opaque 0.5\n"),
        ("auto_number", "alpha = auto 1\n"),
        ("mask_two", "alpha = mask 2\n"),
        ("mask_extra", "alpha = mask 0.1 0.2\n"),
        ("mask_comma", "alpha = mask,0.5\n"),
        ("word", "alpha = clear\n"),
    ):
        yield value_case(f"alpha_{label}", "PROPS-23", text, why="expected 'auto', 'opaque', 'mask CUTOFF' or 'blend")
    # skin
    yield props(
        "props.skin.forms",
        "PROPS-24",
        "the forms of skin",
        "skin = engine\nskin = embedded\nskin = a/b.tga\nskin 0 = x.tga\nskin 63 = y.tga\nskin 03 = z.tga\nskin +3 = w.tga\n",
        accepted=[("skin", 1), ("skin", 2), ("skin", 3), ("skin N", 4), ("skin N", 5), ("skin N", 6), ("skin N", 7)],
    )
    for label, text, why in (
        ("dotdot", "skin = ..\\x\n", "expected 'engine', 'embedded' or a game-relative file name"),
        ("n_64", "skin 64 = x.tga\n", "unknown key"),
        ("n_minus", "skin -1 = x.tga\n", "unknown key"),
        ("n_junk", "skin 3x = x.tga\n", "unknown key"),
        ("n_empty", "skin 3 =\n", "expected a game-relative file name"),
    ):
        yield value_case(f"skin_{label}", "PROPS-24", text, why=why)
    yield props(
        "props.skin.ninth_is_not_a_parse_error",
        "PROPS-24",
        "nine skin N lines of one material: the parser keeps all nine",
        "".join(f"skin {i} = s{i}.tga\n" for i in range(9)),
        accepted=[("skin N", i + 1) for i in range(9)],
    )
    # reflection, env, mr texture
    yield props(
        "props.refl.forms",
        "PROPS-25",
        "the forms of reflection, env and mr texture",
        "reflection = auto\nreflection = none\nreflection = a.tga\nreflection = a.tga, alpha\nreflection = a.tga , ALPHA\nenv = none\nenv = engine\nenv = e.tga\nmr texture = embedded\nmr texture = m.tga\n",
        accepted=[
            ("reflection", 1),
            ("reflection", 2),
            ("reflection", 3),
            ("reflection", 4),
            ("reflection", 5),
            ("env", 6),
            ("env", 7),
            ("env", 8),
            ("mr texture", 9),
            ("mr texture", 10),
        ],
    )
    yield props(
        "props.refl.keyword_with_alpha",
        "PROPS-25",
        "none and auto with alpha are accepted (the docs name only PATH, alpha)",
        "reflection = none, alpha\nreflection = auto, alpha\n",
        accepted=[("reflection", 1), ("reflection", 2)],
    )
    for label, text, why in (
        ("env_comma", "env = a.tga, alpha\n", "unexpected ','"),
        ("mr_comma", "mr texture = a.tga, alpha\n", "unexpected ','"),
        ("refl_beta", "reflection = a.tga, beta\n", "unexpected ','"),
        ("refl_word", "reflection = a\\b..c\n", "expected a keyword or a game-relative file name"),
    ):
        yield value_case(f"refl_{label}", "PROPS-25", text, why=why)
    # paths
    long63 = "p" * 59 + ".tga"
    yield props(
        "props.path.length_63",
        "PROPS-26",
        "a path of 63 characters",
        f"skin = {long63}\n",
        accepted=[("skin", 1)],
        lines=[pline("skin", 1, ival=2, path=long63)],
    )
    for label, path in (
        ("length_64", "p" * 60 + ".tga"),
        ("empty_dotdot", "a/../b.tga"),
        ("dots_inside_name", "a..b.tga"),
        ("leading_slash", "/a.tga"),
        ("leading_backslash", "\\a.tga"),
        ("colon", "a:b.tga"),
        ("control", "a\x01b.tga"),
        ("high", "a\xe9b.tga"),
        ("quote", 'a"b.tga'),
        ("star", "a*b.tga"),
        ("question", "a?b.tga"),
        ("less", "a<b.tga"),
        ("greater", "a>b.tga"),
        ("pipe", "a|b.tga"),
    ):
        yield value_case(
            f"path_{label}",
            "PROPS-26",
            f"skin = {path}\n",
            why="expected 'engine', 'embedded' or a game-relative file name",
        )
    yield props(
        "props.path.inner_slash_space_backslash",
        "PROPS-26",
        "a path with a space, a slash and a backslash inside",
        "skin = a b/c\\d.tga\n",
        accepted=[("skin", 1)],
        lines=[pline("skin", 1, ival=2, path="a b/c\\d.tga")],
    )
    # dlight response
    yield props(
        "props.dlight.forms",
        "PROPS-27",
        "the forms of dlight response",
        "dlight response = origin\ndlight response = origin linear\ndlight response = origin 100\ndlight response = origin linear 100\ndlight response = vertex\ndlight response = world\ndlight response = origin, linear, 64\ndlight response = origin 5 6\n",
        accepted=[("dlight response", i) for i in range(1, 9)],
    )
    for label, text, why in (
        ("empty_word", "dlight response = sideways\n", "expected 'origin [linear] [N]', 'vertex' or 'world'"),
        ("vertex_linear", "dlight response = vertex linear\n", "expected 'origin [linear] [N]'"),
        ("world_number", "dlight response = world 5\n", "expected 'origin [linear] [N]'"),
        ("five_words", "dlight response = origin linear 1 2 3\n", "expected 'origin [linear] [N]'"),
        ("half", "dlight response = origin 0.5\n", "the dlight divisor must be a number from 1 to 65536"),
        ("big", "dlight response = origin 70000\n", "the dlight divisor must be a number from 1 to 65536"),
        ("text", "dlight response = origin x\n", "the dlight divisor must be a number from 1 to 65536"),
    ):
        yield value_case(f"dlight_{label}", "PROPS-27", text, why=why)
    yield props(
        "props.dlight.divisor_ends",
        "PROPS-27",
        "the divisor at 1 and 65536",
        "dlight response = origin 1\ndlight response = origin 65536\n",
        accepted=[("dlight response", 1), ("dlight response", 2)],
    )


def props_block_cases() -> Iterator[Case]:
    yield props(
        "props.block.by_name",
        "PROPS-28",
        "a block named steel",
        "material steel:\nmetallic = 1\n",
        accepted=[("metallic", 2)],
        lines=[pline("metallic", 2, f=(1,), block=1, mat=-1, matname="steel")],
    )
    yield props(
        "props.block.by_number",
        "PROPS-28",
        "a block by number, with leading zeros",
        "material 007:\nroughness = 1\n",
        accepted=[("roughness", 2)],
        lines=[pline("roughness", 2, f=(1,), block=1, mat=7, matname="")],
    )
    yield props(
        "props.block.star",
        "PROPS-28",
        "a block for every material",
        "material *:\nroughness = 1\n",
        accepted=[("roughness", 2)],
        lines=[pline("roughness", 2, f=(1,), block=1, mat=-1, matname="*")],
    )
    yield props(
        "props.block.keyword_case",
        "PROPS-28",
        "the keyword in capitals and spaces round the name",
        "MATERIAL   steel :\nmetallic = 1\n",
        accepted=[("metallic", 2)],
    )
    yield props(
        "props.block.comment_after_header",
        "PROPS-28",
        "a comment after the header",
        "material a: # c\nmetallic = 1\n",
        accepted=[("metallic", 2)],
    )
    for label, text, why in (
        ("no_colon", "material x\n", "expected 'key = value'"),
        ("plural", "materials:\n", "expected 'key = value'"),
        ("empty_name", "material :\n", "expected 'material NAME:' or 'material N:'"),
        ("name_32", "material " + "n" * 32 + ":\n", "expected 'material NAME:' or 'material N:'"),
        ("equals_in_name", "material a=b:\n", "unknown key"),
    ):
        yield props(
            f"props.block.header_{label}",
            "PROPS-28",
            f"{text.strip()[:30]!r} is no block header",
            text,
            ret=1,
            accepted=[],
            found=[bad(1, why)],
        )
    yield props(
        "props.block.name_31",
        "PROPS-28",
        "a block name of 31 characters",
        "material " + "n" * 31 + ":\nmetallic = 1\n",
        accepted=[("metallic", 2)],
    )
    for label, text in (
        ("1000", "material 1000:\nmetallic = 1\n"),
        ("minus", "material -1:\nmetallic = 1\n"),
        ("junk", "material 1x:\nmetallic = 1\n"),
    ):
        yield props(
            f"props.block.number_is_a_name_{label}",
            "PROPS-28",
            "a number outside 0..999 is taken as a name",
            text,
            accepted=[("metallic", 2)],
        )
    yield props(
        "props.block.scope",
        "PROPS-29",
        "keys before a block apply to all; after a header, to that block until the next",
        "metallic = 1\nmaterial a:\nroughness = 1\nmaterial b:\nroughness = 0\n",
        accepted=[("metallic", 1), ("roughness", 3), ("roughness", 5)],
        lines=[
            pline("metallic", 1, f=(1,)),
            pline("roughness", 3, f=(1,), block=1, matname="a"),
            pline("roughness", 5, f=(0,), block=1, matname="b"),
        ],
    )
    for k in ("lighting rgb = 1, 2, 3", "glow = 1, 2, 3", "shadow = none", "lighting = flat", "normals = file"):
        yield props(
            f"props.block.model_key_{slug(k)}",
            "PROPS-29",
            f"the model key {k.split('=')[0].strip()!r} inside a block",
            f"material a:\n{k}\n",
            ret=1,
            accepted=[],
            found=[bad(2, "a model key inside a material block")],
        )
    for kind in ("image", "effects", "sprite"):
        yield props(
            f"props.block.in_{kind}",
            "PROPS-30",
            f"a material block in a {kind} file",
            "material a:\nalpha = auto\n",
            kind,
            ret=1,
            accepted=[("alpha", 2)],
            found=[bad(1, "only a model's .props has material blocks")],
        )


def props_kind_cases() -> Iterator[Case]:
    model_keys = (
        "lighting = flat",
        "glow = 1, 2, 3",
        "shadow = none",
        "normals = file",
        "shell offset = 1",
        "reflection los = 5",
        "dlight response = world",
        "lighting dim = 1",
    )
    effect_keys = (
        "blend = add",
        "color = 1, 2, 3",
        "intensity = 1",
        "size = 1",
        "lifetime = 1",
        "fade near = off",
        "fade far = off",
        "fog = off",
        "soft = 1",
        "texture = a.tga",
        "frames = 1, 2",
        "flip = off",
        "ramp = 1, 2, 3, 4, 5, 6, 7, 8, 9, 0.5",
        "width = 1",
    )
    image_keys = (
        "texture scale = gamma",
        "texture max size = 64",
        "texture wrap = clamp",
        "texture clarity = 1",
        "texture clarity radius = 1",
        "texture sharpen = 1",
        "flow speed = 1",
        "dlight = on",
    )
    for k in effect_keys:
        yield props(
            f"props.kind.model_refuses_effect_{slug(k)}",
            "PROPS-32",
            f"{k.split('=')[0].strip()!r} is an effect key: not in a model file",
            k + "\n",
            ret=1,
            accepted=[],
            found=[bad(1, "an effect key")],
        )
    for k in image_keys:
        yield props(
            f"props.kind.model_refuses_image_{slug(k)}",
            "PROPS-32",
            f"{k.split('=')[0].strip()!r} belongs in an image's .props",
            k + "\n",
            ret=1,
            accepted=[],
            found=[bad(1, "")],
        )
    yield props(
        "props.kind.model_accepts_own",
        "PROPS-32",
        "the model keys, the material keys and lighting rgb in a model file",
        "\n".join(model_keys) + "\nlighting rgb = 1, 2, 3\nalpha = auto\nspecular = 1\n",
        accepted=[(k.split("=")[0].strip(), i + 1) for i, k in enumerate(model_keys)]
        + [("lighting rgb", 9), ("alpha", 10), ("specular", 11)],
    )
    for k in model_keys[1:]:
        yield props(
            f"props.kind.image_refuses_model_{slug(k)}",
            "PROPS-33",
            f"{k.split('=')[0].strip()!r} is a model key: not in an image file",
            k + "\n",
            "image",
            ret=1,
            accepted=[],
            found=[bad(1, "a model key in a texture's .props")],
        )
    yield props(
        "props.kind.image_accepts_own",
        "PROPS-33",
        "the image keys, material keys, effect keys, lighting rgb and alpha = opaque in an image file",
        "\n".join(image_keys) + "\nlighting rgb = 1, 2, 3\nalpha = opaque\nreflection strength = 1\nblend = add\n",
        "image",
        accepted=[(k.split("=")[0].strip(), i + 1) for i, k in enumerate(image_keys)]
        + [("lighting rgb", 9), ("alpha", 10), ("reflection strength", 11), ("blend", 12)],
    )
    yield props(
        "props.kind.image_refuses_skin",
        "PROPS-33",
        "skin and skin N in an image file",
        "skin = a.tga\nskin 1 = b.tga\n",
        "image",
        ret=2,
        accepted=[],
        found=[bad(1, "a texture's .props cannot name a skin"), bad(2, "a texture's .props cannot name a skin")],
    )
    yield props(
        "props.kind.image_skin_bad_value_first",
        "PROPS-33",
        "a bad skin value in an image file gives the value's error, not the kind's",
        "skin = ..\\x\n",
        "image",
        ret=1,
        accepted=[],
        found=[bad(1, "expected 'engine'")],
    )
    yield props(
        "props.kind.image_refuses_effect_block",
        "PROPS-33",
        "an effect block header in an image file",
        "effect 1:\nblend = add\n",
        "image",
        ret=1,
        accepted=[("blend", 2)],
        found=[bad(1, "effect blocks belong in sprites/effects.props")],
    )
    for kind in ("effects", "sprite"):
        yield props(
            f"props.kind.{kind}_accepts_own",
            "PROPS-34" if kind == "effects" else "PROPS-35",
            f"the effect keys and alpha in a {kind} file",
            "\n".join(effect_keys) + "\nalpha = blend 0.5\n",
            kind,
            accepted=[(k.split("=")[0].strip(), i + 1) for i, k in enumerate(effect_keys)] + [("alpha", 15)],
        )
        for k in (
            "lighting rgb = 1, 2, 3",
            "lighting = flat",
            "metallic = 1",
            "reflection = auto",
            "specular = 1",
            "shading = pbr",
        ):
            yield props(
                f"props.kind.{kind}_refuses_{slug(k)}",
                "PROPS-34" if kind == "effects" else "PROPS-35",
                f"{k.split('=')[0].strip()!r} in a {kind} file",
                k + "\n",
                kind,
                ret=1,
                accepted=[],
                found=[bad(1, "not an effect key")],
            )
        yield props(
            f"props.kind.{kind}_alpha_opaque",
            "PROPS-34" if kind == "effects" else "PROPS-35",
            f"alpha = opaque in a {kind} file",
            "alpha = opaque\n",
            kind,
            ret=1,
            accepted=[],
            found=[bad(1, "an effect's alpha is 'auto', 'blend [FACTOR]' or 'mask CUTOFF'")],
        )
        for k in image_keys[:3]:
            yield props(
                f"props.kind.{kind}_refuses_{slug(k)}",
                "PROPS-34" if kind == "effects" else "PROPS-35",
                f"{k.split('=')[0].strip()!r} in a {kind} file",
                k + "\n",
                kind,
                ret=1,
                accepted=[],
                found=[bad(1, "")],
            )
        yield props(
            f"props.kind.{kind}_skin",
            "PROPS-34" if kind == "effects" else "PROPS-35",
            f"skin in a {kind} file",
            "skin = a.tga\n",
            kind,
            ret=1,
            accepted=[],
            found=[bad(1, "")],
        )
    yield props(
        "props.kind.sprite_no_effect_block",
        "PROPS-35",
        "an effect block header in a sprite file",
        "effect 1:\nblend = add\n",
        "sprite",
        ret=1,
        accepted=[("blend", 2)],
        found=[bad(1, "a sprite model's .props has no effect blocks")],
    )


def props_effect_cases() -> Iterator[Case]:
    ok_headers = (
        "effect 0:",
        "effect 255:",
        "effect particle:",
        "effect particle 0:",
        "effect particle 50:",
        "effect particle 51:",
        "effect particle 52:",
        "effect weather:",
        "effect beam:",
        "effect *:",
        "EFFECT  Particle  50 :",
    )
    for i, h in enumerate(ok_headers):
        yield props(
            f"props.effect.header_{i}",
            "PROPS-36",
            f"the header {h!r}",
            f"{h}\nblend = add\n",
            "effects",
            accepted=[("blend", 2)],
        )
    nums = {
        "effect 0:": (0, ""),
        "effect 255:": (255, ""),
        "effect particle:": (-2, "particle"),
        "effect particle 50:": (257, "particle 50"),
        "effect weather:": (260, "weather"),
        "effect beam:": (261, "beam"),
        "effect *:": (-3, "*"),
    }
    for h, (num, mname) in nums.items():
        tag = h.replace(" ", "_").replace(":", "").replace("*", "star")
        yield props(
            f"props.effect.numbers_{tag}",
            "PROPS-36",
            f"{h!r} gives a block",
            f"{h}\nblend = add\n",
            "effects",
            accepted=[("blend", 2)],
        )
    for i, h in enumerate(
        ("effect 256:", "effect -1:", "effect particle 7:", "effect foo:", "effect " + "n" * 32 + ":")
    ):
        yield props(
            f"props.effect.bad_header_{i}",
            "PROPS-36",
            f"the header {h[:30]!r}",
            f"{h}\n",
            "effects",
            ret=1,
            accepted=[],
            found=[bad(1, "expected 'effect N:'")],
        )
    for i, h in enumerate(("effect 1", "effect:")):
        yield props(
            f"props.effect.no_colon_{i}",
            "PROPS-36",
            f"the header {h!r} has no colon or no name",
            h + "\n",
            "effects",
            ret=1,
            accepted=[],
            found=[bad(1, "effect blocks belong in sprites/effects.props")],
        )
    yield props(
        "props.effect.bad_header_keeps_block",
        "PROPS-36",
        "after a bad effect header the lines go on in the previous block (as the code does)",
        "effect 3:\nblend = add\neffect 256:\nintensity = 2\n",
        "effects",
        ret=1,
        accepted=[("blend", 2), ("intensity", 4)],
        lines=[
            pline("blend", 2, ival=2, block=1, mat=3, matname="3"),
            pline("intensity", 4, f=(2,), block=1, mat=3, matname="3"),
        ],
        found=[bad(3, "expected 'effect N:'")],
    )
    for k, lo, hi in (("intensity", 0, 8), ("lifetime", 0, 4), ("soft", 0, 4096), ("width", 0, 8)):
        yield props(
            f"props.effect.range_{k}_ends",
            "PROPS-37",
            f"{k} at both ends",
            f"{k} = {lo}\n{k} = {hi}\n",
            "effects",
            accepted=[(k, 1), (k, 2)],
        )
        yield value_case(f"effect_{k}_over", "PROPS-37", f"{k} = {hi + 1}\n", "effects", why="number out of range")
    yield props(
        "props.effect.size_forms",
        "PROPS-37",
        "size with one and with two numbers, at the ends",
        "size = 0\nsize = 8, 8\nsize = 1.5\n",
        "effects",
        accepted=[("size", 1), ("size", 2), ("size", 3)],
    )
    yield value_case("effect_size_three", "PROPS-37", "size = 1, 2, 3\n", "effects", why="wrong count of numbers")
    yield value_case("effect_size_over", "PROPS-37", "size = 9\n", "effects", why="number out of range")
    yield props(
        "props.effect.frames_ends",
        "PROPS-37",
        "frames at 1 and 16",
        "frames = 1, 16\n",
        "effects",
        accepted=[("frames", 1)],
        lines=[pline("frames", 1, f=(1, 16))],
    )
    yield value_case("effect_frames_zero", "PROPS-37", "frames = 0, 4\n", "effects", why="number out of range")
    yield value_case("effect_frames_fraction", "PROPS-37", "frames = 2.5, 3\n", "effects", why="expected whole numbers")
    yield value_case("effect_frames_17", "PROPS-37", "frames = 1, 17\n", "effects", why="number out of range")
    yield props(
        "props.effect.color_ends",
        "PROPS-18",
        "an effect colour at the ends",
        "color = 0, 1024, 7\n",
        "effects",
        accepted=[("color", 1)],
    )
    yield props(
        "props.effect.fade_forms",
        "PROPS-38",
        "the forms of fade near and fade far",
        "fade near = auto\nfade near = off\nfade near = 0, 65536\nfade far = off\nfade far = 1, 2\n",
        "effects",
        accepted=[("fade near", 1), ("fade near", 2), ("fade near", 3), ("fade far", 4), ("fade far", 5)],
    )
    for label, text, why in (
        ("far_auto", "fade far = auto\n", "expected 'off' or two distances"),
        ("equal", "fade near = 5, 5\n", "expected 'auto', 'off' or two distances"),
        ("reversed", "fade near = 6, 5\n", "expected 'auto', 'off' or two distances"),
        ("negative", "fade near = -1, 5\n", "expected 'auto', 'off' or two distances"),
        ("over", "fade near = 0, 65537\n", "expected 'auto', 'off' or two distances"),
        ("one", "fade near = 5\n", "expected 'auto', 'off' or two distances"),
        ("three", "fade near = 1, 2, 3\n", "expected 'auto', 'off' or two distances"),
        ("word", "fade near = fade\n", "expected 'auto', 'off' or two distances"),
    ):
        yield value_case(f"fade_{label}", "PROPS-38", text, "effects", why=why)
    yield props(
        "props.effect.ramp_ok",
        "PROPS-39",
        "ramp with ten numbers",
        "ramp = 0, 1, 2, 3, 4, 5, 1024, 7, 8, 0.5\n",
        "effects",
        accepted=[("ramp", 1)],
    )
    for label, text in (
        ("nine", "ramp = 1, 2, 3, 4, 5, 6, 7, 8, 9\n"),
        ("eleven", "ramp = 1, 2, 3, 4, 5, 6, 7, 8, 9, 0.5, 1\n"),
    ):
        yield value_case(f"ramp_{label}", "PROPS-39", text, "effects", why="expected ten numbers")
    for label, v in (("zero", "0"), ("one", "1"), ("above", "1.5")):
        yield value_case(
            f"ramp_threshold_{label}",
            "PROPS-39",
            f"ramp = 1, 2, 3, 4, 5, 6, 7, 8, 9, {v}\n",
            "effects",
            why="expected 9 colour values 0..1024 and a threshold between 0 and 1",
        )
    yield props(
        "props.effect.image_keys",
        "PROPS-40",
        "flow speed at the ends, dlight, lighting rgb in an image file",
        "flow speed = 0\nflow speed = 4096\ndlight = auto\n",
        "image",
        accepted=[("flow speed", 1), ("flow speed", 2), ("dlight", 3)],
    )
    yield value_case("image_flow_over", "PROPS-40", "flow speed = 4097\n", "image", why="number out of range")
    yield props(
        "props.effect.texture_path",
        "PROPS-41",
        "the effect texture is a path",
        "texture = fx/a.tga\n",
        "effects",
        accepted=[("texture", 1)],
        lines=[pline("texture", 1, path="fx/a.tga")],
    )
    yield value_case(
        "effect_texture_dotdot", "PROPS-41", "texture = ../a.tga\n", "effects", why="expected a game-relative file name"
    )
    yield props(
        "props.effect.texture_not_scale",
        "PROPS-41",
        "texture, texture scale and texture wrap are different keys",
        "texture = a.tga\ntexture scale = raw\ntexture wrap = repeat\n",
        "image",
        accepted=[("texture", 1), ("texture scale", 2), ("texture wrap", 3)],
    )


def props_cases() -> Iterator[Case]:
    yield from props_shape_cases()
    yield from props_limit_cases()
    yield from props_value_cases()
    yield from props_block_cases()
    yield from props_kind_cases()
    yield from props_effect_cases()


def ferr(line: int, text: str) -> Refuse:
    """a refused .frames declaration: the message starts `sidecar line N: text`"""
    return Refuse("^" + re.escape(f"sidecar line {line}: {text}"))


def frames(
    name: str,
    part: str,
    doc: str,
    text: str,
    want: Ok | Refuse | None = None,
    *,
    n: int = 8,
    names: Sequence[str] | None = None,
    use: dict[str, str] | None = None,
    sounds: Sequence[str] = (),
) -> Case:
    """a .frames text of a model of n frames (with these frame names), and what RM_AnimParse makes of it. use: files a
    `use` line may name (path: text); sounds: more sound files (paths below main) than sidecar.fixtures() has"""
    args = {"frames": str(n)}
    if names is not None:
        args["names"] = names_arg(names)
    if use:
        args["use"] = "1"
    return Case(
        name,
        part,
        doc,
        text.encode("latin-1"),
        want if want is not None else Ok({"declared": "1"}),
        "n/a",
        loader="frames",
        folder="models/gen",
        ext="frames",
        args=args,
        files={path: body.encode("latin-1") for path, body in (use or {}).items()}
        | {path: wav.simple(8) for path in sounds},
    )


NOTHING = Ok({"declared": "0"})


def frames_basic_cases() -> Iterator[Case]:
    for label, text in (
        ("empty", ""),
        ("blanks", "\n\n  \n\t\n"),
        ("comments", "# a\n  # b\n"),
        ("comment_semicolon", "# a ; b\n"),
        ("range_only", "range idle 0 3\nrange zzz\n"),
    ):
        yield frames(
            f"frames.basic.nothing_{label}", "FRAMES-01", f"a text that declares nothing: {label}", text, NOTHING
        )
    one = Ok({"declared": "1", "states": state("a", 0, 1)})
    yield frames(
        "frames.basic.valid",
        "FRAMES-27",
        "one state: the declaration has its counts, a hash, and 3 samples",
        "state a 0 1\n",
        Ok(
            {
                "declared": "1",
                "hashnz": "1",
                "samples": "3",
                "blendmode": "0",
                "states": state("a", 0, 1),
                "blends": "-",
                "layers": "-",
                "events": "-",
                "mutes": "-",
            }
        ),
    )
    yield frames(
        "frames.basic.crlf",
        "FRAMES-02",
        "CRLF line ends",
        "state a 0 1\r\nstate b 1 1\r\n",
        Ok({"states": state("a", 0, 1) + ";" + state("b", 1, 1)}),
    )
    yield frames("frames.basic.no_newline", "FRAMES-02", "no newline at the end", "state a 0 1", one)
    yield frames("frames.basic.tabs", "FRAMES-02", "tabs between the words", "state\ta\t0\t1\n", one)
    yield frames(
        "frames.basic.semicolons",
        "FRAMES-02",
        "; ends an item",
        "state a 0 1;state b 1 1\n",
        Ok({"states": state("a", 0, 1) + ";" + state("b", 1, 1)}),
    )
    yield frames(
        "frames.basic.semicolon_line_numbers",
        "FRAMES-02",
        "the line number counts items",
        "state a 0 1;bogus\n",
        ferr(2, "unknown keyword 'bogus'"),
    )
    yield frames(
        "frames.basic.lone_cr",
        "FRAMES-02",
        "a lone CR is white space, not a line end: one line",
        "state a 0 1\rstate b 1 1\n",
        ferr(1, "state 'a': unexpected 'state'"),
    )
    yield frames("frames.basic.bom", "FRAMES-03", "a BOM at the start", "\xef\xbb\xbfstate a 0 1\n", one)
    yield frames(
        "frames.basic.bom_in_use",
        "FRAMES-03",
        "a BOM at the start of a used file is not skipped",
        "use frames_use/bom_in_use.frames\n",
        Refuse(r"^frames_use/bom_in_use\.frames line 1: unknown keyword"),
        use={"frames_use/bom_in_use.frames": "\xef\xbb\xbfstate a 0 1\n"},
    )
    yield frames("frames.basic.keyword_case", "FRAMES-05", "keywords in capitals", "STATE a 0 1\n", one)
    yield frames(
        "frames.basic.unknown_keyword",
        "FRAMES-05",
        "an unknown first word",
        "bogus 1\n",
        ferr(1, "unknown keyword 'bogus'"),
    )
    yield frames(
        "frames.basic.skin_removed",
        "FRAMES-05",
        "the skin line of format version 1",
        "skin = embedded\n",
        ferr(1, "the 'skin' line was removed (format version 1)"),
    )
    words = "state a 0 1 " + " ".join(["loop"] * 60)
    yield frames("frames.basic.words_64", "FRAMES-04", "64 words on a line", words, Ok({"declared": "1"}))
    yield frames("frames.basic.words_65", "FRAMES-04", "65 words on a line", words + " loop", ferr(1, "too many items"))
    yield frames(
        "frames.basic.long_line_cut",
        "FRAMES-04",
        "a line of over 511 characters is cut where it is",
        "state a 0 1" + " " * 600 + "loop\n" + "bogus\n",
        ferr(2, "unknown keyword 'bogus'"),
    )
    yield frames("frames.basic.nul_ends", "FRAMES-04", "a NUL ends the text", "state a 0 1\n\0bogus\n", one)
    yield frames(
        "frames.basic.stateless_first",
        "FRAMES-26",
        "a blend that names a state declared later",
        "blend a b 0.1\nstate a 0 1\nstate b 1 1\n",
        ferr(1, "blend: unknown state 'a'"),
    )


def frames_state_cases() -> Iterator[Case]:
    n = 8
    for label, text, fr in (
        ("0_1", "state a 0 1", (0, 1)),
        ("0_n", f"state a 0 {n}", (0, n)),
        ("last", f"state a {n - 1} 1", (n - 1, 1)),
        ("split", "state a 3 5", (3, 5)),
        ("plus", "state a +3 1", (3, 1)),
        ("minus_zero", "state a -0 1", (0, 1)),
    ):
        yield frames(
            f"frames.state.ok_{label}", "FRAMES-06", f"{text}", text + "\n", Ok({"states": state("a", *fr)}), n=n
        )
    for label, text in (
        ("first_negative", "state a -1 2"),
        ("count_zero", "state a 0 0"),
        ("count_negative", "state a 2 -1"),
        ("first_n", f"state a {n} 1"),
        ("first_over", f"state a {n + 3} 1"),
        ("sum_over", f"state a 3 {n - 2}"),
    ):
        yield frames(
            f"frames.state.bad_{label}",
            "FRAMES-06",
            text,
            text + "\n",
            Refuse(r"^sidecar line 1: state 'a': frames -?\d+ \+ -?\d+ do not fit the model's 8 frames"),
            n=n,
        )
    for label, text in (
        ("fraction", "state a 3.5 1"),
        ("hex", "state a 0x3 1"),
        ("word", "state a abc 1"),
        ("huge", "state a 99999999999999999999 1"),
    ):
        yield frames(
            f"frames.state.not_number_{label}",
            "FRAMES-06",
            text,
            text + "\n",
            Refuse(r"^sidecar line 1: state 'a': (FIRST and COUNT must be numbers|frames)"),
            n=n,
        )
    yield frames(
        "frames.state.too_few_words",
        "FRAMES-06",
        "state with too few words",
        "state a 0\n",
        ferr(1, "expected 'state NAME FIRST COUNT [loop] [free SECONDS]'"),
    )
    yield frames(
        "frames.state.no_frames_in_model",
        "FRAMES-06",
        "every state fails in a model of no frames",
        "state a 0 1\n",
        Refuse(r"^sidecar line 1: state 'a': frames"),
        n=0,
    )
    yield frames(
        "frames.state.name_31",
        "FRAMES-07",
        "a state name of 31 characters",
        "state " + "n" * 31 + " 0 1\n",
        Ok({"states": state("n" * 31, 0, 1)}),
    )
    yield frames(
        "frames.state.name_32",
        "FRAMES-07",
        "a state name of 32 characters",
        "state " + "n" * 32 + " 0 1\n",
        ferr(1, "'" + "n" * 32 + "' is not a valid state name"),
    )
    yield frames(
        "frames.state.name_star", "FRAMES-07", "the name *", "state * 0 1\n", ferr(1, "'*' is not a valid state name")
    )
    yield frames(
        "frames.state.name_star_inside",
        "FRAMES-07",
        "a name that has a * is allowed",
        "state a* 0 1\n",
        Ok({"states": state("a*", 0, 1)}),
    )
    yield frames(
        "frames.state.name_comma",
        "FRAMES-07",
        "a comma in a name",
        "state a,b 0 1\n",
        ferr(1, "'a,b' is not a valid state name"),
    )
    yield frames(
        "frames.state.twice_case",
        "FRAMES-07",
        "a name twice, in another case",
        "state a 0 1\nstate A 1 1\n",
        ferr(2, "state 'A' is declared twice"),
    )
    yield frames(
        "frames.state.adjacent",
        "FRAMES-08",
        "adjacent states",
        "state a 0 2\nstate b 2 2\n",
        Ok({"states": state("a", 0, 2) + ";" + state("b", 2, 2)}),
    )
    yield frames(
        "frames.state.overlap",
        "FRAMES-08",
        "states that share a frame",
        "state a 0 3\nstate b 2 2\n",
        ferr(2, "state 'b' overlaps state 'a'"),
    )
    yield frames(
        "frames.state.loop",
        "FRAMES-09",
        "loop, free and both",
        "state a 0 1 loop\nstate b 1 1 free 0.5\nstate c 2 1 loop free 60\nstate d 3 1 free 0.001\n",
        Ok(
            {
                "states": ";".join(
                    (state("a", 0, 1, 1), state("b", 1, 1, 2, 0.5), state("c", 2, 1, 3, 60), state("d", 3, 1, 2, 0.001))
                )
            }
        ),
    )
    for label, text, why in (
        ("word", "state a 0 1 spin", "state 'a': unexpected 'spin'"),
        ("free_none", "state a 0 1 free", "state 'a': free needs seconds above 0"),
        ("free_zero", "state a 0 1 free 0", "state 'a': free needs seconds above 0"),
        ("free_negative", "state a 0 1 free -1", "state 'a': free needs seconds above 0"),
        ("free_over", "state a 0 1 free 61", "state 'a': free needs seconds above 0"),
        ("free_nan", "state a 0 1 free nan", "state 'a': free needs seconds above 0"),
        ("free_inf", "state a 0 1 free inf", "state 'a': free needs seconds above 0"),
        ("free_small", "state a 0 1 free 0.0005", "state 'a': free period"),
    ):
        yield frames(f"frames.state.flag_{label}", "FRAMES-09", text, text + "\n", ferr(1, why))
    big = "".join(f"state s{i} {i % 8} 1\n" for i in range(0))
    del big
    many = "".join(f"state s{i} 0 1\n" for i in range(1))
    del many
    states_128 = "".join(f"state s{i} {i} 1\n" for i in range(128))
    yield frames("frames.state.count_128", "FRAMES-10", "128 states", states_128, Ok({"declared": "1"}), n=128)
    yield frames(
        "frames.state.count_129",
        "FRAMES-10",
        "the 129th state",
        states_128 + "state s128 0 1\n",
        ferr(129, "more than 128 states"),
        n=129,
    )
    yield frames(
        "frames.state.count_129_before_name",
        "FRAMES-10",
        "the limit is checked before the name",
        states_128 + "state * 0 1\n",
        ferr(129, "more than 128 states"),
        n=129,
    )


def frames_auto_cases() -> Iterator[Case]:
    names = ["stand01", "stand02", "stand03", "run1", "run2", "jump", "jump", "x_"]
    yield frames(
        "frames.auto.groups",
        "FRAMES-11",
        "frames of equal names, trailing digits dropped, make one state each",
        "states auto\n",
        Ok({"states": ";".join((state("stand", 0, 3), state("run", 3, 2), state("jump", 5, 2), state("x", 7, 1)))}),
        names=names,
    )
    yield frames(
        "frames.auto.loop",
        "FRAMES-11",
        "states auto loop",
        "states auto loop\n",
        Ok({"states": state("stand", 0, 2, 1)}),
        n=2,
        names=["stand1", "stand2"],
    )
    yield frames(
        "frames.auto.digits_only",
        "FRAMES-11",
        "names of only digits give no state",
        "states auto\n",
        ferr(1, "'states auto' found no frame names to group"),
        n=2,
        names=["12", "34"],
    )
    yield frames(
        "frames.auto.odd_characters",
        "FRAMES-11",
        "a , # * or space in a frame name becomes _",
        "states auto\n",
        Ok({"declared": "1"}),
        n=1,
        names=["a,b#c*d"],
    )
    yield frames(
        "frames.auto.same_base_twice",
        "FRAMES-11",
        "a base that comes again after another gets ~2",
        "states auto\n",
        Ok({"states": ";".join((state("a", 0, 1), state("b", 1, 1), state("a~2", 2, 1)))}),
        n=3,
        names=["a1", "b1", "a2"],
    )
    yield frames(
        "frames.auto.after_explicit",
        "FRAMES-11",
        "frames in a declared state are skipped",
        "state first 0 2\nstates auto\n",
        Ok({"states": state("first", 0, 2) + ";" + state("b", 2, 1)}),
        n=3,
        names=["a1", "a2", "b1"],
    )
    yield frames(
        "frames.auto.explicit_after_overlaps",
        "FRAMES-11",
        "an explicit state after states auto overlaps",
        "states auto\nstate x 0 1\n",
        ferr(2, "state 'x' overlaps state"),
        n=2,
        names=["a1", "a2"],
    )
    yield frames(
        "frames.auto.no_names",
        "FRAMES-11",
        "no frame names",
        "states auto\n",
        ferr(1, "'states auto' needs frame names"),
    )
    yield frames(
        "frames.auto.found_none",
        "FRAMES-11",
        "no frame gives a state",
        "states auto\n",
        ferr(1, "'states auto' found no frame names to group"),
        n=0,
        names=[],
    )
    for label, text in (("bare", "states"), ("word", "states foo"), ("extra", "states auto loop x")):
        yield frames(
            f"frames.auto.syntax_{label}",
            "FRAMES-11",
            text,
            text + "\n",
            ferr(1, "expected 'states auto [loop]'"),
            n=2,
            names=["a1", "a2"],
        )
    runs = [chr(97 + i // 26) + chr(97 + i % 26) + "1" for i in range(129)]
    yield frames(
        "frames.auto.over_128",
        "FRAMES-11",
        "129 different names",
        "states auto\n",
        Refuse(r"^sidecar line 1: 'states auto' makes more than 128 states"),
        n=129,
        names=runs,
    )
    yield frames(
        "frames.auto.name_16_bytes",
        "FRAMES-12",
        "frame names that fill their 16 bytes",
        "states auto\n",
        Ok({"declared": "1"}),
        n=2,
        names=["abcdefghijklmnop", "abcdefghijklmnop"],
    )


def frames_blend_cases() -> Iterator[Case]:
    base = "state a 0 1\nstate b 1 1\n"
    yield frames(
        "frames.blend.ok",
        "FRAMES-13",
        "a blend with and without a curve",
        base + "blend a b 0.1\nblend b a 0 smooth\nblend * * 10 LINEAR\nblend a * 5 linear\n",
        Ok({"blends": ";".join((blend(0, 1, 0.1), blend(1, 0, 0, 1), blend(-1, -1, 10, 0), blend(0, -1, 5, 0)))}),
    )
    yield frames(
        "frames.blend.star_first",
        "FRAMES-13",
        "a blend with * before any state",
        "blend * * 1\n",
        Ok({"blends": blend(-1, -1, 1)}),
    )
    yield frames(
        "frames.blend.duplicates",
        "FRAMES-13",
        "the same blend twice",
        base + "blend a b 1\nblend a b 1\n",
        Ok({"blends": blend(0, 1, 1) + ";" + blend(0, 1, 1)}),
    )
    for label, text, why in (
        ("few", "blend a b", "expected 'blend FROM TO SECONDS [linear|smooth]'"),
        ("many", "blend a b 1 linear x", "expected 'blend FROM TO SECONDS [linear|smooth]'"),
        ("unknown_from", "blend z b 1", "blend: unknown state 'z'"),
        ("unknown_to", "blend a z 1", "blend: unknown state 'z'"),
        ("time_negative", "blend a b -1", "blend: '-1' is not a time between 0 and 10 seconds"),
        ("time_over", "blend a b 10.5", "blend: '10.5' is not a time between 0 and 10 seconds"),
        ("time_nan", "blend a b nan", "blend: 'nan' is not a time between 0 and 10 seconds"),
        ("time_word", "blend a b soon", "blend: 'soon' is not a time between 0 and 10 seconds"),
        ("curve", "blend a b 1 cubic", "blend: expected linear or smooth, not 'cubic'"),
    ):
        yield frames(f"frames.blend.bad_{label}", "FRAMES-13", text, base + text + "\n", ferr(3, why))
    lines = "".join("blend a b 1\n" for _ in range(128))
    yield frames("frames.blend.count_128", "FRAMES-13", "128 blend lines", base + lines, Ok({"declared": "1"}))
    yield frames(
        "frames.blend.count_129",
        "FRAMES-13",
        "the 129th blend line",
        base + lines + "blend a b 1\n",
        ferr(131, "more than 128 blend lines"),
    )
    yield frames(
        "frames.blendmode.values",
        "FRAMES-14",
        "local and linear, the last wins",
        "blendmode local\nblendmode LINEAR\n",
        Ok({"blendmode": "1"}),
    )
    for label, text in (("word", "blendmode both"), ("none", "blendmode"), ("extra", "blendmode local x")):
        yield frames(
            f"frames.blendmode.bad_{label}",
            "FRAMES-14",
            text,
            text + "\n",
            ferr(1, "expected 'blendmode local|linear'"),
        )


def frames_layer_cases() -> Iterator[Case]:
    base = "state a 0 2\nstate b 2 2\n"
    yield frames(
        "frames.layer.hold",
        "FRAMES-15",
        "a hold layer",
        base + "layer kick rigid hold a\n",
        Ok({"layers": "kick:1:1:0,0,0:0,0,0:0:0:-:0.1,0.1,0:0:4:1"}),
    )
    yield frames(
        "frames.layer.shot",
        "FRAMES-15",
        "a shot layer on entering a state",
        base + "layer kick rigid shot enter b\n",
        Ok({"layers": "kick:1:2:0,0,0:0,0,0:1:1:-:0.02,0.1,0:0:4:ffffffff"}),
    )
    yield frames(
        "frames.layer.name_31",
        "FRAMES-15",
        "a layer name of 31 characters",
        base + "layer " + "k" * 31 + " rigid hold a\n",
        Ok({"declared": "1"}),
    )
    for label, text, why in (
        ("few", "layer kick rigid", "layer: expected 'layer NAME rigid ... hold|shot ...'"),
        ("name_32", "layer " + "k" * 32 + " rigid hold a", "layer name too long"),
        ("twice", "layer k rigid hold a\nlayer K rigid hold a", "layer 'K' is declared twice"),
        ("add", "layer k add hold a", "additive clip layers are not supported"),
        ("payload", "layer k flex hold a", "layer 'k': expected 'rigid', not 'flex'"),
    ):
        line = 4 if label == "twice" else 3
        yield frames(f"frames.layer.bad_{label}", "FRAMES-15", text.split("\n")[0], base + text + "\n", ferr(line, why))
    sixteen = "".join(f"layer l{i} rigid hold a\n" for i in range(16))
    yield frames("frames.layer.count_16", "FRAMES-15", "16 layers", base + sixteen, Ok({"declared": "1"}))
    yield frames(
        "frames.layer.count_17",
        "FRAMES-15",
        "the 17th layer",
        base + sixteen + "layer l16 rigid hold a\n",
        ferr(19, "more than 16 layers"),
    )
    yield frames(
        "frames.layer.offset_angles",
        "FRAMES-16",
        "offset and angles at their limits, negative, and repeated",
        base + "layer k rigid offset 64 -64 0 angles 45 -45 0 offset 1 2 3 hold a\n",
        Ok({"layers": "k:1:1:1,2,3:45,-45,0:0:0:-:0.1,0.1,0:0:4:1"}),
    )
    for label, text, why in (
        ("offset_two", "layer k rigid offset 1 2 hold a", "layer 'k': 'hold' is not a valid offset (at most 64)"),
        ("offset_over", "layer k rigid offset 65 0 0 hold a", "layer 'k': '65' is not a valid offset (at most 64)"),
        ("angles_over", "layer k rigid angles 46 0 0 hold a", "layer 'k': '46' is not a valid angles (at most 45)"),
        ("offset_nan", "layer k rigid offset nan 0 0 hold a", "layer 'k': 'nan' is not a valid offset (at most 64)"),
        ("no_control", "layer k rigid offset 1 2 3", "layer 'k': expected 'hold' or 'shot'"),
        ("other_control", "layer k rigid toggle a", "layer 'k': expected 'hold' or 'shot', not 'toggle'"),
    ):
        yield frames(f"frames.layer.bad_{label}", "FRAMES-16", text, base + text + "\n", ferr(3, why))
    yield frames(
        "frames.hold.list",
        "FRAMES-17",
        "a list of states, a trailing comma",
        base + "layer k rigid hold A,b,\n",
        Ok({"layers": "k:1:1:0,0,0:0,0,0:0:0:-:0.1,0.1,0:0:4:3"}),
    )
    for label, text, why in (
        ("none", "layer k rigid hold", "layer 'k': hold needs a state list"),
        ("unknown", "layer k rigid hold z", "layer 'k': unknown state 'z'"),
        ("leading_comma", "layer k rigid hold ,a", "layer 'k': unknown state ''"),
        ("double_comma", "layer k rigid hold a,,b", "layer 'k': unknown state ''"),
    ):
        yield frames(f"frames.hold.bad_{label}", "FRAMES-17", text, base + text + "\n", ferr(3, why))
    yield frames(
        "frames.shot.frame",
        "FRAMES-18",
        "a frame trigger of 1 and of 8 numbers",
        base + "layer k rigid shot frame 0\nlayer j rigid shot frame 0 1 2 3 3 2 1 0\n",
        Ok({"declared": "1"}),
        n=4,
    )
    for label, text, why in (
        ("none", "layer k rigid shot", "layer 'k': shot needs a trigger"),
        ("enter_unknown", "layer k rigid shot enter z", "layer 'k': enter needs a known state"),
        ("frame_none", "layer k rigid shot frame in 0.1", "layer 'k': frame needs at least one number"),
        ("frame_fraction", "layer k rigid shot frame 1.5", "layer 'k': frame needs at least one number"),
        ("frame_outside", "layer k rigid shot frame 4", "layer 'k': frame 4 is outside the model's 4 frames"),
        ("frame_negative", "layer k rigid shot frame -1", "layer 'k': frame -1 is outside the model's 4 frames"),
        ("frame_nine", "layer k rigid shot frame 0 0 0 0 0 0 0 0 0", "layer 'k': at most 8 frame numbers"),
        ("muzzleflash", "layer k rigid shot muzzleflash", "layer 'k': the muzzleflash trigger is not supported"),
        ("other", "layer k rigid shot click", "layer 'k': unknown trigger 'click'"),
    ):
        yield frames(
            f"frames.shot.bad_{label}",
            "FRAMES-18",
            text,
            base + text + "\n",
            Refuse(r"^sidecar line 3: layer 'k': " + re.escape(why.split("'k': ", 1)[1])),
            n=4,
        )
    yield frames(
        "frames.opts.hold_in_out",
        "FRAMES-19",
        "in and out at 0 and 10, smooth, on a hold",
        base + "layer k rigid hold a in 0 out 10 smooth\n",
        Ok({"layers": "k:1:1:0,0,0:0,0,0:0:0:-:0,10,0:1:4:1"}),
    )
    yield frames(
        "frames.opts.shot_all",
        "FRAMES-19",
        "a shot with in, out, jitter, max and while",
        base + "layer k rigid shot enter b in 0.5 out 1 jitter 1 max 8 while a,b linear\n",
        Ok({"layers": "k:1:2:0,0,0:0,0,0:1:1:-:0.5,1,1:0:8:3"}),
    )
    for label, text, why in (
        ("in_missing", "layer k rigid hold a in", "layer 'k': in needs seconds between 0 and 10"),
        ("in_over", "layer k rigid hold a in 11", "layer 'k': in needs seconds between 0 and 10"),
        ("out_negative", "layer k rigid hold a out -1", "layer 'k': out needs seconds between 0 and 10"),
        ("jitter_over", "layer k rigid shot enter b jitter 2", "layer 'k': jitter needs a number between 0 and 1"),
        ("max_zero", "layer k rigid shot enter b max 0", "layer 'k': max needs a number between 1 and 8"),
        ("max_nine", "layer k rigid shot enter b max 9", "layer 'k': max needs a number between 1 and 8"),
        ("while_unknown", "layer k rigid shot enter b while z", "layer 'k': unknown state 'z'"),
        ("while_missing", "layer k rigid shot enter b while", "layer 'k': while needs a state list"),
        ("shot_silent", "layer k rigid shot enter b in 0 out 0", "layer 'k': in + out must be above 0"),
        ("hold_jitter", "layer k rigid hold a jitter 1", "layer 'k': unexpected 'jitter'"),
        ("hold_max", "layer k rigid hold a max 2", "layer 'k': unexpected 'max'"),
        ("hold_while", "layer k rigid hold a while a", "layer 'k': unexpected 'while'"),
        ("word", "layer k rigid hold a fast", "layer 'k': unexpected 'fast'"),
    ):
        yield frames(f"frames.opts.bad_{label}", "FRAMES-19", text, base + text + "\n", ferr(3, why))


def frames_event_cases() -> Iterator[Case]:
    yield frames(
        "frames.event.ok",
        "FRAMES-20",
        "events: a position, a fraction, a volume at both ends",
        "event frame 0 sound gen/a.wav\nevent frame 4.999 sound gen/b.wav volume -60\nevent frame 3 sound gen/a.wav volume 6\nevent frame 1 sound gen/a.wav volume 0\n",
        Ok({"declared": "1"}),
        n=5,
    )
    for label, text, why in (
        (
            "outside",
            "event frame 5 sound gen/a.wav",
            "event frame: position 5 is outside the model's 5 frames (0 to below 5)",
        ),
        ("negative", "event frame -0.5 sound gen/a.wav", "event frame: position -0.5 is outside"),
        ("nan", "event frame nan sound gen/a.wav", "event frame: 'nan' is not a position"),
        ("word", "event frame x sound gen/a.wav", "event frame: 'x' is not a position"),
        ("kind", "event shout 1 sound gen/a.wav", "expected 'event frame POS sound NAME"),
        ("short", "event frame 1", "event: expected 'sound NAME' after the position (or 'eject')"),
        ("no_sound_word", "event frame 1 gen/a.wav", "event: expected 'sound NAME' after the position (or 'eject')"),
        ("no_name", "event frame 1 sound", "event: expected 'sound NAME' after the position (or 'eject')"),
        (
            "volume_missing",
            "event frame 1 sound gen/a.wav volume",
            "event: volume needs a number of dB between -60 and 6",
        ),
        (
            "volume_over",
            "event frame 1 sound gen/a.wav volume 7",
            "event: '7' is not a volume between -60 and 6 dB",
        ),
        (
            "volume_under",
            "event frame 1 sound gen/a.wav volume -61",
            "event: '-61' is not a volume between -60 and 6 dB",
        ),
        (
            "volume_word",
            "event frame 1 sound gen/a.wav loud 3",
            "event: expected 'volume DB' (-60 to 6) after the sound, not 'loud'",
        ),
        ("extra", "event frame 1 sound gen/a.wav volume 1 more", "event: unexpected 'more'"),
    ):
        yield frames(
            f"frames.event.bad_{label}",
            "FRAMES-20",
            text,
            text + "\n",
            Refuse(r"^sidecar line 1: " + re.escape(why)),
            n=5,
        )
    sixty4 = "".join("event frame 0 sound gen/a.wav\n" for _ in range(64))
    yield frames("frames.event.count_64", "FRAMES-20", "64 events", sixty4, Ok({"declared": "1"}))
    yield frames(
        "frames.event.count_65_first",
        "FRAMES-20",
        "the 65th event, written badly: the count is the first error",
        sixty4 + "event bad\n",
        ferr(65, "more than 64 events"),
    )
    yield frames(
        "frames.event.clip",
        "FRAMES-21",
        "an event written against a clip: the parser keeps it (the clip is checked when a model's clips are known)",
        "event clip fire 0.25 sound gen/a.wav\n",
        Ok({"declared": "1"}),
    )
    yield frames(
        "frames.event.clip_name_32",
        "FRAMES-21",
        "a clip name of 32 characters",
        "event clip " + "c" * 32 + " 0.25 sound gen/a.wav\n",
        ferr(1, "event clip: the clip name is too long"),
    )
    for label, t in (("missing", ""), ("negative", " -1"), ("over", " 3601"), ("nan", " nan"), ("word", " soon")):
        yield frames(
            f"frames.event.clip_time_{label}",
            "FRAMES-21",
            f"an event clip with the time {t.strip() or 'missing'}",
            f"event clip fire{t} sound gen/a.wav\n",
            Refuse(r"^sidecar line 1: event clip: "),
        )
    yield frames(
        "frames.event.clip_time_ends",
        "FRAMES-21",
        "the time at 0 and 3600",
        "event clip fire 0 sound gen/a.wav\nevent clip fire 3600 sound gen/a.wav\n",
        Ok({"declared": "1"}),
    )
    yield frames(
        "frames.event.eject", "FRAMES-22", "an eject event", "event frame 1 eject\n", Ok({"declared": "1"}), n=5
    )
    yield frames(
        "frames.event.eject_extra",
        "FRAMES-22",
        "a word after eject",
        "event frame 1 eject sound\n",
        ferr(1, "event eject: unexpected 'sound' (an eject event takes no sound and no volume)"),
        n=5,
    )
    yield frames(
        "frames.event.eject_volume",
        "FRAMES-22",
        "a volume after eject",
        "event frame 1 eject volume 2\n",
        ferr(1, "event eject: unexpected 'volume'"),
        n=5,
    )
    for label, name_ in (
        ("ogg", "gen/e.ogg"),
        ("upper", "GEN/A.WAV"),
        ("ogg_for_wav", "gen/only.wav"),
        ("length_63", "gen/" + "n" * 55 + ".wav"),
    ):
        want = (
            Ok({"declared": "1"})
            if label != "length_63"
            else Refuse(r"^sidecar line 1: event: .* does not exist|^sidecar line 1: sound/")
        )
        yield frames(
            f"frames.sound.name_{label}",
            "FRAMES-23",
            f"the sound {name_!r}",
            f"event frame 1 sound {name_}\n",
            want,
            n=5,
        )
    for label, name_ in (
        ("empty_ext", "gen/a"),
        ("dotdot", "../a.wav"),
        ("slash", "/gen/a.wav"),
        ("backslash", "\\gen\\a.wav"),
        ("colon", "c:a.wav"),
        ("star", "gen/*.wav"),
        ("hash", "gen/a#.wav"),
        ("quote", 'gen/a".wav'),
        ("high", "gen/\xe9.wav"),
        ("only_ext", ".wav"),
        ("other_ext", "gen/a.mp3"),
        ("len_64", "g" * 60 + ".wav"),
    ):
        yield frames(
            f"frames.sound.bad_{label}",
            "FRAMES-23",
            f"the sound {name_!r} is not a sound name",
            f"event frame 1 sound {name_}\n",
            Refuse(r"^sidecar line 1: event: '.*' is not a sound name"),
            n=5,
        )
    yield frames(
        "frames.sound.missing",
        "FRAMES-23",
        "a sound that is not there",
        "event frame 1 sound gen/zzz.wav\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
        n=5,
    )
    yield frames(
        "frames.mute.ok",
        "FRAMES-24",
        "mute lines with an event",
        "event frame 1 sound gen/a.wav\nmute sound gen/b.wav\nmute sound gen/c.wav\n",
        Ok({"mutes": "gen/b.wav;gen/c.wav"}),
        n=5,
    )
    yield frames(
        "frames.mute.eight",
        "FRAMES-24",
        "eight mute lines",
        "event frame 1 sound gen/a.wav\n" + "".join("mute sound gen/b.wav\n" for _ in range(8)),
        Ok({"declared": "1"}),
        n=5,
    )
    yield frames(
        "frames.mute.nine",
        "FRAMES-24",
        "the ninth mute line",
        "event frame 1 sound gen/a.wav\n" + "".join("mute sound gen/b.wav\n" for _ in range(9)),
        ferr(10, "more than 8 mute lines"),
        n=5,
    )
    yield frames(
        "frames.mute.syntax",
        "FRAMES-24",
        "a mute line that is not mute sound NAME",
        "event frame 1 sound gen/a.wav\nmute gen/b.wav\n",
        ferr(2, "expected 'mute sound NAME'"),
        n=5,
    )
    yield frames(
        "frames.mute.alone",
        "FRAMES-24",
        "a mute with no sound event",
        "mute sound gen/b.wav\n",
        Refuse(r"^sidecar line 1: 'mute sound' needs at least one 'event'"),
        n=5,
    )
    yield frames(
        "frames.mute.eject_is_no_sound",
        "FRAMES-24",
        "an eject event is no sound event",
        "event frame 1 eject\nmute sound gen/b.wav\n",
        Refuse(r"^sidecar line 2: 'mute sound' needs at least one 'event'"),
        n=5,
    )
    yield frames(
        "frames.mute.bad_name",
        "FRAMES-24",
        "a mute with a bad name",
        "event frame 1 sound gen/a.wav\nmute sound ../b.wav\n",
        Refuse(r"^sidecar line 2: mute sound: '.*' is not a sound name"),
        n=5,
    )


def frames_use_cases() -> Iterator[Case]:
    def u(label: str) -> str:
        return f"frames_use/{label}.frames"

    yield frames(
        "frames.use.ok",
        "FRAMES-25",
        "a used file contributes its states",
        f"use {u('ok')}\nstate b 1 1\n",
        Ok({"states": state("a", 0, 1) + ";" + state("b", 1, 1)}),
        use={u("ok"): "state a 0 1\n"},
    )
    yield frames(
        "frames.use.declares_nothing_but_is_declared",
        "FRAMES-25",
        "a used file that declares nothing still makes a declaration",
        f"use {u('empty')}\n",
        Ok({"declared": "1", "states": "-"}),
        use={u("empty"): "# nothing\nrange a 0 1\n"},
    )
    yield frames(
        "frames.use.range_ignored",
        "FRAMES-25",
        "range lines of a used file are ignored",
        f"use {u('range')}\nstate a 0 1\n",
        Ok({"declared": "1"}),
        use={u("range"): "range x 0 3\n"},
    )
    yield frames(
        "frames.use.words",
        "FRAMES-25",
        "use with no path, and with two",
        "use\n",
        ferr(1, "expected 'use PATH'"),
        use={},
    )
    yield frames(
        "frames.use.two_words",
        "FRAMES-25",
        "use with two paths",
        "use a b\n",
        ferr(1, "expected 'use PATH'"),
        use={"frames_use/x.frames": "state a 0 1\n"},
    )
    yield frames(
        "frames.use.unavailable",
        "FRAMES-25",
        "use where there is no way to read a file",
        "use a.frames\n",
        ferr(1, "use is not available here"),
    )
    yield frames(
        "frames.use.cannot_read",
        "FRAMES-25",
        "a used file that is not there",
        f"use {u('missing')}\n",
        ferr(1, f"cannot read '{u('missing')}'"),
        use={"frames_use/unused.frames": ""},
    )
    yield frames(
        "frames.use.error_label",
        "FRAMES-25",
        "an error in a used file carries that file's name",
        f"use {u('err')}\n",
        Refuse(r"^" + re.escape(u("err")) + r" line 2: unknown keyword 'bogus'"),
        use={u("err"): "state a 0 1\nbogus\n"},
    )
    chain = {u(f"d{i}"): (f"use {u(f'd{i + 1}')}\n" if i < 3 else "state a 0 1\n") for i in range(4)}
    yield frames(
        "frames.use.depth_4",
        "FRAMES-25",
        "a chain of four levels: the deepest file is at depth 3",
        f"use {u('d0')}\n",
        Ok({"states": state("a", 0, 1)}),
        use=chain,
    )
    chain5 = {u(f"e{i}"): (f"use {u(f'e{i + 1}')}\n" if i < 4 else "state a 0 1\n") for i in range(5)}
    yield frames(
        "frames.use.depth_5",
        "FRAMES-25",
        "a chain of five levels",
        f"use {u('e0')}\n",
        Refuse(r"^" + re.escape(u("e3")) + r" line 1: use nested more than 4 deep"),
        use=chain5,
    )
    yield frames(
        "frames.use.self",
        "FRAMES-25",
        "a file that uses itself",
        f"use {u('self')}\n",
        Refuse(r"use nested more than 4 deep"),
        use={u("self"): f"use {u('self')}\n"},
    )
    yield frames(
        "frames.use.order",
        "FRAMES-26",
        "a used file's state is declared where the use line is",
        f"use {u('ord')}\nblend a b 1\nstate b 1 1\n",
        ferr(2, "blend: unknown state 'b'"),
        use={u("ord"): "state a 0 1\n"},
    )
    yield frames(
        "frames.use.overlap",
        "FRAMES-08",
        "a state of a used file overlaps a state of the text",
        f"state x 0 2\nuse {u('ov')}\n",
        Refuse(r"^" + re.escape(u("ov")) + r" line 1: state 'a' overlaps state 'x'"),
        use={u("ov"): "state a 1 1\n"},
    )
    yield frames(
        "frames.use.path_63",
        "FRAMES-25",
        "a used path of 63 characters",
        f"use {'p' * 40}/{'q' * 15}.frames\n",
        Ok({"states": state("a", 0, 1)}),
        use={f"{'p' * 40}/{'q' * 15}.frames": "state a 0 1\n"},
    )


def ev(
    pos: float,
    vol: float,
    sound: str,
    *,
    clip: str = "",
    seconds: float = 0.0,
    line: int = 1,
    kind: int = 0,
    file: str = "",
) -> str:
    """one event as kploader writes it: pos:volume:sound:clip:seconds:line:kind:file"""
    return f"{g(pos)}:{g(vol)}:{quote(sound)}:{quote(clip)}:{g(seconds)}:{line}:{kind}:{quote(file)}"


def lay(
    name: str,
    *,
    control: int = 1,
    trigger: int = 0,
    enter: int = 0,
    frames_: str = "-",
    io: str = "0.1,0.1,0",
    curve: int = 0,
    mx: int = 4,
    mask: str = "1",
    off: str = "0,0,0",
    ang: str = "0,0,0",
) -> str:
    """one layer as kploader writes it"""
    return f"{name}:1:{control}:{off}:{ang}:{trigger}:{enter}:{frames_}:{io}:{curve}:{mx}:{mask}"


def shot(name: str, *, io: str = "0.02,0.1,0", **kw: object) -> str:
    """a shot layer with the shot's defaults (in 0.02 s, out 0.1 s, every state)"""
    kw.setdefault("mask", "ffffffff")
    return lay(name, control=2, io=io, **kw)  # type: ignore[arg-type]


def frames_text_cases() -> Iterator[Case]:
    """the item splitter, white space, line length, byte order marks and byte values (classes: items and comments,
    white space, line length and words, byte order marks, encodings in words)"""
    two = state("a", 0, 1) + ";" + state("b", 1, 1)
    yield frames(
        "frames.items.empty_items",
        "FRAMES-02",
        "items and comments: ;; is an empty item, and it counts as a line",
        "state a 0 1;;bogus\n",
        ferr(3, "unknown keyword 'bogus'"),
    )
    yield frames(
        "frames.items.comment_first",
        "FRAMES-02",
        "items and comments: a line that starts with # declares nothing",
        "# state a 0 1\nstate b 1 1\n",
        Ok({"states": state("b", 1, 1)}),
    )
    yield frames(
        "frames.items.comment_hides_semicolon",
        "FRAMES-02",
        "items and comments: a ; inside a # comment does not end the item",
        "state a 0 1 # note ; bogus\nstate b 1 1\n",
        Ok({"states": two}),
    )
    yield frames(
        "frames.items.comment_past_511",
        "FRAMES-02",
        "items and comments: a # past column 511 still makes a later ; part of the comment",
        "state a 0 1" + " " * 600 + "# x;bogus\nstate b 1 1\n",
        Ok({"states": two}),
    )
    yield frames(
        "frames.items.semicolon_past_511",
        "FRAMES-02",
        "items and comments: a ; past column 511 and no # ends the item",
        "state a 0 1" + " " * 600 + ";bogus\n",
        ferr(2, "unknown keyword 'bogus'"),
    )
    for label, sep, why in (
        ("vtab", "\v", "unknown keyword 'state a'"),
        ("formfeed", "\f", "unknown keyword 'state a'"),
        ("nbsp_latin1", "\xa0", "unknown keyword 'state a'"),
        ("nbsp_utf8", "\xc2\xa0", "unknown keyword 'state  a'"),
    ):
        yield frames(
            f"frames.white.{label}",
            "FRAMES-04",
            f"white space: {label} is part of the word, not a separator",
            f"state{sep}a 0 1\n",
            ferr(1, why),
        )
    yield frames(
        "frames.white.vtab_in_name",
        "FRAMES-04",
        "white space: a vertical tab inside a state name is kept",
        "state a\vb 0 1\n",
        Ok({"states": state("a\vb", 0, 1)}),
    )
    yield frames(
        "frames.white.cr_separates",
        "FRAMES-04",
        "white space: a CR between words separates them",
        "state\ra\r0\r1\n",
        Ok({"states": state("a", 0, 1)}),
    )
    fill = " " * (511 - len("state a 0 1") - len("loop"))
    yield frames(
        "frames.length.line_511",
        "FRAMES-04",
        "line length: a line of 511 characters is read whole",
        "state a 0 1" + fill + "loop\n",
        Ok({"states": state("a", 0, 1, 1)}),
    )
    yield frames(
        "frames.length.line_512",
        "FRAMES-04",
        "line length: the 512th character is cut (loop is read as loo)",
        "state a 0 1" + fill + " loop\n",
        ferr(1, "state 'a': unexpected 'loo'"),
    )
    yield frames(
        "frames.length.number_cut",
        "FRAMES-04",
        "line length: a number cut at column 511 is the shorter number",
        "state a 0" + " " * 501 + "12\n",
        Ok({"states": state("a", 0, 1)}),
    )
    words64 = "state a 0 1 " + " ".join(["loop"] * 60)
    yield frames(
        "frames.length.word_65_past_cut",
        "FRAMES-04",
        "line length: a 65th word past column 511 is cut, not counted",
        words64 + " " * 300 + "loop\n",
        Ok({"states": state("a", 0, 1, 1)}),
    )
    yield frames(
        "frames.bom.alone",
        "FRAMES-03",
        "byte order marks: the BOM alone declares nothing",
        "\xef\xbb\xbf",
        NOTHING,
    )
    yield frames(
        "frames.bom.two_bytes",
        "FRAMES-03",
        "byte order marks: its first two bytes only are a word",
        "\xef\xbb",
        ferr(1, "unknown keyword '  '"),
    )
    yield frames(
        "frames.bom.twice",
        "FRAMES-03",
        "byte order marks: only one BOM is skipped",
        "\xef\xbb\xbf\xef\xbb\xbfstate a 0 1\n",
        ferr(1, "unknown keyword '   state'"),
    )
    yield frames(
        "frames.bom.after_blank_line",
        "FRAMES-03",
        "byte order marks: a BOM after the first byte is part of the word",
        "\n\xef\xbb\xbfstate a 0 1\n",
        ferr(2, "unknown keyword '   state'"),
    )
    yield frames(
        "frames.bom.utf16_le",
        "FRAMES-03",
        "byte order marks: a UTF-16 LE file ends at its first NUL, after one character",
        "\xff\xfes\0t\0a\0t\0e\0",
        ferr(1, "unknown keyword '  s'"),
    )
    yield frames(
        "frames.bom.utf16_be",
        "FRAMES-03",
        "byte order marks: a UTF-16 BE file ends at its first NUL, after the BOM",
        "\xfe\xff\0s\0t",
        ferr(1, "unknown keyword '  '"),
    )
    yield frames(
        "frames.bytes.name_latin1",
        "FRAMES-04",
        "encodings in words: a Latin-1 byte in a state name is kept",
        "state caf\xe9 0 1\n",
        Ok({"states": state("caf\xe9", 0, 1)}),
    )
    yield frames(
        "frames.bytes.name_utf8",
        "FRAMES-04",
        "encodings in words: UTF-8 bytes in a state name are kept as bytes",
        "state caf\xc3\xa9 0 1\n",
        Ok({"states": state("caf\xc3\xa9", 0, 1)}),
    )
    yield frames(
        "frames.bytes.keyword",
        "FRAMES-05",
        "encodings in words: a byte above 127 in a keyword is an unknown keyword",
        "st\xe9te a 0 1\n",
        ferr(1, "unknown keyword 'st te'"),
    )
    yield frames(
        "frames.bytes.sound_utf8",
        "FRAMES-23",
        "encodings in words: UTF-8 bytes in a sound name are not a sound name",
        "event frame 1 sound gen/\xc3\xa9.wav\n",
        Refuse(r"^sidecar line 1: event: '.*' is not a sound name"),
        n=5,
    )


def frames_number_cases() -> Iterator[Case]:
    """state numbers, and the numbers of blend lines (classes: state numbers, blend)"""
    for label, text, why in (
        ("exp", "state a 1e2 1", "state 'a': FIRST and COUNT must be numbers"),
        ("last_plus_one", "state a 7 2", "state 'a': frames 7 + 2 do not fit the model's 8 frames"),
        ("first_n", "state a 8 1", "state 'a': frames 8 + 1 do not fit the model's 8 frames"),
        ("first_negative", "state a -1 2", "state 'a': frames -1 + 2 do not fit the model's 8 frames"),
        ("count_zero", "state a 0 0", "state 'a': frames 0 + 0 do not fit the model's 8 frames"),
        ("first_long_max", "state a 2147483647 1", "state 'a': frames 2147483647 + 1 do not fit the model's 8 frames"),
        ("count_long_max", "state a 0 2147483647", "state 'a': frames 0 + 2147483647 do not fit the model's 8 frames"),
    ):
        yield frames(f"frames.number.{label}", "FRAMES-06", f"state numbers: {text}", text + "\n", ferr(1, why))
    yield frames(
        "frames.number.count_rest",
        "FRAMES-06",
        "state numbers: COUNT up to the end of the model",
        "state a 5 3\n",
        Ok({"states": state("a", 5, 3)}),
    )
    yield frames(
        "frames.number.last_frame_of_one",
        "FRAMES-06",
        "state numbers: a model of one frame, FIRST 0 COUNT 1",
        "state a 0 1\n",
        Ok({"states": state("a", 0, 1)}),
        n=1,
    )
    base = "state a 0 1\nstate b 1 1\n"
    yield frames(
        "frames.blend.state_case",
        "FRAMES-13",
        "blend: state names in another case are found",
        base + "blend A B 1\n",
        Ok({"blends": blend(0, 1, 1)}),
    )
    yield frames(
        "frames.blend.star_named",
        "FRAMES-13",
        "blend: * for the first and for the second state",
        base + "blend * b 1\nblend a * 1\n",
        Ok({"blends": blend(-1, 1, 1) + ";" + blend(0, -1, 1)}),
    )
    yield frames(
        "frames.blend.seconds_10",
        "FRAMES-13",
        "blend: 10 seconds, and 1e1",
        base + "blend a b 10\nblend b a 1e1\n",
        Ok({"blends": blend(0, 1, 10) + ";" + blend(1, 0, 10)}),
    )
    yield frames(
        "frames.blend.seconds_negative_zero",
        "FRAMES-13",
        "blend: -0 seconds is accepted",
        base + "blend a b -0\n",
        Ok({"blends": blend(0, 1, -0.0)}),
    )
    yield frames(
        "frames.blend.seconds_over_by_a_little",
        "FRAMES-13",
        "blend: 10.0001 seconds",
        base + "blend a b 10.0001\n",
        ferr(3, "blend: '10.0001' is not a time between 0 and 10 seconds"),
    )
    yield frames(
        "frames.blend.curve_capitals",
        "FRAMES-13",
        "blend: SMOOTH in capitals",
        base + "blend a b 1 SMOOTH\n",
        Ok({"blends": blend(0, 1, 1, 1)}),
    )


def frames_auto_pin_cases() -> Iterator[Case]:
    """`states auto`'s grouping and naming (class: states auto grouping)"""

    def auto(name: str, doc: str, names: Sequence[str], want: Ok | Refuse, text: str = "states auto\n") -> Case:
        return frames(
            f"frames.auto.{name}", "FRAMES-11", f"states auto grouping: {doc}", text, want, n=len(names), names=names
        )

    yield auto(
        "third_base",
        "a base that comes back twice gets ~2 and ~3",
        ["a1", "b1", "a2", "c1", "a3"],
        Ok(
            {
                "states": ";".join(
                    (state("a", 0, 1), state("b", 1, 1), state("a~2", 2, 1), state("c", 3, 1), state("a~3", 4, 1))
                )
            }
        ),
    )
    yield auto(
        "case_differs",
        "runs that differ only in case are two runs, the second renamed",
        ["Run01", "run02"],
        Ok({"states": state("Run", 0, 1) + ";" + state("run~2", 1, 1)}),
    )
    yield auto(
        "declared_cuts_run",
        "a frame in a declared state cuts a run",
        ["a1", "a2", "a3"],
        Ok({"states": ";".join((state("mid", 1, 1), state("a", 0, 1), state("a~2", 2, 1)))}),
        "state mid 1 1\nstates auto\n",
    )
    yield auto(
        "strip_trailing",
        "a trailing _ and space are taken off the name",
        ["walk_ 1"],
        Ok({"states": state("walk", 0, 1)}),
    )
    yield auto("empty_after_strip", "a name with nothing left is state", ["_1"], Ok({"states": state("state", 0, 1)}))
    yield auto(
        "odd_bytes",
        "a comma, # ; * space and tab in a name become _",
        ["a,b#c*d;e\tf g1"],
        Ok({"states": state("a_b_c_d_e_f_g", 0, 1)}),
    )
    yield auto("control_byte", "a control byte becomes _", ["x\x01y1"], Ok({"states": state("x_y", 0, 1)}))
    yield auto("high_bytes", "a byte above 127 is kept", ["caf\xe91"], Ok({"states": state("caf\xe9", 0, 1)}))
    runs = [chr(97 + i // 26) + chr(97 + i % 26) + "1" for i in range(128)]
    yield auto("runs_128", "128 runs make 128 states", runs, Ok({"declared": "1"}))
    yield auto(
        "none_left",
        "every frame in a declared state: no run",
        ["a1", "a2"],
        ferr(2, "'states auto' found no frame names to group"),
        "state all 0 2\nstates auto\n",
    )
    yield auto(
        "twice",
        "a second states auto finds no frame left",
        ["a1", "a2"],
        ferr(2, "'states auto' found no frame names to group"),
        "states auto\nstates auto\n",
    )


def frames_layer_pin_cases() -> Iterator[Case]:
    """hold lists, shot triggers and layer options (classes: hold, shot triggers, layer options)"""
    base = "state a 0 2\nstate b 2 2\n"
    base2 = "state a 0 1\nstate bbbb 1 1\n"
    yield frames(
        "frames.hold.two_states",
        "FRAMES-17",
        "hold: a list of two states",
        base + "layer k rigid hold a,b\n",
        Ok({"layers": lay("k", mask="3")}),
    )
    yield frames(
        "frames.hold.list_255",
        "FRAMES-17",
        "hold: a list of 255 characters is read whole",
        base2 + "layer k rigid hold " + ",".join(["a"] * 128) + "\n",
        Ok({"layers": lay("k")}),
    )
    yield frames(
        "frames.hold.list_cut_silently",
        "FRAMES-17",
        "hold: a list is cut at 255 characters, and the names after the cut are not read",
        base2 + "layer k rigid hold " + ",".join(["a"] * 128) + ",bbbb\n",
        Ok({"layers": lay("k")}),
    )
    yield frames(
        "frames.hold.list_cut_name",
        "FRAMES-17",
        "hold: a name cut by the 255 characters is looked up as cut",
        base2 + "layer k rigid hold " + "a," * 126 + "bbbb\n",
        ferr(3, "layer 'k': unknown state 'bbb'"),
    )
    yield frames(
        "frames.hold.unknown_name_63",
        "FRAMES-17",
        "hold: an unknown name of 70 characters is shown cut at 63",
        base + "layer k rigid hold " + "z" * 70 + "\n",
        ferr(3, "layer 'k': unknown state '" + "z" * 63 + "'"),
    )
    yield frames(
        "frames.shot.frame_then_option",
        "FRAMES-18",
        "shot triggers: a word that is not an integer ends the frame list and is read as an option",
        base + "layer k rigid shot frame 0 1 in 0.5\n",
        Ok({"layers": shot("k", trigger=2, frames_="0,1", io="0.5,0.1,0")}),
        n=4,
    )
    yield frames(
        "frames.shot.frame_hex_option",
        "FRAMES-18",
        "shot triggers: 0x2 is not an integer here, so it is read as an option",
        base + "layer k rigid shot frame 1 0x2\n",
        ferr(3, "layer 'k': unexpected '0x2'"),
        n=4,
    )
    yield frames(
        "frames.shot.enter_missing",
        "FRAMES-18",
        "shot triggers: enter with no state",
        base + "layer k rigid shot enter\n",
        ferr(3, "layer 'k': enter needs a known state"),
    )
    yield frames(
        "frames.opts.hold_in_out_zero",
        "FRAMES-19",
        "layer options: a hold with in and out 0 is accepted",
        base + "layer k rigid hold a in 0 out 0\n",
        Ok({"layers": lay("k", io="0,0,0")}),
    )
    yield frames(
        "frames.opts.in_out_ten",
        "FRAMES-19",
        "layer options: in and out at 10",
        base + "layer k rigid hold a in 10 out 10\n",
        Ok({"layers": lay("k", io="10,10,0")}),
    )
    yield frames(
        "frames.opts.in_over",
        "FRAMES-19",
        "layer options: in 10.1",
        base + "layer k rigid hold a in 10.1\n",
        ferr(3, "layer 'k': in needs seconds between 0 and 10"),
    )
    yield frames(
        "frames.opts.out_word",
        "FRAMES-19",
        "layer options: out with a word",
        base + "layer k rigid hold a out soon\n",
        ferr(3, "layer 'k': out needs seconds between 0 and 10"),
    )
    yield frames(
        "frames.opts.jitter_ends",
        "FRAMES-19",
        "layer options: jitter 0 and 1 on shots",
        base + "layer k rigid shot enter b jitter 0\nlayer j rigid shot enter b jitter 1\n",
        Ok(
            {
                "layers": shot("k", trigger=1, enter=1, io="0.02,0.1,0")
                + ";"
                + shot("j", trigger=1, enter=1, io="0.02,0.1,1")
            }
        ),
    )
    yield frames(
        "frames.opts.jitter_over",
        "FRAMES-19",
        "layer options: jitter 1.1",
        base + "layer k rigid shot enter b jitter 1.1\n",
        ferr(3, "layer 'k': jitter needs a number between 0 and 1"),
    )
    yield frames(
        "frames.opts.max_ends",
        "FRAMES-19",
        "layer options: max 1 and 8 on shots",
        base + "layer k rigid shot enter b max 1\nlayer j rigid shot enter b max 8\n",
        Ok({"layers": shot("k", trigger=1, enter=1, mx=1) + ";" + shot("j", trigger=1, enter=1, mx=8)}),
    )
    yield frames(
        "frames.opts.max_fraction",
        "FRAMES-19",
        "layer options: max 2.5 is not an integer",
        base + "layer k rigid shot enter b max 2.5\n",
        ferr(3, "layer 'k': max needs a number between 1 and 8"),
    )
    yield frames(
        "frames.opts.repeats_last_wins",
        "FRAMES-19",
        "layer options: repeated options, the last one wins",
        base + "layer k rigid hold a in 0.5 in 0.7 linear smooth\n",
        Ok({"layers": lay("k", io="0.7,0.1,0", curve=1)}),
    )
    yield frames(
        "frames.opts.while_replaces_mask",
        "FRAMES-19",
        "layer options: while replaces the mask of every state",
        base + "layer k rigid shot enter b while a\n",
        Ok({"layers": shot("k", trigger=1, enter=1, mask="1")}),
    )


def frames_event_pin_cases() -> Iterator[Case]:
    """events: head, position, clip, tail, sound names, eject (classes: event head, event frame position, event clip, event
    tail, sound name rule, eject events)"""
    for label, text, why in (
        ("bare", "event", "expected 'event frame POS"),
        ("frame_only", "event frame", "expected 'event frame POS"),
        ("clip_one", "event clip fire", "expected 'event frame POS"),
        ("clip_no_sound", "event clip fire 0.5", "event: expected 'sound NAME' after the position"),
        ("frame_no_sound", "event frame 1", "event: expected 'sound NAME' after the position"),
    ):
        yield frames(
            f"frames.event.few_{label}",
            "FRAMES-20",
            f"event head: {text}",
            text + "\n",
            Refuse(r"^sidecar line 1: " + re.escape(why)),
            n=5,
        )
    yield frames(
        "frames.event.capitals",
        "FRAMES-20",
        "event head: EVENT FRAME and SOUND in capitals",
        "EVENT FRAME 1 SOUND gen/a.wav\n",
        Ok({"events": ev(1, 1, "gen/a.wav")}),
        n=5,
    )
    for label, pos, want in (
        ("zero", "0", 0.0),
        ("two", "2", 2.0),
        ("fraction", "2.5", 2.5),
        ("almost_n", "4.999", 4.999),
        ("negative_zero", "-0", -0.0),
        ("hex_float", "0x1p1", 2.0),
        ("rounds_to_n", "4.99999999", 5.0),
    ):
        yield frames(
            f"frames.event.pos_{label}",
            "FRAMES-20",
            f"event frame position: {pos}",
            f"event frame {pos} sound gen/a.wav\n",
            Ok({"events": ev(want, 1, "gen/a.wav")}),
            n=5,
        )
    yield frames(
        "frames.event.pos_inf",
        "FRAMES-20",
        "event frame position: inf is outside the model",
        "event frame inf sound gen/a.wav\n",
        ferr(1, "event frame: position inf is outside the model's 5 frames (0 to below 5)"),
        n=5,
    )
    yield frames(
        "frames.event.clip_name_31",
        "FRAMES-21",
        "event clip: a clip name of 31 characters, the position left for the loader",
        "event clip " + "c" * 31 + " 0.25 sound gen/a.wav\n",
        Ok({"events": ev(-1, 1, "gen/a.wav", clip="c" * 31, seconds=0.25)}),
    )
    yield frames(
        "frames.event.clip_seconds_over",
        "FRAMES-21",
        "event clip: 3600.1 seconds",
        "event clip fire 3600.1 sound gen/a.wav\n",
        ferr(1, "event clip: '3600.1' is not a time in seconds (0 or more)"),
    )
    for label, vol, want in (
        ("min", "-60", 10 ** (-60 / 20)),
        ("max", "6", 10 ** (6 / 20)),
        ("zero", "0", 1.0),
        ("negative_zero", "-0", 1.0),
    ):
        yield frames(
            f"frames.event.volume_{label}",
            "FRAMES-20",
            f"event tail: volume {vol}",
            f"event frame 1 sound gen/a.wav volume {vol}\n",
            Ok({"events": ev(1, want, "gen/a.wav")}),
            n=5,
        )
    for label, vol in (("under", "-60.1"), ("over", "6.1"), ("nan", "nan")):
        yield frames(
            f"frames.event.volume_{label}",
            "FRAMES-20",
            f"event tail: volume {vol}",
            f"event frame 1 sound gen/a.wav volume {vol}\n",
            ferr(1, f"event: '{vol}' is not a volume between -60 and 6 dB"),
            n=5,
        )
    n63 = "gen/" + "m" * 55 + ".wav"
    yield frames(
        "frames.sound.name_63_present",
        "FRAMES-23",
        "sound name rule: a name of 63 bytes that is there",
        f"event frame 1 sound {n63}\n",
        Ok({"events": ev(1, 1, n63)}),
        n=5,
        sounds=("sound/" + n63,),
    )
    for label, name_ in (
        ("question", "gen/a?.wav"),
        ("less", "gen/a<.wav"),
        ("greater", "gen/a>.wav"),
        ("bar", "gen/a|.wav"),
        ("control", "gen/a\x01.wav"),
        ("bare_ogg", ".ogg"),
    ):
        yield frames(
            f"frames.sound.bad_{label}",
            "FRAMES-23",
            f"sound name rule: {name_!r} is not a sound name",
            f"event frame 1 sound {name_}\n",
            Refuse(r"^sidecar line 1: event: '.*' is not a sound name"),
            n=5,
        )
    yield frames(
        "frames.sound.name_five_bytes",
        "FRAMES-23",
        "sound name rule: a.wav, five bytes",
        "event frame 1 sound a.wav\n",
        Ok({"events": ev(1, 1, "a.wav")}),
        n=5,
        sounds=("sound/a.wav",),
    )
    yield frames(
        "frames.eject.clip",
        "FRAMES-22",
        "eject events: an eject event written against a clip",
        "event clip fire 0.5 eject\n",
        Ok({"events": ev(-1, 0, "", clip="fire", seconds=0.5, kind=1)}),
    )
    use_ej = {
        "frames_use/ej1.frames": "event frame 3 eject\nuse frames_use/ej2.frames\nevent frame 4 eject\n",
        "frames_use/ej2.frames": "event frame 5 eject\n",
    }
    yield frames(
        "frames.eject.file_recorded",
        "FRAMES-22",
        "eject events: the file an eject line is written in is recorded, and restored after a used file (nested two deep)",
        "event frame 1 eject\nuse frames_use/ej1.frames\nevent frame 2 eject\n",
        Ok(
            {
                "events": ";".join(
                    (
                        ev(1, 0, "", kind=1, line=1),
                        ev(3, 0, "", kind=1, line=1, file="frames_use/ej1.frames"),
                        ev(5, 0, "", kind=1, line=1, file="frames_use/ej2.frames"),
                        ev(4, 0, "", kind=1, line=3, file="frames_use/ej1.frames"),
                        ev(2, 0, "", kind=1, line=3),
                    )
                )
            }
        ),
        use=use_ej,
    )
    yield frames(
        "frames.mute.two_words",
        "FRAMES-24",
        "mute: mute sound with no name",
        "event frame 1 sound gen/a.wav\nmute sound\n",
        ferr(2, "expected 'mute sound NAME'"),
        n=5,
    )
    yield frames(
        "frames.mute.four_words",
        "FRAMES-24",
        "mute: mute sound with two names",
        "event frame 1 sound gen/a.wav\nmute sound gen/b.wav gen/c.wav\n",
        ferr(2, "expected 'mute sound NAME'"),
        n=5,
    )
    yield frames(
        "frames.mute.not_sound",
        "FRAMES-24",
        "mute: mute x y",
        "event frame 1 sound gen/a.wav\nmute x y\n",
        ferr(2, "expected 'mute sound NAME'"),
        n=5,
    )
    yield frames(
        "frames.mute.first_line_named",
        "FRAMES-24",
        "mute: with no sound event the message names the first mute line",
        "# a\n\nmute sound gen/b.wav\nmute sound gen/c.wav\n",
        Refuse(r"^sidecar line 3: 'mute sound' needs at least one 'event'"),
        n=5,
    )
    yield frames(
        "frames.mute.before_event",
        "FRAMES-24",
        "mute: a mute line before its event is accepted",
        "mute sound gen/b.wav\nevent frame 1 sound gen/a.wav\n",
        Ok({"mutes": "gen/b.wav"}),
        n=5,
    )


def frames_use_pin_cases() -> Iterator[Case]:
    """used files (class: use)"""
    big, over = "frames_use/big.frames", "frames_use/over.frames"
    yield frames(
        "frames.use.file_65536",
        "FRAMES-25",
        "use: a used file of 65536 bytes is read",
        f"use {big}\nstate a 0 1\n",
        Ok({"states": state("a", 0, 1)}),
        use={big: "# " + "x" * 65533 + "\n"},
    )
    yield frames(
        "frames.use.file_65537",
        "FRAMES-25",
        "use: a used file of 65537 bytes is not read",
        f"use {over}\nstate a 0 1\n",
        ferr(1, f"cannot read '{over}'"),
        use={over: "# " + "x" * 65534 + "\n"},
    )
    yield frames(
        "frames.use.empty_file",
        "FRAMES-25",
        "use: an empty used file still makes a declaration",
        "use frames_use/none.frames\n",
        Ok({"declared": "1", "states": "-"}),
        use={"frames_use/none.frames": ""},
    )
    long_path = f"{'p' * 40}/{'q' * 16}.frames"
    yield frames(
        "frames.use.path_64",
        "FRAMES-25",
        "use: a path of 64 characters is refused before it is read",
        f"use {long_path}\n",
        ferr(1, "use: the path is 64 characters or more"),
        use={long_path: "state a 0 1\n"},
    )


def frames_order_cases() -> Iterator[Case]:
    """the refusal order: a missing sound stops the parse where it is checked, before any later error, and the first
    refusal in the text is the one given (class: the refusal order). The sounds are the case folder's (sidecar.fixtures)."""

    def order(name: str, doc: str, text: str, want: Refuse, **kw: object) -> Case:
        return frames(f"frames.order.{name}", "FRAMES-28", f"refusal order: {doc}", text, want, n=5, **kw)  # type: ignore[arg-type]

    def uses(label: str) -> str:
        return f"frames_use/{label}.frames"

    yield order(
        "missing_then_syntax",
        "a missing sound before a later syntax error",
        "event frame 1 sound gen/zzz.wav\nbogus\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "syntax_then_missing",
        "a syntax error before a later missing sound",
        "bogus\nevent frame 1 sound gen/zzz.wav\n",
        ferr(1, "unknown keyword 'bogus'"),
    )
    yield order(
        "missing_with_bad_volume",
        "a missing sound on the line of a bad volume: the sound is checked first",
        "event frame 1 sound gen/zzz.wav volume 99\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "present_with_bad_volume",
        "a sound that is there and a bad volume: the volume is refused",
        "event frame 1 sound gen/a.wav volume 99\n",
        ferr(1, "event: '99' is not a volume between -60 and 6 dB"),
    )
    yield order(
        "not_a_name_before_missing",
        "a name that fails the rule is refused as a name, before the file is looked for",
        "event frame 1 sound ../zzz.wav\n",
        Refuse(r"^sidecar line 1: event: '\.\./zzz\.wav' is not a sound name"),
    )
    yield order(
        "in_used_file",
        "a missing sound in a used file carries that file's name",
        f"use {uses('m1')}\nbogus\n",
        Refuse(r"^" + re.escape(uses("m1")) + r" line 1: event: sound/gen/zzz\.wav does not exist"),
        use={uses("m1"): "event frame 1 sound gen/zzz.wav\n"},
    )
    yield order(
        "used_file_later",
        "a missing sound in a used file read after a missing sound of the text: the text's",
        f"event frame 1 sound gen/zzz.wav\nuse {uses('m2')}\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
        use={uses("m2"): "event frame 1 sound gen/yyy.wav\n"},
    )
    yield order(
        "used_file_error_first",
        "a syntax error in a used file before a missing sound of the text",
        f"use {uses('m3')}\nevent frame 1 sound gen/zzz.wav\n",
        Refuse(r"^" + re.escape(uses("m3")) + r" line 1: unknown keyword 'bogus'"),
        use={uses("m3"): "bogus\n"},
    )
    yield order(
        "lone_mute",
        "a lone mute of a missing sound: the sound is missing, before the rule that a mute needs an event",
        "mute sound gen/zzz.wav\n",
        ferr(1, "mute sound: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "mute_present_no_event",
        "a lone mute of a sound that is there: the rule that a mute needs an event",
        "mute sound gen/a.wav\n",
        Refuse(r"^sidecar line 1: 'mute sound' needs at least one 'event'"),
    )
    yield order(
        "two_missing",
        "two missing sounds: the first",
        "event frame 1 sound gen/zzz.wav\nevent frame 1 sound gen/yyy.wav\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "second_missing",
        "a present sound, then a missing one, then a syntax error",
        "event frame 1 sound gen/a.wav\nevent frame 2 sound gen/yyy.wav\nbogus\n",
        ferr(2, "event: sound/gen/yyy.wav does not exist"),
    )
    yield order(
        "mute_missing_after_event",
        "a mute of a missing sound after a present event and before a later error",
        "event frame 1 sound gen/a.wav\nmute sound gen/zzz.wav\nbogus\n",
        ferr(2, "mute sound: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "ogg_beside_wav_then_error",
        "a .wav name with only the .ogg there is present: the later syntax error is the refusal",
        "event frame 1 sound gen/only.wav\nbogus\n",
        ferr(2, "unknown keyword 'bogus'"),
    )
    yield order(
        "neither_wav_nor_ogg",
        "a .wav name with neither file there is missing",
        "event frame 1 sound gen/nothing.wav\nbogus\n",
        ferr(1, "event: sound/gen/nothing.wav does not exist"),
    )
    yield order(
        "all_present_then_error",
        "every sound present and a syntax error",
        "event frame 1 sound gen/a.wav\nmute sound gen/b.wav\nbogus\n",
        ferr(3, "unknown keyword 'bogus'"),
    )
    yield order(
        "eject_then_missing",
        "an eject event does not look for a sound: the missing sound after it is refused",
        "event frame 1 eject\nevent frame 1 sound gen/zzz.wav\n",
        ferr(2, "event: sound/gen/zzz.wav does not exist"),
    )
    yield order(
        "missing_before_use_error",
        "a missing sound before a use line that cannot be read",
        "event frame 1 sound gen/zzz.wav\nuse frames_use/gone.frames\n",
        ferr(1, "event: sound/gen/zzz.wav does not exist"),
        use={uses("m4"): ""},
    )
    long_name = "gen/" + "z" * 55 + ".wav"
    yield order(
        "long_name_message",
        "a missing sound of 63 bytes: the message is whole",
        f"event frame 1 sound {long_name}\n",
        ferr(1, f"event: sound/{long_name} does not exist"),
    )
    yield order(
        "wav_count_before_missing",
        "the 65th event is refused for its count before its sound is looked for",
        "".join("event frame 0 sound gen/a.wav\n" for _ in range(64)) + "event frame 0 sound gen/zzz.wav\n",
        ferr(65, "more than 64 events"),
    )


def frames_cases() -> Iterator[Case]:
    yield from frames_basic_cases()
    yield from frames_state_cases()
    yield from frames_auto_cases()
    yield from frames_blend_cases()
    yield from frames_layer_cases()
    yield from frames_event_cases()
    yield from frames_use_cases()
    yield from frames_text_cases()
    yield from frames_number_cases()
    yield from frames_auto_pin_cases()
    yield from frames_layer_pin_cases()
    yield from frames_event_pin_cases()
    yield from frames_use_pin_cases()
    yield from frames_order_cases()


BASE = "model = models/gen/m.md2\nport = 1, 2, 3\n"


def eject(
    name: str,
    part: str,
    doc: str,
    text: str,
    *,
    ret: int = 0,
    found: Sequence[Found] = (),
    files: bool = False,
    **fields: str,
) -> Case:
    """a .eject text and what CAS_Parse returns and reports (and, with files, CAS_CheckFiles); fields: parsed values"""
    want = {"ret": str(ret), "findings": findings(found), **fields}
    return Case(
        name,
        part,
        doc,
        text.encode("latin-1"),
        Ok(want),
        "n/a",
        loader="eject",
        folder="models/gen",
        ext="eject",
        args={"files": "1" if files else "0"},
    )


def fe(line: int, text: str) -> Found:
    return Found(line, text, 0)


def eject_shape_cases() -> Iterator[Case]:
    yield eject(
        "eject.shape.minimal",
        "EJECT-20",
        "model and port only: the defaults",
        BASE,
        model="models/gen/m.md2",
        port="1,2,3",
        speed="160,25",
        yaw="-130,12",
        pitch="14,8",
        spin="7200,1500;0,400;900,600",
        inherit="1",
        gravity="0.4",
        restitution="0.45",
        friction="0.35",
        scatter="0.25",
        radius="0.4",
        life="8",
        fade="1",
        max="32",
        soundspeed="25,200",
        soundvolume="0",
        soundbounces="4",
        hide="%",
    )
    yield eject(
        "eject.shape.empty",
        "EJECT-01",
        "an empty file: both required keys are missing",
        "",
        ret=2,
        found=[
            Found(0, "'model' is missing (the casing's model)", 0),
            Found(0, "'port' is missing (the ejection port in the weapon's model space)", 0),
        ],
    )
    yield eject(
        "eject.shape.comments_blanks",
        "EJECT-03",
        "comments, blanks, tabs, CRLF",
        "# c\r\n\r\n\tmodel\t=\tmodels/gen/m.md2 # x\r\nport = 1,2,3\r\n",
    )
    yield eject(
        "eject.shape.no_newline", "EJECT-04", "no newline at the end", "model = models/gen/m.md2\nport = 1, 2, 3"
    )
    yield eject("eject.shape.bom", "EJECT-04", "a BOM at the start", "\xef\xbb\xbf" + BASE)
    yield eject(
        "eject.shape.bom_later",
        "EJECT-04",
        "a BOM that is not at the start is key text",
        "# c\n\xef\xbb\xbfmodel = models/gen/m.md2\nport = 1, 2, 3\n",
        ret=2,
        found=[fe(2, "unknown key"), Found(0, "'model' is missing", 0)],
    )
    yield eject(
        "eject.shape.cr_only",
        "EJECT-04",
        "CR-only line ends: one line, the first = splits it",
        BASE.replace("\n", "\r"),
        ret=2,
        found=[fe(1, "'model': "), Found(0, "'port' is missing", 0)],
    )
    yield eject(
        "eject.shape.comment_cuts_value",
        "EJECT-03",
        "a # cuts a value",
        "model = models/gen/m.md2\nport = 1, 2, 3\nlife = 5 # s\n",
        life="5",
    )
    yield eject(
        "eject.shape.comment_cuts_name",
        "EJECT-03",
        "a # inside a model name",
        "model = a#b.md2\nport = 1, 2, 3\n",
        ret=1,
        found=[fe(1, "'model': 'a' is not a model name")],
    )
    yield eject(
        "eject.shape.line_512",
        "EJECT-05",
        "a line over 511 characters is cut",
        BASE + "life = 5" + " " * 600 + "0\n",
        life="5",
    )
    yield eject("eject.shape.lines_256", "EJECT-06", "256 lines", BASE + "# c\n" * 254, life="8")
    yield eject(
        "eject.shape.lines_257",
        "EJECT-06",
        "the 257th line",
        BASE + "# c\n" * 255,
        ret=1,
        found=[fe(257, "more than 256 lines")],
    )
    yield eject(
        "eject.shape.nul",
        "EJECT-07",
        "a zero byte in a line",
        BASE + "life = 5\0\n",
        ret=1,
        found=[fe(3, "a zero byte: not a text file")],
    )
    yield eject(
        "eject.shape.nul_ends_loop_whole_rules_run",
        "EJECT-07",
        "after a zero byte the loop ends and the whole-file rules still run",
        "model = models/gen/m.md2\n\0\n",
        ret=2,
        found=[fe(2, "a zero byte"), Found(0, "'port' is missing", 0)],
    )
    yield eject(
        "eject.shape.big",
        "EJECT-01",
        "a text of 65537 bytes",
        "# " + "x" * 65535 + "\n",
        ret=1,
        found=[Found(0, "larger than 64 KB (65538 bytes)", 0)],
    )
    yield eject("eject.shape.nearly_big", "EJECT-01", "a text of 20000 bytes", BASE + ("# " + "x" * 60 + "\n") * 200)
    yield eject(
        "eject.key.unknown",
        "EJECT-08",
        "an unknown key",
        BASE + "bogus = 1\n",
        ret=1,
        found=[fe(3, "unknown key 'bogus'")],
    )
    yield eject(
        "eject.key.unknown_default_sound",
        "EJECT-08",
        "sound default is not a key",
        BASE + "sound default = a.wav\n",
        ret=1,
        found=[fe(3, "unknown key 'sound default'")],
    )
    yield eject(
        "eject.key.no_equals",
        "EJECT-08",
        "a line with no =",
        BASE + "life 5\n",
        ret=1,
        found=[fe(3, "expected 'key = value'")],
    )
    yield eject(
        "eject.key.block",
        "EJECT-08",
        "a line that ends in a colon",
        BASE + "layer a:\n",
        ret=1,
        found=[fe(3, "a block line: an .eject file has no blocks, only 'key = value' lines")],
    )
    yield eject(
        "eject.key.empty", "EJECT-08", "no key before the =", BASE + "= 5\n", ret=1, found=[fe(3, "unknown key ''")]
    )
    yield eject(
        "eject.key.case_spaces",
        "EJECT-08",
        "a key in capitals with runs of spaces",
        BASE + "Spin   YAW = 1\n",
        spin="7200,1500;1,0;900,600",
    )
    yield eject(
        "eject.key.no_value",
        "EJECT-09",
        "a key with no value",
        BASE + "life =\n",
        ret=1,
        found=[fe(3, "'life': no value")],
    )
    yield eject(
        "eject.key.no_value_before_twice",
        "EJECT-09",
        "no value is said before written twice",
        BASE + "speed = 100\nspeed =\n",
        ret=1,
        found=[fe(4, "'speed': no value")],
        speed="100,0",
    )
    yield eject(
        "eject.key.twice",
        "EJECT-10",
        "a key twice",
        BASE + "life = 5\nlife = 6\n",
        ret=1,
        found=[fe(4, "'life' is written twice")],
    )
    yield eject(
        "eject.key.twice_after_failure",
        "EJECT-10",
        "a key whose first line failed may be written again",
        BASE + "life = 100\nlife = 6\n",
        ret=1,
        found=[fe(3, "'life': out of range")],
        life="6",
    )
    yield eject(
        "eject.key.sound_keys_distinct",
        "EJECT-10",
        "sound and sound wood are different keys",
        BASE + "sound = gen/a.wav\nsound wood = gen/b.wav\n",
    )


def eject_value_cases() -> Iterator[Case]:
    for label, text in (
        ("plain", "models/gen/m.md2"),
        ("mdx", "models/gen/m.mdx"),
        ("glb", "a/b.glb"),
        ("gltf", "a/b.gltf"),
        ("md3", "a/b.md3"),
        ("upper", "A/B.MD2"),
        ("space", "a b/c.md2"),
        ("len_63", "m" * 59 + ".md2"),
    ):
        yield eject(
            f"eject.model.{label}",
            "EJECT-11",
            f"the model {text!r}",
            f"model = {text}\nport = 1, 2, 3\n",
            model=quote(text),
        )
    for label, text in (
        ("len_64", "m" * 60 + ".md2"),
        ("sp2", "a/b.sp2"),
        ("png", "a/b.png"),
        ("backslash", "a\\b.md2"),
        ("colon", "a:b.md2"),
        ("dotdot", "../a.md2"),
        ("leading_slash", "/a.md2"),
        ("hash", "a#.md2"),
        ("star", "a*.md2"),
        ("del", "a\x7f.md2"),
        ("high", "a\xe9.md2"),
        ("none", "abc"),
    ):
        yield eject(
            f"eject.model.bad_{label}",
            "EJECT-11",
            f"the model {text!r}",
            f"model = {text}\nport = 1, 2, 3\n",
            ret=1,
            found=[fe(1, "'model': '")],
        )
    yield eject(
        "eject.model.comma",
        "EJECT-11",
        "a comma in model",
        "model = a.md2, b.md2\nport = 1, 2, 3\n",
        ret=1,
        found=[fe(1, "'model': expected one model name (a comma)")],
    )
    yield eject(
        "eject.hide.sp2",
        "EJECT-12",
        "hide model may be a sprite",
        BASE + "hide model = models/gen/m.sp2\n",
        hide="models/gen/m.sp2",
    )
    yield eject(
        "eject.hide.bad",
        "EJECT-12",
        "hide model of another kind",
        BASE + "hide model = a/b.png\n",
        ret=1,
        found=[fe(3, "'hide model': 'a/b.png' is not a model name")],
    )
    yield eject(
        "eject.hide.comma",
        "EJECT-12",
        "a comma in hide model",
        BASE + "hide model = a.md2, b.md2\n",
        ret=1,
        found=[fe(3, "'hide model': expected one model name (a comma)")],
    )
    yield eject(
        "eject.port.ok",
        "EJECT-13",
        "a port at the ends",
        "model = models/gen/m.md2\nport = -64, 64, 0\n",
        port="-64,64,0",
    )
    for label, text, why in (
        ("two", "port = 1, 2", "'port': expected three numbers X, Y, Z"),
        ("four", "port = 1, 2, 3, 4", "'port': expected three numbers X, Y, Z"),
        ("empty_item", "port = 1, , 3", "'port': expected three numbers X, Y, Z"),
        ("word", "port = 1, x, 3", "'port': not a number"),
        ("nan", "port = 1, nan, 3", "'port': not a number"),
        ("over", "port = 1, 2, 65", "'port': out of range"),
        ("under", "port = -65, 2, 3", "'port': out of range"),
        ("huge", "port = 1e9, 2, 3", "'port': not a number"),
    ):
        yield eject(
            f"eject.port.bad_{label}",
            "EJECT-13",
            text,
            f"model = models/gen/m.md2\n{text}\n",
            ret=1,
            found=[fe(2, why)],
        )
    dists = (
        ("yaw", -180, 180, 0, 60),
        ("pitch", -90, 90, 0, 30),
        ("spin pitch", -20000, 20000, 0, 20000),
        ("spin yaw", -20000, 20000, 0, 20000),
        ("spin roll", -20000, 20000, 0, 20000),
    )
    for k, mlo, mhi, slo, shi in dists:
        tag = k.replace(" ", "_")
        yield eject(
            f"eject.dist.{tag}_ok",
            "EJECT-14",
            f"{k}: a single value, both ends of the mean and of the deviation",
            BASE + f"{k} = {mhi}, {shi}\n",
        )
        yield eject(f"eject.dist.{tag}_low_mean", "EJECT-14", f"{k} at the lowest mean", BASE + f"{k} = {mlo}, {slo}\n")
        for label, text, why in (
            ("mean_over", f"{k} = {mhi + 1}", "out of range"),
            ("mean_under", f"{k} = {mlo - 1}", "out of range"),
            ("sd_over", f"{k} = 0, {shi + 1}", "out of range"),
            ("sd_negative", f"{k} = 0, -1", "out of range"),
            ("three", f"{k} = 1, 2, 3", "expected MEAN, SD or MEAN"),
            ("none_item", f"{k} = 1,", "expected MEAN, SD or MEAN"),
            ("word", f"{k} = fast", "not a number"),
            ("nan", f"{k} = nan", "not a number"),
        ):
            yield eject(
                f"eject.dist.{tag}_{label}", "EJECT-14", text, BASE + text + "\n", ret=1, found=[fe(3, f"'{k}': ")]
            )
    yield eject(
        "eject.speed.ok",
        "EJECT-15",
        "speeds at the ends of the 3 SD rule",
        BASE + "speed = 1910, 30\n",
        speed="1910,30",
    )
    for text in ("speed = 90, 30", "speed = 0, 0", "speed = 2000, 0", "speed = 1000"):
        yield eject(
            f"eject.speed.ok_{text.replace(' ', '').replace(',', '_').replace('=', '_')}",
            "EJECT-15",
            text,
            BASE + text + "\n",
        )
    yield eject(
        "eject.speed.below",
        "EJECT-15",
        "MEAN - 3 SD below 0",
        BASE + "speed = 0, 1\n",
        ret=1,
        found=[fe(3, "'speed': MEAN - 3 SD is -3: the draw would reach below 0")],
    )
    yield eject(
        "eject.speed.above",
        "EJECT-15",
        "MEAN + 3 SD above 2000",
        BASE + "speed = 2000, 1\n",
        ret=1,
        found=[fe(3, "'speed': MEAN + 3 SD is 2003: the draw would reach above 2000")],
    )
    for label, text, why in (
        ("over", "speed = 2001", "'speed': out of range"),
        ("negative", "speed = -1", "'speed': out of range"),
        ("sd_over", "speed = 1000, 2001", "'speed': out of range"),
        ("three", "speed = 1, 2, 3", "'speed': expected MEAN, SD or MEAN"),
        ("word", "speed = a", "'speed': not a number"),
    ):
        yield eject(f"eject.speed.bad_{label}", "EJECT-15", text, BASE + text + "\n", ret=1, found=[fe(3, why)])
    scalars = (
        ("inherit", 0, 1),
        ("gravity scale", 0, 4),
        ("restitution", 0, 0.95),
        ("friction", 0, 1),
        ("scatter", 0, 1),
        ("radius", 0.1, 4),
        ("life", 0.5, 60),
        ("fade", 0, 60),
        ("sound volume", -60, 6),
    )
    for k, lo, hi in scalars:
        tag = k.replace(" ", "_")
        ends = "life = 60\nfade = 60\n" if k == "fade" else f"{k} = {hi}\n"
        yield eject(f"eject.scalar.{tag}_ends", "EJECT-16", f"{k} at both ends", BASE + ends)
        if k not in ("fade", "life"):
            yield eject(f"eject.scalar.{tag}_low", "EJECT-16", f"{k} at its lowest", BASE + f"{k} = {lo}\n")
        yield eject(
            f"eject.scalar.{tag}_over",
            "EJECT-16",
            f"{k} above its range",
            BASE + f"{k} = {hi + 1}\n",
            ret=1,
            found=[fe(3, f"'{k}': out of range")],
        )
        yield eject(
            f"eject.scalar.{tag}_two",
            "EJECT-16",
            f"{k} with two values",
            BASE + f"{k} = 1, 2\n",
            ret=1,
            found=[fe(3, f"'{k}': expected one value")],
        )
        yield eject(
            f"eject.scalar.{tag}_word",
            "EJECT-16",
            f"{k} that is not a number",
            BASE + f"{k} = lots\n",
            ret=1,
            found=[fe(3, f"'{k}': not a number")],
        )
    for label, text in (
        ("under", "inherit = -0.1"),
        ("radius_under", "radius = 0.05"),
        ("life_under", "life = 0.4"),
        ("restitution_over", "restitution = 0.96"),
    ):
        yield eject(f"eject.scalar.below_{label}", "EJECT-16", text, BASE + text + "\n", ret=1, found=[fe(3, "'")])
    yield eject(
        "eject.scalar.hex_and_exponent",
        "EJECT-16",
        "a number in hex or with an exponent (the C library's strtod decides about hex)",
        BASE + "life = 1e1\n",
        life="10",
    )
    yield eject(
        "eject.scalar.huge",
        "EJECT-16",
        "a value of 1e9 or more is not a number",
        BASE + "life = 1e9\n",
        ret=1,
        found=[fe(3, "'life': not a number")],
    )
    for k, lo, hi in (("max", 1, 64), ("sound bounces", 1, 16)):
        tag = k.replace(" ", "_")
        ends = f"{k} = {lo}\n"
        if k == "max":
            yield eject(f"eject.whole.{tag}_ends", "EJECT-17", f"{k} at both ends", BASE + ends, max=str(lo))
        else:
            yield eject(f"eject.whole.{tag}_ends", "EJECT-17", f"{k} at both ends", BASE + ends, soundbounces=str(lo))
        yield eject(
            f"eject.whole.{tag}_high", "EJECT-17", f"{k} at its highest, written 2.0 style", BASE + f"{k} = {hi}.0\n"
        )
        for label, v in (("zero", "0"), ("over", str(hi + 1)), ("fraction", "2.5")):
            yield eject(
                f"eject.whole.{tag}_{label}",
                "EJECT-17",
                f"{k} = {v}",
                BASE + f"{k} = {v}\n",
                ret=1,
                found=[fe(3, f"'{k}': out of range: expected a whole number from {lo} to {hi}")],
            )
    yield eject("eject.soundspeed.ok", "EJECT-18", "sound speed", BASE + "sound speed = 0, 2000\n", soundspeed="0,2000")
    for label, text, why in (
        ("one", "sound speed = 5", "'sound speed': expected two numbers MIN, FULL"),
        ("three", "sound speed = 1, 2, 3", "'sound speed': expected two numbers MIN, FULL"),
        ("word", "sound speed = a, b", "'sound speed': not a number"),
        ("over", "sound speed = 0, 2001", "'sound speed': out of range"),
        ("equal", "sound speed = 5, 5", "'sound speed': MIN must be below FULL"),
        ("zero_zero", "sound speed = 0, 0", "'sound speed': MIN must be below FULL"),
        ("reversed", "sound speed = 9, 5", "'sound speed': MIN must be below FULL"),
    ):
        yield eject(f"eject.soundspeed.bad_{label}", "EJECT-18", text, BASE + text + "\n", ret=1, found=[fe(3, why)])
    surfaces = ("", " concrete", " wood", " metal", " tile", " gravel", " fabric", " snow", " water")
    for s in surfaces:
        tag = ("sound" + s).replace(" ", "_")
        yield eject(f"eject.sound.{tag}", "EJECT-19", f"the key sound{s}", BASE + f"sound{s} = gen/a.wav\n")
    yield eject(
        "eject.sound.same_name_many_keys",
        "EJECT-19",
        "one name under several keys",
        BASE + "sound = gen/a.wav\nsound wood = gen/a.wav\nsound tile = gen/a.wav\n",
    )
    yield eject("eject.sound.ogg_upper", "EJECT-19", "an .OGG name", BASE + "sound = gen/E.OGG\n")
    yield eject(
        "eject.sound.comma",
        "EJECT-19",
        "a comma",
        BASE + "sound = gen/a.wav, gen/b.wav\n",
        ret=1,
        found=[fe(3, "'sound': expected one sound name (a comma)")],
    )
    for label, name_ in (
        ("dotdot", "../a.wav"),
        ("ext", "gen/a.mp3"),
        ("slash", "/a.wav"),
        ("backslash", "gen\\a.wav"),
        ("colon", "c:a.wav"),
        ("len_64", "g" * 60 + ".wav"),
        ("star", "g*.wav"),
    ):
        yield eject(
            f"eject.sound.bad_{label}",
            "EJECT-19",
            f"the sound {name_!r}",
            BASE + f"sound wood = {name_}\n",
            ret=1,
            found=[fe(3, "'sound wood': '")],
        )
    yield eject("eject.sound.len_63", "EJECT-19", "a sound name of 63 characters", BASE + f"sound = {'g' * 59}.wav\n")


def eject_whole_cases() -> Iterator[Case]:
    yield eject(
        "eject.whole.model_missing",
        "EJECT-20",
        "model missing",
        "port = 1, 2, 3\n",
        ret=1,
        found=[Found(0, "'model' is missing (the casing's model)", 0)],
    )
    yield eject(
        "eject.whole.port_missing",
        "EJECT-20",
        "port missing",
        "model = models/gen/m.md2\n",
        ret=1,
        found=[Found(0, "'port' is missing (the ejection port in the weapon's model space)", 0)],
    )
    yield eject(
        "eject.whole.model_bad_not_missing",
        "EJECT-20",
        "a model line that failed is not also missing",
        "model = x.png\nport = 1, 2, 3\n",
        ret=1,
        found=[fe(1, "'model': 'x.png' is not a model name")],
    )
    yield eject("eject.whole.fade_equal", "EJECT-21", "fade equal to life", BASE + "life = 3\nfade = 3\n")
    yield eject(
        "eject.whole.fade_above",
        "EJECT-21",
        "fade above life",
        BASE + "life = 3\nfade = 4\n",
        ret=1,
        found=[fe(4, "'fade' (4) is above 'life' (3)")],
    )
    yield eject(
        "eject.whole.life_below_default_fade",
        "EJECT-21",
        "life alone below the default fade",
        BASE + "life = 0.5\n",
        ret=1,
        found=[fe(3, "'fade' (1, the default) is above 'life' (0.5)")],
    )
    yield eject(
        "eject.whole.fade_above_default_life",
        "EJECT-21",
        "fade alone above the default life",
        BASE + "fade = 9\n",
        ret=1,
        found=[fe(3, "'fade' (9) is above 'life' (8, the default)")],
    )
    yield eject(
        "eject.whole.fade_with_line_limit",
        "EJECT-21",
        "the rule runs after a loop end",
        BASE + "life = 1\nfade = 2\n" + "# c\n" * 260,
        ret=2,
        found=[fe(257, "more than 256 lines"), fe(4, "'fade' (2) is above 'life' (1)")],
    )
    yield eject(
        "eject.files.ok",
        "EJECT-23",
        "the model and the sounds exist",
        BASE + "sound = gen/a.wav\nsound wood = gen/b.wav\nsound tile = gen/e.ogg\n",
        files=True,
    )
    yield eject(
        "eject.files.model_missing",
        "EJECT-23",
        "the model is not there",
        "model = models/gen/none.md2\nport = 1, 2, 3\n",
        ret=1,
        found=[fe(1, "'model': models/gen/none.md2 does not exist")],
        files=True,
    )
    yield eject(
        "eject.files.sound_missing",
        "EJECT-23",
        "a sound is not there",
        BASE + "sound = gen/none.wav\n",
        ret=1,
        found=[fe(3, "'sound': sound/gen/none.wav does not exist")],
        files=True,
    )
    yield eject(
        "eject.files.surface_missing",
        "EJECT-23",
        "a surface sound is not there",
        BASE + "sound snow = gen/none.wav\n",
        ret=1,
        found=[fe(3, "'sound snow': sound/gen/none.wav does not exist")],
        files=True,
    )
    yield eject(
        "eject.files.same_name_once",
        "EJECT-23",
        "a missing name under two keys is said once, at the first",
        BASE + "sound = gen/none.wav\nsound wood = GEN/NONE.WAV\n",
        ret=1,
        found=[fe(3, "'sound': sound/gen/none.wav does not exist")],
        files=True,
    )
    yield eject(
        "eject.files.hide_not_checked",
        "EJECT-12",
        "hide model is never checked for existence",
        BASE + "hide model = models/gen/none.md2\n",
        files=True,
    )
    yield eject(
        "eject.files.not_run_after_errors",
        "EJECT-23",
        "the existence pass does not run when the text has errors",
        "model = models/gen/none.md2\nport = 1, 2\n",
        ret=1,
        found=[fe(2, "'port': expected three numbers")],
        files=True,
    )


def eject_return_cases() -> Iterator[Case]:
    yield eject(
        "eject.return.counts_every_error",
        "EJECT-02",
        "three bad lines and a missing port: four errors, no warnings",
        "model = x.png\nlife = a\nbogus = 1\n",
        ret=4,
        found=[fe(1, "'model'"), fe(2, "'life'"), fe(3, "unknown key"), Found(0, "'port' is missing", 0)],
    )
    yield eject(
        "eject.return.more_than_32_findings",
        "EJECT-02",
        "40 errors: all counted, 32 kept",
        BASE + "bogus = 1\n" * 40,
        ret=40,
        found=[fe(i + 3, "unknown key") for i in range(32)],
    )


def eject_cases() -> Iterator[Case]:
    yield from eject_return_cases()
    yield from eject_shape_cases()
    yield from eject_value_cases()
    yield from eject_whole_cases()


def sset(
    name: str,
    part: str,
    doc: str,
    text: str,
    *,
    ret: int = 0,
    found: Sequence[Found] = (),
    self_name: str = "",
    files: bool = False,
    strict: bool = False,
    **fields: str,
) -> Case:
    """a sound set text and what SS_Parse returns and reports (self_name: the sound the set is for; files: also
    SS_CheckFiles on the files of the case folder)"""
    want = {"ret": str(ret), "findings": findings(found), **fields}
    args = {"files": "1" if files else "0", "strict": "1" if strict else "0"}
    if self_name:
        args["self"] = self_name
    return Case(
        name,
        part,
        doc,
        text.encode("latin-1"),
        Ok(want),
        "n/a",
        loader="sset",
        folder="sound/gen",
        ext="props",
        args=args,
    )


def fs(line: int, text: str, warn: int = 0) -> Found:
    return Found(line, text, warn)


def layer_re(name: str, line: int, nfiles: str, rest: str = "") -> str:
    """a `layers` value that starts with this layer's name, line and files (a regular expression)"""
    return f"re:^{name or '%'}:{line}:{nfiles}:{rest}"


F1 = "files = gen/a.wav\n"


def sset_shape_cases() -> Iterator[Case]:
    yield sset(
        "sset.shape.minimal",
        "SSET-17",
        "one key: files; the defaults",
        F1,
        layers="re:^%:0:gen/a.wav:0:0,0:0,0:0:0:2:5:0:0,0:0,0:0,0:0:4",
        use="%",
        variation="0",
    )
    yield sset(
        "sset.shape.empty", "SSET-01", "an empty file: no files", "", ret=1, found=[fs(0, "the set has no 'files'")]
    )
    yield sset(
        "sset.shape.comments_blanks_crlf",
        "SSET-03",
        "comments, blanks, tabs, CRLF",
        "# c\r\n\r\n\tfiles\t=\tgen/a.wav # x\r\n",
    )
    yield sset("sset.shape.no_newline", "SSET-03", "no newline at the end", "files = gen/a.wav")
    yield sset("sset.shape.bom", "SSET-03", "a BOM at the start", "\xef\xbb\xbf" + F1)
    yield sset(
        "sset.shape.bom_later",
        "SSET-03",
        "a BOM that is not at the start is key text",
        "# c\n\xef\xbb\xbffiles = gen/a.wav\n",
        ret=1,
        found=[fs(2, "unknown key")],
    )
    yield sset(
        "sset.shape.line_512", "SSET-04", "a line over 511 characters is cut", F1 + "volume = 3" + " " * 600 + "9\n"
    )
    yield sset("sset.shape.lines_256", "SSET-04", "256 lines", F1 + "# c\n" * 255)
    yield sset(
        "sset.shape.lines_257",
        "SSET-04",
        "the 257th line: the parse ends and no whole-file rule runs",
        F1 + "# c\n" * 256,
        ret=1,
        found=[fs(257, "more than 256 lines")],
    )
    yield sset(
        "sset.shape.nul",
        "SSET-04",
        "a zero byte in a line",
        F1 + "volume = 3\0\n",
        ret=1,
        found=[fs(2, "a zero byte: not a text file")],
    )
    yield sset(
        "sset.shape.big",
        "SSET-01",
        "a text of 65537 bytes",
        "# " + "x" * 65535 + "\n",
        ret=1,
        found=[fs(0, "larger than 64 KB (65538 bytes)")],
    )
    yield sset(
        "sset.shape.self_null",
        "SSET-01",
        "no self name: the self-check is skipped",
        "use = gen/a.wav\n",
        use="gen/a.wav",
    )
    yield sset(
        "sset.key.unknown", "SSET-05", "an unknown key", F1 + "bogus = 1\n", ret=1, found=[fs(2, "unknown key 'bogus'")]
    )
    yield sset(
        "sset.key.layer_as_key",
        "SSET-05",
        "layer = x is an unknown key",
        F1 + "layer = x\n",
        ret=1,
        found=[fs(2, "unknown key 'layer'")],
    )
    yield sset(
        "sset.key.no_value",
        "SSET-05",
        "a key with no value",
        F1 + "volume =\n",
        ret=1,
        found=[fs(2, "'volume': no value")],
    )
    yield sset(
        "sset.key.twice",
        "SSET-05",
        "a key twice",
        F1 + "variation = random\nvariation = random\n",
        ret=1,
        found=[fs(3, "'variation' is written twice")],
    )
    yield sset(
        "sset.key.case_spaces",
        "SSET-05",
        "a key in capitals with runs of spaces",
        F1 + "CUT   Fade = 10\n",
    )
    yield sset(
        "sset.key.duplicate_before_value",
        "SSET-05",
        "the duplicate test comes before the value test",
        F1 + "volume = 1\nvolume = bad\n",
        ret=1,
        found=[fs(3, "'volume' is written twice")],
    )
    yield sset(
        "sset.key.no_equals",
        "SSET-05",
        "a line with no =",
        F1 + "volume 3\n",
        ret=1,
        found=[fs(2, "expected 'key = value' or 'layer NAME:'")],
    )


def sset_layer_cases() -> Iterator[Case]:
    yield sset(
        "sset.layer.two",
        "SSET-06",
        "two layers",
        "layer a:\nfiles = gen/a.wav\nlayer b:\nfiles = gen/b.wav\n",
        layers="re:^a:1:gen/a.wav:.*;b:3:gen/b.wav:",
    )
    yield sset(
        "sset.layer.header_forms",
        "SSET-06",
        "headers with a space before the colon and two colons",
        "layer a :\nfiles = gen/a.wav\nlayer b::\nfiles = gen/b.wav\n",
    )
    yield sset(
        "sset.layer.name_31", "SSET-06", "a layer name of 31 characters", "layer " + "n" * 31 + ":\nfiles = gen/a.wav\n"
    )
    yield sset(
        "sset.layer.eight", "SSET-06", "eight layers", "".join(f"layer l{i}:\nfiles = gen/a.wav\n" for i in range(8))
    )
    yield sset(
        "sset.layer.nine",
        "SSET-06",
        "the ninth layer",
        "".join(f"layer l{i}:\nfiles = gen/a.wav\n" for i in range(9)),
        ret=1,
        found=[fs(17, "more than 8 layers")],
    )
    for label, text, why in (
        ("name_32", "layer " + "n" * 32 + ":", "expected 'layer NAME:' (a name of up to 31 characters, no spaces)"),
        ("two_words", "layer a b:", "expected 'layer NAME:'"),
        ("comma", "layer a,b:", "expected 'layer NAME:'"),
        ("empty_name", "layer :", "expected 'layer NAME:'"),
        ("no_name", "layer:", "expected 'key = value' or 'layer NAME:'"),
        ("glued", "layered:", "expected 'key = value' or 'layer NAME:'"),
    ):
        yield sset(f"sset.layer.bad_{label}", "SSET-06", text, text + "\n" + F1, ret=1, found=[fs(1, why)])
    yield sset(
        "sset.layer.twice",
        "SSET-06",
        "a layer name twice, in another case",
        "layer a:\nfiles = gen/a.wav\nlayer A:\nfiles = gen/a.wav\n",
        ret=1,
        found=[fs(3, "a layer of this name is declared twice")],
    )
    yield sset(
        "sset.layer.refused_header_silences_block",
        "SSET-06",
        "keys of a block with a refused header are silent, except unknown keys and no value",
        "layer a b:\nvolume = 99\nbogus = 1\npitch =\n" + F1,
        ret=3,
        found=[fs(1, "expected 'layer NAME:'"), fs(3, "unknown key 'bogus'"), fs(4, "'pitch': no value")],
    )
    yield sset(
        "sset.scope.defaults_inherited",
        "SSET-07",
        "defaults above the first block apply to every layer",
        "volume = 3\nlayer a:\nfiles = gen/a.wav\nlayer b:\nfiles = gen/b.wav\nvolume = 6\n",
        layers="re:^a:2:gen/a.wav:0:3,3:.*;b:4:gen/b.wav:0:6,6:",
    )
    yield sset(
        "sset.scope.block_overrides_default",
        "SSET-07",
        "a block key overrides the default without a duplicate error",
        "volume = 3\nlayer a:\nfiles = gen/a.wav\nvolume = 6\n",
        layers="re:^a:2:gen/a.wav:0:6,6:",
    )
    yield sset(
        "sset.scope.default_files",
        "SSET-07",
        "files as a default give every layer its files",
        "files = gen/a.wav\nlayer a:\nvolume = 1\nlayer b:\nvolume = 2\n",
    )
    for key_ in ("use = gen/a.wav", "variation = random"):
        yield sset(
            f"sset.scope.whole_set_key_{key_.split()[0]}",
            "SSET-07",
            f"{key_.split()[0]} below the first block",
            F1.replace("files", "layer a:\nfiles") + key_ + "\n",
            ret=1,
            found=[fs(3, f"'{key_.split()[0]}' is a key of the whole set: write it above the first 'layer' block")],
        )
    yield sset(
        "sset.scope.after_block_belongs_to_block",
        "SSET-07",
        "a key after a block belongs to the last block (the rule for a key outside a block can never fire)",
        "layer a:\nfiles = gen/a.wav\nvolume = 6\n",
        layers="re:^a:1:gen/a.wav:0:6,6:",
    )
    yield sset(
        "sset.scope.use_with_other_key",
        "SSET-09",
        "use with another key",
        "use = gen/a.wav\nvolume = 1\n",
        ret=1,
        found=[fs(1, "'use' must be the only key in the file (the set of gen/a.wav is used whole)")],
        self_name="gen/c.wav",
    )
    yield sset(
        "sset.scope.use_with_block",
        "SSET-09",
        "use with a layer block",
        "use = gen/a.wav\nlayer a:\nfiles = gen/b.wav\n",
        ret=1,
        found=[fs(1, "'use' must be the only key in the file")],
        self_name="gen/c.wav",
    )
    yield sset(
        "sset.scope.use_self",
        "SSET-09",
        "use naming the sound itself, in another case",
        "use = GEN/C.WAV\n",
        ret=1,
        found=[fs(1, "'use' names this sound itself")],
        self_name="gen/c.wav",
    )
    yield sset(
        "sset.scope.use_ok",
        "SSET-09",
        "use alone, with comments and blanks",
        "# c\n\nuse = gen/a.wav\n\n",
        self_name="gen/c.wav",
        use="gen/a.wav",
    )
    yield sset(
        "sset.scope.use_other_spelling",
        "SSET-09",
        "another spelling of the same sound passes the parser",
        "use = ./gen//c.wav\n",
        self_name="gen/c.wav",
        use="./gen//c.wav",
    )
    yield sset(
        "sset.use.twice",
        "SSET-08",
        "use twice",
        "use = gen/a.wav\nuse = gen/b.wav\n",
        ret=1,
        found=[fs(2, "'use' is written twice")],
        self_name="gen/c.wav",
    )
    yield sset(
        "sset.use.comma_is_one_name",
        "SSET-08",
        "use = a, b is one odd name",
        "use = gen/a.wav, gen/b.wav\n",
        self_name="gen/c.wav",
        use="gen/a.wav%2c%20gen/b.wav",
    )
    yield sset(
        "sset.use.inner_backslash",
        "SSET-08",
        "an inner backslash passes in a set",
        "use = gen\\a.wav\n",
        self_name="gen/c.wav",
    )
    for label, name_ in (
        ("dotdot", "../a.wav"),
        ("slash", "/a.wav"),
        ("colon", "c:a.wav"),
        ("ext", "gen/a.mp3"),
        ("star", "g*.wav"),
        ("len_64", "g" * 60 + ".wav"),
        ("none", ""),
    ):
        yield sset(
            f"sset.use.bad_{label}",
            "SSET-08",
            f"use = {name_!r}",
            f"use = {name_}\n",
            ret=1,
            found=[fs(1, "")],
            self_name="gen/c.wav",
        )


def sset_value_cases() -> Iterator[Case]:
    for k, v in (
        ("variation", "shuffle"),
        ("variation", "RANDOM"),
        ("variation", "sequence"),
        ("pick", "together"),
        ("pick", "own"),
        ("listener", "any"),
        ("listener", "own"),
        ("listener", "other"),
        ("channel", "original"),
        ("channel", "free"),
        ("environment", "any"),
        ("environment", "indoor"),
        ("environment", "outdoor"),
    ):
        warns = (
            {
                "own": [fs(0, "no layer plays for another entity's sound", 1)],
                "other": [fs(0, "no layer plays for the listener's own sound", 1)],
            }.get(v, [])
            if k == "listener"
            else []
        )
        yield sset(f"sset.enum.{k}_{v.lower()}", "SSET-10", f"{k} = {v}", F1 + f"{k} = {v}\n", found=warns)
    for k, why in (
        ("variation", "'variation': expected shuffle, random or sequence"),
        ("pick", "'pick': expected together or own"),
        ("listener", "'listener': expected any, own or other"),
        ("channel", "'channel': expected original or free"),
        ("environment", "'environment': expected any, indoor or outdoor"),
    ):
        yield sset(
            f"sset.enum.{k}_bad", "SSET-10", f"{k} = nothing", F1 + f"{k} = nothing\n", ret=1, found=[fs(2, why)]
        )
        yield sset(
            f"sset.enum.{k}_list", "SSET-10", f"{k} with a list", F1 + f"{k} = own, any\n", ret=1, found=[fs(2, why)]
        )
    yield sset(
        "sset.files.sixteen", "SSET-11", "16 files", "files = " + ", ".join(f"gen/f{i}.wav" for i in range(16)) + "\n"
    )
    yield sset(
        "sset.files.seventeen",
        "SSET-11",
        "17 files",
        "files = " + ", ".join(f"gen/f{i}.wav" for i in range(17)) + "\n",
        ret=1,
        found=[fs(1, "'files': more than 16 files")],
    )
    yield sset("sset.files.twice_is_weight", "SSET-11", "a name twice", "files = gen/a.wav, gen/a.wav\n")
    yield sset(
        "sset.files.empty_item",
        "SSET-11",
        "an empty item",
        "files = gen/a.wav, , gen/b.wav\n",
        ret=1,
        found=[fs(1, "'files': expected 1 to 16 sound names separated by commas (an empty name)")],
    )
    yield sset(
        "sset.files.trailing_comma",
        "SSET-11",
        "a trailing comma",
        "files = gen/a.wav,\n",
        ret=1,
        found=[fs(1, "'files': expected 1 to 16 sound names")],
    )
    yield sset(
        "sset.files.bad_item",
        "SSET-11",
        "a bad item",
        "files = gen/a.wav, ../b.wav\n",
        ret=1,
        found=[fs(1, "'files': '../b.wav' is not a sound name")],
    )
    yield sset("sset.files.len_63", "SSET-11", "a file name of 63 characters", f"files = {'g' * 59}.wav\n")
    for k, lo, hi, unit in (("volume", -60, 6, "decibels"), ("pitch", -1200, 1200, "cents")):
        yield sset(
            f"sset.{k}.ends",
            "SSET-12" if k == "volume" else "SSET-13",
            f"{k}: one value, two values, equal values, the ends",
            F1 + f"{k} = {lo}, {hi}\n",
        )
        yield sset(
            f"sset.{k}.equal", "SSET-12" if k == "volume" else "SSET-13", f"{k}: two equal values", F1 + f"{k} = 2, 2\n"
        )
        part = "SSET-12" if k == "volume" else "SSET-13"
        for label, text, why in (
            ("none_item", f"{k} = 1,", "expected one or two numbers"),
            ("three", f"{k} = 1, 2, 3", "expected one or two numbers"),
            ("word", f"{k} = loud", "not a number"),
            ("over", f"{k} = {hi + 1}", "out of range"),
            ("under", f"{k} = {lo - 1}", "out of range"),
            ("order", f"{k} = 3, 2", "the second number must not be smaller than the first"),
        ):
            yield sset(f"sset.{k}.bad_{label}", part, text, F1 + text + "\n", ret=1, found=[fs(2, f"'{k}': ")])
    yield sset("sset.voices.ends", "SSET-14", "voices at 1 and 8", F1 + "voices = 8\n")
    for label, v in (("zero", "0"), ("nine", "9"), ("fraction", "2.5"), ("list", "2, 3"), ("word", "many")):
        yield sset(
            f"sset.voices.bad_{label}",
            "SSET-14",
            f"voices = {v}",
            F1 + f"voices = {v}\n",
            ret=1,
            found=[fs(2, "'voices': expected a whole number from 1 to 8")],
        )
    yield sset(
        "sset.times.ends",
        "SSET-15",
        "cut fade at 500 and delay at 2000, and at 0",
        F1 + "cut fade = 500\ndelay = 2000\n",
    )
    yield sset("sset.times.zero", "SSET-15", "cut fade and delay at 0", F1 + "cut fade = 0\ndelay = 0\n")
    for label, text, why in (
        ("cutfade_over", "cut fade = 501", "'cut fade': expected milliseconds from 0 to 500"),
        ("cutfade_negative", "cut fade = -1", "'cut fade': expected milliseconds from 0 to 500"),
        ("delay_over", "delay = 2001", "'delay': expected milliseconds from 0 to 2000"),
        ("delay_word", "delay = soon", "'delay': expected milliseconds from 0 to 2000"),
    ):
        yield sset(f"sset.times.bad_{label}", "SSET-15", text, F1 + text + "\n", ret=1, found=[fs(2, why)])
    yield sset(
        "sset.fade.ok",
        "SSET-16",
        "fade in and fade out: two numbers, D0 below D1",
        F1 + "fade in = 0, 10000\nfade out = 5, 6\n",
        found=[fs(0, "no layer plays for the listener's own sound", 1)],
    )
    for label, text, why in (
        ("one", "fade in = 5", "'fade in': expected two numbers"),
        ("three", "fade out = 1, 2, 3", "'fade out': expected two numbers"),
        ("word", "fade in = a, b", "'fade in': not a number"),
        ("over", "fade in = 0, 10001", "'fade in': out of range"),
        ("negative", "fade out = -1, 5", "'fade out': out of range"),
        ("equal", "fade in = 5, 5", "'fade in': the second number must be larger than the first"),
        ("zero_zero", "fade out = 0, 0", "'fade out': the second number must be larger than the first"),
        ("reversed", "fade in = 6, 5", "'fade in': the second number must be larger than the first"),
    ):
        yield sset(f"sset.fade.bad_{label}", "SSET-16", text, F1 + text + "\n", ret=1, found=[fs(2, why)])


def sset_whole_cases() -> Iterator[Case]:
    yield sset(
        "sset.whole.layer_no_files",
        "SSET-17",
        "a named layer with no files",
        "layer a:\nvolume = 1\n",
        ret=1,
        found=[fs(1, "layer 'a' has no 'files'")],
    )
    yield sset(
        "sset.whole.second_layer_no_files",
        "SSET-17",
        "the second layer has none",
        "layer a:\nfiles = gen/a.wav\nlayer b:\nvolume = 1\n",
        ret=1,
        found=[fs(3, "layer 'b' has no 'files'")],
    )
    yield sset(
        "sset.whole.only_variation",
        "SSET-17",
        "a file of only variation",
        "variation = random\n",
        ret=1,
        found=[fs(0, "the set has no 'files'")],
    )
    yield sset(
        "sset.whole.fades_ok",
        "SSET-18",
        "fade in below fade out",
        F1 + "fade in = 0, 100\nfade out = 200, 300\n",
        found=[fs(0, "no layer plays for the listener's own sound", 1)],
    )
    yield sset(
        "sset.whole.fades_silent",
        "SSET-18",
        "fade in silent up to 100 and fade out silent from 50: silent everywhere",
        F1 + "fade in = 100, 200\nfade out = 10, 50\n",
        ret=1,
        found=[fs(0, "'fade in' (silent up to 100) and 'fade out' (silent from 50) leave it silent at every distance")],
    )
    yield sset(
        "sset.whole.fades_touch",
        "SSET-18",
        "fade in silent up to 50 and fade out silent from 50",
        F1 + "fade in = 50, 200\nfade out = 10, 50\n",
        ret=1,
        found=[fs(0, "'fade in' (silent up to 50) and 'fade out' (silent from 50) leave it silent at every distance")],
    )
    yield sset(
        "sset.whole.fades_silent_in_layer",
        "SSET-18",
        "the same rule names the layer",
        "layer a:\nfiles = gen/a.wav\nfade in = 100, 200\nfade out = 10, 50\n",
        ret=1,
        found=[fs(1, "layer 'a': 'fade in' (silent up to 100)")],
    )
    yield sset(
        "sset.whole.together_same",
        "SSET-19",
        "layers with the same number of files",
        "layer a:\nfiles = gen/a.wav, gen/b.wav\nlayer b:\nfiles = gen/c.wav, gen/d.wav\n",
    )
    yield sset(
        "sset.whole.together_differ",
        "SSET-19",
        "pick = together with different counts",
        "layer a:\nfiles = gen/a.wav, gen/b.wav\nlayer b:\nfiles = gen/c.wav\n",
        ret=1,
        found=[
            fs(
                3,
                "'pick = together' layers must have the same number of files: 'a' has 2, 'b' has 1 (or write 'pick = own')",
            )
        ],
    )
    yield sset(
        "sset.whole.own_differ",
        "SSET-19",
        "pick = own with different counts",
        "pick = own\nlayer a:\nfiles = gen/a.wav, gen/b.wav\nlayer b:\nfiles = gen/c.wav\n",
    )
    yield sset(
        "sset.whole.warn_listener_other",
        "SSET-20",
        "every layer for another entity: a warning for the own sound",
        F1 + "listener = other\n",
        found=[fs(0, "no layer plays for the listener's own sound", 1)],
        ret=0,
    )
    yield sset(
        "sset.whole.warn_listener_own",
        "SSET-20",
        "every layer for the own sound: a warning for another's",
        F1 + "listener = own\n",
        found=[fs(0, "no layer plays for another entity's sound", 1)],
        ret=0,
    )
    yield sset(
        "sset.whole.warn_fade_in",
        "SSET-20",
        "a fade in on every layer: silent when it is your own",
        F1 + "fade in = 1, 2\n",
        found=[fs(0, "no layer plays for the listener's own sound", 1)],
        ret=0,
    )
    yield sset(
        "sset.whole.no_warning",
        "SSET-20",
        "one layer each way: no warning",
        "layer a:\nfiles = gen/a.wav\nlistener = own\nlayer b:\nfiles = gen/b.wav\nlistener = other\n",
    )
    # the second pass
    yield sset(
        "sset.files.all_there",
        "SSET-23",
        "files that exist, load and are short",
        "files = gen/a.wav, gen/b.wav, gen/e.ogg\n",
        files=True,
    )
    yield sset(
        "sset.files.missing",
        "SSET-23",
        "a file that is not there",
        "files = gen/a.wav, gen/none.wav\n",
        ret=1,
        found=[fs(0, "'files': sound/gen/none.wav does not exist")],
        files=True,
    )
    yield sset(
        "sset.files.refused",
        "SSET-23",
        "a file the sound loader refuses",
        "files = gen/bad.wav\n",
        ret=1,
        found=[fs(0, "'files': sound/gen/bad.wav is refused by the sound loader: ")],
        files=True,
    )
    yield sset(
        "sset.files.loop",
        "SSET-23",
        "a file with a loop point",
        "files = gen/loop.wav\n",
        ret=1,
        found=[fs(0, "'files': sound/gen/loop.wav has a loop point (a cue chunk): a layer file must end")],
        files=True,
    )
    yield sset(
        "sset.files.long",
        "SSET-23",
        "a file of 31 seconds",
        "files = gen/long.wav\n",
        ret=1,
        found=[fs(0, "'files': sound/gen/long.wav is 31.0 s long, a layer file may be at most 30 s")],
        files=True,
    )
    yield sset(
        "sset.files.thirty_seconds", "SSET-23", "a file of exactly 30 seconds", "files = gen/edge.wav\n", files=True
    )
    yield sset(
        "sset.files.stereo_other",
        "SSET-23",
        "a stereo file in a layer for another entity: a warning",
        "layer a:\nfiles = gen/stereo.wav\nlistener = other\nlayer b:\nfiles = gen/a.wav\nlistener = own\n",
        found=[fs(1, "'files': sound/gen/stereo.wav is stereo in a 'listener = other' layer", 1)],
        files=True,
    )
    yield sset(
        "sset.files.stereo_other_strict",
        "SSET-23",
        "the same, strict: an error",
        "layer a:\nfiles = gen/stereo.wav\nlistener = other\nlayer b:\nfiles = gen/a.wav\nlistener = own\n",
        ret=1,
        found=[fs(1, "'files': sound/gen/stereo.wav is stereo in a 'listener = other' layer")],
        files=True,
        strict=True,
    )
    yield sset(
        "sset.files.same_name_once",
        "SSET-23",
        "a missing name twice in a layer is said once",
        "files = gen/none.wav, gen/none.wav\n",
        ret=1,
        found=[fs(0, "'files': sound/gen/none.wav does not exist")],
        files=True,
    )
    yield sset(
        "sset.files.ogg_beside_wav", "SSET-23", "a .wav name whose .ogg exists", "files = gen/only.wav\n", files=True
    )
    yield sset(
        "sset.files.not_run_after_errors",
        "SSET-23",
        "the pass does not run when the text has errors",
        "files = gen/none.wav\nvolume = 99\n",
        ret=1,
        found=[fs(2, "'volume': out of range")],
        files=True,
    )


def sset_return_cases() -> Iterator[Case]:
    yield sset(
        "sset.return.warnings_not_counted",
        "SSET-02",
        "a warning is not an error: the return is 0",
        F1 + "listener = own\n",
        ret=0,
        found=[fs(0, "no layer plays for another entity's sound", 1)],
    )
    yield sset(
        "sset.return.errors_counted",
        "SSET-02",
        "two bad lines are two errors",
        F1 + "volume = 99\npitch = x\n",
        ret=2,
        found=[fs(2, "'volume'"), fs(3, "'pitch'")],
    )
    yield sset(
        "sset.return.whole_rules_need_clean_lines",
        "SSET-02",
        "with a line error the whole-file rules do not run",
        "volume = 99\n",
        ret=1,
        found=[fs(1, "'volume': out of range")],
    )


def sset_cases() -> Iterator[Case]:
    yield from sset_return_cases()
    yield from sset_shape_cases()
    yield from sset_layer_cases()
    yield from sset_value_cases()
    yield from sset_whole_cases()


def cases() -> Iterator[Case]:
    yield from props_cases()
    yield from frames_cases()
    yield from eject_cases()
    yield from sset_cases()
