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
"""config.py: config text on the engine's command buffer (CFG-01 to CFG-05): the line ends, the length of
a line, the tokenizer and the macros, the commands a file may hold (set, alias, nested exec, bind) and where the text
comes from: a loose file, a pak, a downloaded pak, whose config files run as the server's text and may not use the
commands only the player may. A case's folder is mounted as a game folder and the text run with `exec`; the test
command `kprec` records its calls with the source of the text that ran them (L, the player's; S, the server's).
Aliases, cvars and keys are named differently in each case: they stay set across cases."""

from collections.abc import Iterator, Mapping

from loaders.cases import BESIDE, Case, Expect, Ok
from loaders.formats.memsource import LOCAL, SERVER, memfile, read, spec, src
from loaders.formats.pak import Entry, Pak
from loaders.formats.text import (
    BUFFER_SIZE_121,
    MAX_ALIAS_LOOP_COUNT,
    MAX_ALIAS_LOOP_COUNT_REMOTE,
    MAX_STRING_CHARS,
    MAX_STRING_TOKENS,
    MAX_TOKEN_CHARS,
    call,
    calls,
    console,
    lines,
)

NOT_ALLOWED = r"a name with .* not allowed"


def make(
    name: str,
    part: str,
    doc: str,
    text: bytes,
    expected: str = "-",
    *,
    printed: str = "",
    was: str = "accept",
    mode: str = "loose",
    entry: str = "main.cfg",
    server: bool = False,
    then: str = "",
    then_server: bool = False,
    more: Mapping[str, bytes] | None = None,
    executes: int = 1,
    known: str = "",
    engine: Expect | None = None,
    assets: str = "",
    run: str = "",
    link: str = "",
) -> Case:
    """a case of config text, run as the file `entry` of a loose file (mode loose), of a pak or of a downloaded pak
    (dl), or as the asset `entry` of the test host's memory source (mem: a local asset, mems: a server's), which holds
    the bytes of the file mem.dat; expected: the calls the test command records; printed: what the console shows;
    server: the text is run as the server's text; then: a command line the player's text runs after it; assets: the spec
    of the host's asset sources (a case of mode other than mem brings its own), run: the name exec is given, link: a
    link from this name to the folder's linked/ folder"""
    pak = mode in ("pak", "dl")
    mem = mode in ("mem", "mems")
    data = Pak([Entry(entry, text)]).build() if pak else text
    args = {"exec": run or entry}
    if mem:
        args["assets"] = spec(memfile(entry, LOCAL if mode == "mem" else SERVER, "mem.dat"), src(0))
    if assets:
        args["assets"] = assets
    if link:
        args["link"] = link
    if mode == "dl":
        args["marker"] = "pak0.pak"
    if server:
        args["from"] = "server"
    if then:
        args["then"] = then.replace(" ", "+")
        if then_server:
            args["thenfrom"] = "server"
    return Case(
        name,
        part,
        doc,
        data,
        None,
        was,
        engine=engine or Ok({"calls": expected, "console": printed, "executes": str(executes), "after": "L"}),
        engine_loader="config",
        folder="config",
        ext="pak" if pak else "dat" if mem else "cfg",
        leaf="pak0.pak" if pak else "mem.dat" if mem else entry,
        files={BESIDE + k: v for k, v in (more or {}).items()},
        args=args,
        known=known,
    )


def local(*args: str, rest: str | None = None) -> str:
    return call("L", *args, rest=rest)


def server(*args: str, rest: str | None = None) -> str:
    return call("S", *args, rest=rest)


def cfg(rows: list[str], **kw: object) -> bytes:
    return lines(rows, **kw)  # type: ignore[arg-type]


# ---- CFG-01: line ends ----


def line_end_cases() -> Iterator[Case]:
    def one(label: str, doc: str, text: bytes, expected: str, printed: str = "") -> Case:
        return make(f"cfg.lines.{label}", "CFG-01", doc, text, expected, printed=printed)

    two = calls(local("a"), local("b"))
    yield one("lf", "two lines, each ended by a line feed", cfg(["kprec a", "kprec b"]), two)
    yield one(
        "crlf", "two lines ended by a carriage return and a line feed", cfg(["kprec a", "kprec b"], eol="\r\n"), two
    )
    yield one("no_final_end", "a last line without a line end", cfg(["kprec a", "kprec b"], final=False), two)
    yield one(
        "no_final_end_crlf",
        "CR LF lines, the last without an end",
        cfg(["kprec a", "kprec b"], eol="\r\n", final=False),
        two,
    )
    yield one(
        "cr_only",
        "lines ended by a carriage return only: one line, the end of a word",
        b"kprec a\rkprec b\r",
        calls(local("a", "kprec", "b", rest="a\rkprec b")),
    )
    yield one("semicolon", "two commands on a line, split by a semicolon", b"kprec a;kprec b\n", two)
    yield one("semicolon_spaces", "a semicolon with spaces around it", b"kprec a ; kprec b\n", two)
    yield one(
        "semicolon_in_quotes", "a semicolon in a quoted word", b'kprec "a;b"\n', calls(local("a;b", rest='"a;b"'))
    )
    yield one(
        "semicolon_after_quotes",
        "a quoted word, then a semicolon",
        b'kprec "a b" ; kprec c\n',
        calls(local("a b", rest='"a b"'), local("c")),
    )
    yield one(
        "semicolon_in_two_quotes",
        "two quoted words with a semicolon between them, outside",
        b'kprec "a;b" "c" ; kprec "d;e"\n',
        calls(local("a;b", "c", rest='"a;b" "c"'), local("d;e", rest='"d;e"')),
    )
    yield one("semicolons_alone", "lines of semicolons only", b";;;\n ; ;\n", "-")
    yield one("semicolon_last", "a semicolon at the end of the text", b"kprec a;", calls(local("a")))
    yield one("comment_line", "a line that is a comment", b"// kprec a\nkprec b\n", calls(local("b")))
    yield one(
        "comment_then_semicolon",
        "a comment does not hide the semicolon after it: the next command runs",
        b"kprec a // c ; kprec b\n",
        calls(local("a", rest="a // c"), local("b")),
    )
    yield one("blank_lines", "blank lines and lines of spaces", b"\n\n  \t \nkprec a\n\n", calls(local("a")))
    yield one("tabs", "tabs between words", b"kprec\ta\t\tb\n", calls(local("a", "b", rest="a\t\tb")))
    yield one("empty_file", "a file of no bytes", b"", "-")
    yield one("only_a_line_end", "a file of one line feed", b"\n", "-")
    yield one(
        "nul_ends_the_text",
        "a zero byte in the text: the rest of the file does not run",
        b"kprec a\n\x00kprec b\n",
        calls(local("a")),
    )
    yield one(
        "quote_across_lines",
        "a quoted word that runs over a line end: the line is not closed, and the next line has one quote",
        b'kprec "a\nb"\nkprec c\n',
        calls(local("c")),
        console("Line has unmatched quote, discarded.", "Line has unmatched quote, discarded."),
    )
    yield one(
        "leading_spaces",
        "a command with spaces and a carriage return before and after it",
        b"  \r kprec a \r\n",
        calls(local("a", rest="a")),
    )
    yield one(
        "last_line_comment_no_end",
        "a comment as the last line, without an end",
        b"kprec a\n// done",
        calls(local("a")),
    )
    yield make(
        "cfg.lines.wait_splits_the_buffer",
        "CFG-01",
        "wait: the rest of the text runs when the buffer is run again",
        b"kprec a\nwait\nkprec b\n",
        two,
        executes=2,
    )


# ---- CFG-02: the length of a line, and of the text ----


def padded(words: int, width: int) -> bytes:
    """a line of the test command and words one character long, as long as width (the rest spaces)"""
    return ("kprec" + " a" * words).ljust(width).encode()


def length_cases() -> Iterator[Case]:
    most = MAX_STRING_CHARS - 1
    held = ["a"] * (MAX_STRING_TOKENS - 1)
    for width, ok in (
        (most - 1, True),
        (most, True),
        (MAX_STRING_CHARS, False),
        (MAX_STRING_CHARS + 1, False),
        (5000, False),
    ):
        yield make(
            f"cfg.length.line_{width}",
            "CFG-02",
            f"a line of {width} characters, then a line after it",
            padded(509, width) + b"\nkprec next\n",
            calls(*([local(*held, rest=" ".join(["a"] * 509))] if ok else []), local("next")),
            printed="" if ok else console(f"Line exceeded {MAX_STRING_CHARS} chars, discarded."),
        )
    yield make(
        "cfg.length.long_line_then_semicolon",
        "CFG-02",
        "a line over the limit, a semicolon, and a command: the line is lost, the command runs",
        padded(600, 1500) + b";kprec z\n",
        calls(local("z")),
        printed=console(f"Line exceeded {MAX_STRING_CHARS} chars, discarded."),
    )
    yield make(
        "cfg.length.long_line_in_quotes",
        "CFG-02",
        "a quoted word that makes the line longer than the limit",
        b'kprec "' + b"a" * 1100 + b'"\nkprec z\n',
        calls(local("z")),
        printed=console(f"Line exceeded {MAX_STRING_CHARS} chars, discarded."),
    )
    # the words of a line
    for count, shown in (
        (MAX_STRING_TOKENS - 2, MAX_STRING_TOKENS - 2),
        (MAX_STRING_TOKENS - 1, MAX_STRING_TOKENS - 1),
        (MAX_STRING_TOKENS, MAX_STRING_TOKENS - 1),
        (MAX_STRING_TOKENS + 20, MAX_STRING_TOKENS - 1),
    ):
        words = [f"w{i}" for i in range(count)]
        yield make(
            f"cfg.length.words_{count}",
            "CFG-02",
            f"a command with {count} words after its name: the line holds {MAX_STRING_TOKENS} words at most",
            ("kprec " + " ".join(words) + "\n").encode(),
            calls(local(*words[:shown], rest=" ".join(words))),
        )
    # macros make a line longer
    value = "v" * 100
    for count, ok in ((10, True), (11, False)):
        expanded = "kprec" + " $cfgm_v" * count
        yield make(
            f"cfg.length.expanded_{count}",
            "CFG-02",
            f"a line of {count} macros of 100 characters: {5 + 101 * count} characters when expanded",
            (f"set cfgm_v{count} {value}\n" + expanded.replace("cfgm_v", f"cfgm_v{count}") + "\n").encode(),
            calls(local(*[value] * count, rest=" ".join([value] * count))) if ok else "-",
            printed="" if ok else console(f"Expanded line exceeded {MAX_STRING_CHARS} chars, discarded."),
        )
    yield make(
        "cfg.length.macro_loop",
        "CFG-02",
        "a cvar whose value is its own macro: a hundred expansions end the line",
        b'set cfgm_self "$cfgm_self"\nkprec $cfgm_self\nkprec z\n',
        calls(local("z")),
        printed=console("Macro expansion loop, discarded."),
    )
    # the text of a file in the command buffer, which grows with it: the sizes around the most Kingpin 1.21's held, and
    # far more, as the player's text and as the server's (a downloaded pak's config file)
    for size, mode in (
        (BUFFER_SIZE_121 - 4, "loose"),
        (BUFFER_SIZE_121 - 3, "loose"),
        (BUFFER_SIZE_121 + 100, "loose"),
        (1 << 18, "loose"),
        (BUFFER_SIZE_121 + 100, "dl"),
    ):
        end = b"kprec end"
        filler = b"//" + b"x" * 97 + b"\n"
        text = filler * ((size - len(end)) // len(filler)) + b"\n" * ((size - len(end)) % len(filler)) + end
        downloaded = mode == "dl"
        yield make(
            f"cfg.length.file_{size}" + ("_downloaded" if downloaded else ""),
            "CFG-02",
            f"a file of {size} bytes{' of a downloaded pak' if downloaded else ''}: its last line runs (Kingpin 1.21's "
            f"command buffer held {BUFFER_SIZE_121} bytes with the end of the last line, and refused a larger file)",
            text,
            calls(server("end") if downloaded else local("end")),
            mode=mode,
        )


# ---- CFG-03: tokens ----


def token_cases() -> Iterator[Case]:
    def one(label: str, doc: str, text: bytes, expected: str, printed: str = "", was: str = "accept") -> Case:  # noqa: PLR0917 (a case is named, described, and has its text and expectation)
        return make(f"cfg.token.{label}", "CFG-03", doc, text + b"\n", expected, printed=printed, was=was)

    yield one("plain", "words", b"kprec a bb ccc", calls(local("a", "bb", "ccc")))
    yield one("quoted", "a quoted word with a space", b'kprec "a b" c', calls(local("a b", "c", rest='"a b" c')))
    yield one("quoted_empty", "an empty quoted word", b'kprec "" a', calls(local("", "a", rest='"" a')))
    yield one(
        "quoted_comment_marks",
        "a comment mark in a quoted word",
        b'kprec "//x" y',
        calls(local("//x", "y", rest='"//x" y')),
    )
    yield one(
        "quote_inside_a_word",
        "quotes inside a word are part of it",
        b'kprec a"b c"d',
        calls(local('a"b', 'c"d', rest='a"b c"d')),
    )
    yield one(
        "comment_after_words",
        "a comment after the words",
        b"kprec a b // c d",
        calls(local("a", "b", rest="a b // c d")),
    )
    yield one("comment_marks_inside_a_word", "// inside a word is not a comment", b"kprec a//b", calls(local("a//b")))
    yield one("one_slash", "a single slash is a word", b"kprec a / b", calls(local("a", "/", "b")))
    yield one("comment_only", "a command line that is only a comment", b"//", "-")
    yield one(
        "comment_right_after",
        "a comment mark joined to the command's name is part of the word: no such command",
        b"kprec// a",
        "-",
        console('Unknown command "kprec//"'),
    )
    for length in (MAX_TOKEN_CHARS - 2, MAX_TOKEN_CHARS - 1):
        word = "w" * length
        yield one(
            f"word_{length}", f"a word of {length} characters", f"kprec {word} b".encode(), calls(local(word, "b"))
        )
    for length in (MAX_TOKEN_CHARS, MAX_TOKEN_CHARS + 1, 500):
        word = "w" * length
        yield one(
            f"word_{length}",
            f"a word of {length} characters comes out empty, the word after it is whole",
            f"kprec {word} b".encode(),
            calls(local("", "b", rest=f"{word} b")),
        )
    for length in (MAX_TOKEN_CHARS - 2, MAX_TOKEN_CHARS - 1):
        word = "q" * length
        yield one(
            f"quoted_{length}",
            f"a quoted word of {length} characters",
            f'kprec "{word}" b'.encode(),
            calls(local(word, "b", rest=f'"{word}" b')),
        )
    for length in (MAX_TOKEN_CHARS, MAX_TOKEN_CHARS + 1, 300):
        word = "q" * length
        yield one(
            f"quoted_{length}",
            f"a quoted word of {length} characters is cut to {MAX_TOKEN_CHARS - 1}",
            f'kprec "{word}" b'.encode(),
            calls(local(word[: MAX_TOKEN_CHARS - 1], "b", rest=f'"{word}" b')),
            was="accept-unsafe",  # 1.21 writes the end of the word one byte past its buffer
        )
    yield one(
        "unterminated_quote",
        "a quote that is never closed: the line is lost",
        b'kprec a "b c',
        "-",
        console("Line has unmatched quote, discarded."),
    )
    yield one(
        "unterminated_quote_then_semicolon",
        "an open quote hides the semicolon: the line is lost",
        b'kprec a "b ; kprec c',
        "-",
        console("Line has unmatched quote, discarded."),
    )
    yield one(
        "three_quotes",
        "three quotes on a line",
        b'kprec "a" "b',
        "-",
        console("Line has unmatched quote, discarded."),
    )
    # macros
    yield make(
        "cfg.token.macro",
        "CFG-03",
        "a cvar's value in the line",
        b"set cfgt_a hello\nkprec $cfgt_a x\n",
        calls(local("hello", "x")),
    )
    yield make(
        "cfg.token.macro_in_quotes",
        "CFG-03",
        "a macro inside quotes is not expanded",
        b'set cfgt_b hello\nkprec "$cfgt_b" x\n',
        calls(local("$cfgt_b", "x", rest='"$cfgt_b" x')),
    )
    yield make(
        "cfg.token.macro_with_value_of_spaces",
        "CFG-03",
        "a macro whose value has spaces makes more words",
        b'set cfgt_c "a b"\nkprec $cfgt_c\n',
        calls(local("a", "b", rest="a b")),
    )
    yield make(
        "cfg.token.macro_unknown",
        "CFG-03",
        "a macro of a cvar that is not there is empty",
        b"kprec a$cfgt_none b\n",
        calls(local("a", "b")),
    )
    yield make(
        "cfg.token.macro_alone",
        "CFG-03",
        "a dollar sign at the end of a line",
        b"kprec a $\n",
        calls(local("a", "$")),
    )
    yield make(
        "cfg.token.macro_two",
        "CFG-03",
        "two macros side by side: the name runs to the next space, so they name one cvar that is not there",
        b"set cfgt_d 1\nset cfgt_e 2\nkprec $cfgt_d$cfgt_e\n",
        calls(local()),
    )
    yield make(
        "cfg.token.macro_in_a_command_name",
        "CFG-03",
        "a macro that makes the command's name",
        b"set cfgt_f kprec\n$cfgt_f z\n",
        calls(local("z")),
    )


# ---- CFG-04: commands ----


def command_cases() -> Iterator[Case]:
    yield make(
        "cfg.cmd.set",
        "CFG-04",
        "set, then the cvar read back through a macro",
        b'set cfgc_a 5\nkprec $cfgc_a\nset cfgc_a "6 7"\nkprec "$cfgc_a" $cfgc_a\n',
        calls(local("5"), local("$cfgc_a", "6", "7", rest='"$cfgc_a" 6 7')),
    )
    yield make(
        "cfg.cmd.cvar_by_name",
        "CFG-04",
        "a cvar's name alone shows its value",
        b"set cfgc_b 7\ncfgc_b\n",
        "-",
        printed=console('"cfgc_b" is "7"'),
    )
    yield make(
        "cfg.cmd.unknown",
        "CFG-04",
        "a command that is not there",
        b"cfgc_zork a\n",
        "-",
        printed=console('Unknown command "cfgc_zork"'),
    )
    yield make("cfg.cmd.echo", "CFG-04", "echo prints its words", b'echo a "b c" d\n', "-", printed=console("a b c d "))
    # alias
    yield make(
        "cfg.cmd.alias",
        "CFG-04",
        "an alias of one command",
        b"alias cfgc_x kprec a b\ncfgc_x\ncfgc_x\n",
        calls(local("a", "b"), local("a", "b")),
    )
    yield make(
        "cfg.cmd.alias_two_commands",
        "CFG-04",
        "an alias of two commands, split by a semicolon in quotes",
        b'alias cfgc_two "kprec 1 ; kprec 2"\ncfgc_two\n',
        calls(local("1"), local("2")),
    )
    yield make(
        "cfg.cmd.alias_redefined",
        "CFG-04",
        "an alias set again",
        b"alias cfgc_re kprec old\nalias cfgc_re kprec new\ncfgc_re\n",
        calls(local("new")),
    )
    yield make(
        "cfg.cmd.alias_case",
        "CFG-04",
        "an alias is found without regard to case",
        b"alias cfgc_case kprec a\nCFGC_CASE\n",
        calls(local("a")),
    )
    yield make(
        "cfg.cmd.alias_chain",
        "CFG-04",
        "an alias that runs another",
        b"alias cfgc_in kprec a\nalias cfgc_out cfgc_in\ncfgc_out\n",
        calls(local("a")),
    )
    yield make(
        "cfg.cmd.alias_over_a_command",
        "CFG-04",
        "an alias with the name of a command: the command runs",
        b"alias echo kprec no\necho hi\n",
        "-",
        printed=console("hi "),
    )
    yield make(
        "cfg.cmd.alias_empty",
        "CFG-04",
        "an alias of nothing",
        b"alias cfgc_none\ncfgc_none\nkprec a\n",
        calls(local("a")),
    )
    for length, ok in ((31, True), (32, False)):
        name = "cfgc_" + "n" * (length - 5)
        yield make(
            f"cfg.cmd.alias_name_{length}",
            "CFG-04",
            f"an alias named with {length} characters",
            f"alias {name} kprec a\n{name}\n".encode(),
            calls(local("a")) if ok else "-",
            printed="" if ok else console("Alias name is too long", f'Unknown command "{name}"'),
        )
    yield make(
        "cfg.cmd.alias_loop",
        "CFG-04",
        f"an alias that runs itself: refused after {MAX_ALIAS_LOOP_COUNT} runs",
        b'alias cfgc_loop "kprec x ; cfgc_loop"\ncfgc_loop\n',
        calls(*[local("x")] * MAX_ALIAS_LOOP_COUNT),
        printed=console("ALIAS_LOOP_COUNT"),
    )
    yield make(
        "cfg.cmd.alias_loop_pair",
        "CFG-04",
        "two aliases that run each other",
        b'alias cfgc_p1 "kprec p ; cfgc_p2"\nalias cfgc_p2 "kprec q ; cfgc_p1"\ncfgc_p1\n',
        calls(*[local("p"), local("q")] * (MAX_ALIAS_LOOP_COUNT // 2)),
        printed=console("ALIAS_LOOP_COUNT"),
    )
    yield make(
        "cfg.cmd.alias_loop_server",
        "CFG-04",
        f"an alias that runs itself as the server's text: refused after {MAX_ALIAS_LOOP_COUNT_REMOTE} runs",
        b'alias cfgc_sloop "kprec x ; cfgc_sloop"\ncfgc_sloop\n',
        calls(*[server("x")] * MAX_ALIAS_LOOP_COUNT_REMOTE),
        printed=console("ALIAS_LOOP_COUNT"),
        mode="dl",
    )
    yield make(
        "cfg.cmd.alias_loop_budgets",
        "CFG-04",
        "the server's text and the player's count their aliases apart: in one pass the player's alias runs after the "
        "server's has spent its budget",
        b'alias cfgc_bloop "kprec x ; cfgc_bloop"\ncfgc_bloop\n',
        calls(*[server("x")] * MAX_ALIAS_LOOP_COUNT_REMOTE, local("p")),
        printed=console("ALIAS_LOOP_COUNT"),
        mode="dl",
        then="exec player.cfg",
        more={"player.cfg": b"alias cfgc_bplayer kprec p\ncfgc_bplayer\n"},
    )
    yield make(
        "cfg.cmd.wait_between",
        "CFG-04",
        "wait: the text before it runs, the rest in the next run of the buffer",
        b"kprec a\nwait\nkprec b\nwait\nkprec c\n",
        calls(local("a"), local("b"), local("c")),
        executes=3,
    )
    # exec
    nested = {"sub.cfg": b"kprec 2\n", "deep.cfg": b"kprec 4\nexec sub.cfg\nkprec 5\n"}
    yield make(
        "cfg.cmd.exec_nested",
        "CFG-04",
        "a file that execs another: its text runs before the rest of the first",
        b"kprec 1\nexec sub.cfg\nkprec 3\n",
        calls(local("1"), local("2"), local("3")),
        more=nested,
    )
    yield make(
        "cfg.cmd.exec_deep",
        "CFG-04",
        "three files, one in another",
        b"kprec 1\nexec deep.cfg\nkprec 6\n",
        calls(local("1"), local("4"), local("2"), local("5"), local("6")),
        more=nested,
    )
    yield make(
        "cfg.cmd.exec_in_a_line",
        "CFG-04",
        "exec among commands on one line",
        b"kprec 1 ; exec sub.cfg ; kprec 3\n",
        calls(local("1"), local("2"), local("3")),
        more=nested,
    )
    yield make(
        "cfg.cmd.exec_missing",
        "CFG-04",
        "exec of a file that is not there",
        b"exec cfgc_missing.cfg\nkprec a\n",
        calls(local("a")),
        printed=console("couldn't exec cfgc_missing.cfg"),
    )
    yield make(
        "cfg.cmd.exec_no_name",
        "CFG-04",
        "exec with no name",
        b"exec\nkprec a\n",
        calls(local("a")),
        printed=console("exec <filename> : execute a script file"),
    )
    yield make(
        "cfg.cmd.exec_two_names",
        "CFG-04",
        "exec with two names",
        b"exec sub.cfg sub.cfg\n",
        "-",
        printed=console("exec <filename> : execute a script file"),
        more=nested,
    )
    yield make(
        "cfg.cmd.exec_quoted_name",
        "CFG-04",
        "exec of a name with a space",
        b'exec "a b.cfg"\n',
        calls(local("spaced")),
        more={"a b.cfg": b"kprec spaced\n"},
    )
    yield make(
        "cfg.cmd.exec_upper_case_name",
        "CFG-04",
        "exec of a name in other letters",
        b"exec SUB.CFG\n",
        calls(local("2")),
        more=nested,
    )
    yield make(
        "cfg.cmd.exec_subfolder",
        "CFG-04",
        "exec of a file in a folder",
        b"exec cfg/sub.cfg\n",
        calls(local("in folder", rest='"in folder"')),
        more={"cfg/sub.cfg": b'kprec "in folder"\n'},
    )
    yield make(
        "cfg.cmd.exec_empty_file",
        "CFG-04",
        "exec of a file with no bytes",
        b"exec empty.cfg\nkprec a\n",
        calls(local("a")),
        more={"empty.cfg": b""},
    )
    for label, name, doc in (
        ("dot_dot", "../sub.cfg", "a name that starts with .."),
        ("dot_dot_inside", "a/../sub.cfg", "a name with .. that stays inside"),
        ("dot_dot_end", "sub.cfg/..", "a name that ends with .."),
        ("leading_slash", "/etc/passwd", "a name from the root"),
        ("leading_backslash", "\\\\sub.cfg", "a backslash first"),
        ("drive", "c:sub.cfg", "a drive"),
        ("stream", "sub.cfg:x", "a colon"),
    ):
        yield make(
            f"cfg.cmd.exec_refused_{label}",
            "CFG-04",
            f"exec of {name!r}: {doc}",
            f"exec {name}\nkprec after\n".encode(),
            calls(local("after")),
            printed=console(f'{name}: a name with "..", ":" or a leading slash is not allowed'),
            was="accept-unsafe",
            more=nested,
        )
    # bind
    yield make(
        "cfg.cmd.bind",
        "CFG-04",
        "a key bound, then asked for",
        b'bind F5 "kprec k"\nbind F5\nunbind F5\nbind F5\n',
        "-",
        printed=console('"F5" = "kprec k"', '"F5" = ""'),
    )
    yield make(
        "cfg.cmd.bind_bad_key",
        "CFG-04",
        "a key that is not a key",
        b"bind cfgc_nokey kprec a\n",
        "-",
        printed=console('"cfgc_nokey" isn\'t a valid key'),
    )
    yield make(
        "cfg.cmd.bind_alone",
        "CFG-04",
        "bind with no key",
        b"bind\n",
        "-",
        printed=console("bind <key> [command] : attach a command to a key"),
    )
    yield make(
        "cfg.cmd.bind_words",
        "CFG-04",
        "a bind of several words joined",
        b"bind F6 kprec a b\nbind F6\nunbind F6\n",
        "-",
        printed=console('"F6" = "kprec a b"'),
    )
    yield make(
        "cfg.cmd.bind_several",
        "CFG-04",
        "twenty-five binds of different keys, as a config file has them",
        "".join(f'bind {k} "kprec {k}"\n' for k in "abcdefghijklmnopqrstuvwxy").encode()
        + b"bind m\nbind y\n"
        + "".join(f"unbind {k}\n" for k in "abcdefghijklmnopqrstuvwxy").encode(),
        "-",
        printed=console('"m" = "kprec m"', '"y" = "kprec y"'),
    )


# ---- CFG-05: where the text comes from ----

LOCAL_ONLY = (
    ("unbind F7", "unbind", "F7"),
    ("unbindall", "unbindall", ""),
    ("map cfgs_none", "map", "cfgs_none"),
    ("gamemap cfgs_none", "gamemap", "cfgs_none"),
    ("demomap cfgs_none", "demomap", "cfgs_none"),
    ("link cfgs/ elsewhere/", "link", "cfgs/ elsewhere/"),
    ("nextserver", "nextserver", ""),
    ("log_file 1", "log_file", "1"),
    ("log_max_mb 1024", "log_max_mb", "1024"),
    ("vid_ref gl", "vid_ref", "gl"),
    ("gl_driver cfgs_none", "gl_driver", "cfgs_none"),
    ("cl_animlog 1", "cl_animlog", "1"),
    ("s_capture 1", "s_capture", "1"),
    ("maxentities 4096", "maxentities", "4096"),
)


def source_cases() -> Iterator[Case]:
    text = b"kprec a\n"
    yield make("cfg.source.loose", "CFG-05", "exec of a loose file: the player's text", text, calls(local("a")))
    yield make(
        "cfg.source.pak",
        "CFG-05",
        "exec of a file in a pak: the player's text",
        text,
        calls(local("a")),
        mode="pak",
    )
    yield make(
        "cfg.source.downloaded_pak",
        "CFG-05",
        "exec of a config file of a downloaded pak: the server's text",
        text,
        calls(server("a")),
        mode="dl",
    )
    for entry in ("default.cfg", "autoexec", "readme", "maps/x.cfg", "tools/run.bat", "x.sh", "a.b.c", "UPPER.CFG"):
        label = entry.replace("/", "_").replace(".", "_").lower()
        yield make(
            f"cfg.source.downloaded_{label}",
            "CFG-05",
            f"exec of {entry}, a file of a downloaded pak that is not a download type: the server's text",
            text,
            calls(server("a")),
            mode="dl",
            entry=entry,
        )
    yield make(
        "cfg.source.from_the_server_loose",
        "CFG-05",
        "the server's text execs a loose file: the file's text is the server's",
        text,
        calls(server("a")),
        server=True,
    )
    yield make(
        "cfg.source.from_the_server_pak",
        "CFG-05",
        "the server's text execs a file of a pak",
        text,
        calls(server("a")),
        mode="pak",
        server=True,
    )
    yield make(
        "cfg.source.from_the_server_downloaded",
        "CFG-05",
        "the server's text execs a config file of a downloaded pak",
        text,
        calls(server("a")),
        mode="dl",
        server=True,
    )
    yield make(
        "cfg.source.loose_over_downloaded",
        "CFG-05",
        "a loose file and a downloaded pak's config file of one name: the loose file is read, as the player's text",
        text,
        calls(local("loose")),
        mode="dl",
        more={"main.cfg": b"kprec loose\n"},
    )
    yield make(
        "cfg.source.nested_in_downloaded",
        "CFG-05",
        "a downloaded pak's config file execs a loose file: its text is the server's",
        b"kprec 1\nexec sub.cfg\nkprec 3\n",
        calls(server("1"), server("2"), server("3")),
        mode="dl",
        more={"sub.cfg": b"kprec 2\n"},
    )
    yield make(
        "cfg.source.markers_dropped_local",
        "CFG-05",
        "the marker bytes of the buffer in a file are dropped: the lines stay the player's text",
        b"kprec a\x01\nkprec b\x01kprec c\n\x02kprec d\n",
        calls(local("a"), local("bkprec", "c"), local("d")),
    )
    yield make(
        "cfg.source.markers_dropped_downloaded",
        "CFG-05",
        "a downloaded pak's text cannot mark itself as the player's: every line is the server's",
        b"kprec a\n\x02kprec b\n\x02\x02kprec c\n",
        calls(server("a"), server("b"), server("c")),
        mode="dl",
    )
    yield make(
        "cfg.source.alias_of_the_server",
        "CFG-05",
        "an alias a downloaded pak's text defines runs as the server's text when the player's text runs it",
        b"alias cfgs_a kprec x\n",
        calls(server("x")),
        mode="dl",
        then="cfgs_a",
    )
    yield make(
        "cfg.source.alias_of_the_player",
        "CFG-05",
        "an alias the player's text defines runs as the player's text",
        b"alias cfgs_b kprec y\n",
        calls(local("y")),
        then="cfgs_b",
    )
    yield make(
        "cfg.source.alias_of_the_player_run_by_the_server",
        "CFG-05",
        "an alias the player's text defines runs as the server's text when the server's text runs it",
        b"alias cfgs_c kprec z\n",
        calls(server("z")),
        then="cfgs_c",
        then_server=True,
    )
    yield make(
        "cfg.source.exec_by_alias_of_the_server",
        "CFG-05",
        "an alias of the server's that execs a loose file: that file's text is the server's",
        b"alias cfgs_d exec sub.cfg\n",
        calls(server("2")),
        mode="dl",
        then="cfgs_d",
        more={"sub.cfg": b"kprec 2\n"},
    )
    yield make(
        "cfg.source.player_text_after",
        "CFG-05",
        "the player's text that follows a downloaded pak's text is the player's",
        b"kprec a\n",
        calls(server("a"), local("b")),
        mode="dl",
        then="kprec b",
    )
    # what the server's text may not use
    for line, command, args in LOCAL_ONLY:
        shown = f"{command} {args}" if args else command
        yield make(
            f"cfg.source.refused_{command}",
            "CFG-05",
            f"{line!r} in a downloaded pak's text: a command only the player may use; the next line runs",
            f"{line}\nkprec next\n".encode(),
            calls(server("next")),
            mode="dl",
            printed=console(f"{command} can only be used locally: {shown}"),
            was="n/a",
        )
    yield make(
        "cfg.source.refused_set",
        "CFG-05",
        "set of a cvar only the player may set, in a downloaded pak's text: refused; the next line runs",
        b"set log_max_mb 1024\nkprec next\n",
        calls(server("next")),
        mode="dl",
        printed=console("log_max_mb can only be used locally: set log_max_mb 1024"),
        was="n/a",
    )
    yield make(
        "cfg.source.refused_from_the_server",
        "CFG-05",
        "the server's text execs a loose file that uses a command only the player may: refused",
        b"unbindall\nkprec next\n",
        calls(server("next")),
        printed=console("unbindall can only be used locally: unbindall"),
        server=True,
        was="n/a",
    )
    yield make(
        "cfg.source.refused_case",
        "CFG-05",
        "a command only the player may use, in other letters",
        b"UnbindAll\nkprec next\n",
        calls(server("next")),
        mode="dl",
        printed=console("UnbindAll can only be used locally: UnbindAll"),
        was="n/a",
    )
    yield make(
        "cfg.source.refused_with_control_characters",
        "CFG-05",
        "a refused command's arguments are shown without control characters",
        b"map cfgs\x07none\x1bx\nkprec next\n",
        calls(server("next")),
        mode="dl",
        printed=console("map can only be used locally: map cfgsnonex"),
        was="n/a",
    )
    yield make(
        "cfg.source.player_may",
        "CFG-05",
        "the player's text may use unbind",
        b'bind F7 "kprec b"\nunbind F7\nbind F7\n',
        "-",
        printed=console('"F7" = ""'),
    )
    yield make(
        "cfg.source.server_bind",
        "CFG-05",
        "a bind in a downloaded pak's text with no server connected: refused, as a server's binding lasts only while "
        "the player is on that server (the client scenes have the binds a connected server makes)",
        b'bind F8 "kprec b"\nbind F8\n',
        "-",
        printed=console('"F8" is not bound'),
        mode="dl",
    )
    yield make(
        "cfg.source.server_bind_empty",
        "CFG-05",
        "a bind of nothing in the server's text",
        b'bind F9 ""\nbind F9\n',
        "-",
        printed=console('"F9" is not bound'),
        mode="dl",
    )
    yield make(
        "cfg.source.set_by_the_server",
        "CFG-05",
        "the server's text sets a cvar and the player's text reads it",
        b"set cfgs_v 1\n",
        calls(local("1")),
        mode="dl",
        then="kprec $cfgs_v",
    )


def asset_source_cases() -> Iterator[Case]:
    text = b"kprec a\n"
    yield make(
        "cfg.mem.local",
        "CFG-06",
        "exec of an asset a source supplies with the local origin: the player's text",
        text,
        calls(local("a")),
        mode="mem",
    )
    yield make(
        "cfg.mem.server",
        "CFG-06",
        "exec of an asset a source supplies with the server's origin (a config file only exec finds): the server's "
        "text",
        text,
        calls(server("a")),
        mode="mems",
    )
    yield make(
        "cfg.mem.server_from_the_server",
        "CFG-06",
        "the server's text execs a local asset of a source: the asset's text is the server's",
        text,
        calls(server("a")),
        mode="mem",
        server=True,
    )
    yield make(
        "cfg.mem.server_refused",
        "CFG-06",
        "a command only the player may use, in the text of a server-origin asset: refused, as in a downloaded pak's "
        "text",
        b"unbindall\nkprec next\n",
        calls(server("next")),
        mode="mems",
        printed=console("unbindall can only be used locally: unbindall"),
        was="n/a",
    )
    yield make(
        "cfg.mem.server_markers_dropped",
        "CFG-06",
        "the text of a server-origin asset cannot mark itself as the player's: every line is the server's",
        b"kprec a\n\x02kprec b\n",
        calls(server("a"), server("b")),
        mode="mems",
    )
    yield make(
        "cfg.mem.server_alias",
        "CFG-06",
        "an alias the text of a server-origin asset defines runs as the server's text when the player's text runs it",
        b"alias cfgs_m kprec x\n",
        calls(server("x")),
        mode="mems",
        then="cfgs_m",
    )
    yield make(
        "cfg.mem.player_text_after",
        "CFG-06",
        "the player's text that follows a server-origin asset's text is the player's",
        text,
        calls(server("a"), local("b")),
        mode="mems",
        then="kprec b",
    )
    yield make(
        "cfg.mem.program_never",
        "CFG-06",
        "a server-origin asset named as a program library is found by no lookup, exec's included",
        text,
        "-",
        printed=console("couldn't exec main.dll"),
        mode="mems",
        entry="main.dll",
        was="n/a",
    )
    yield make(
        "cfg.mem.in_front_of_a_loose_file",
        "CFG-06",
        "a local asset of a source in front of a loose file of its name: the asset's text runs",
        text,
        calls(local("a")),
        mode="mem",
        more={"main.cfg": b"kprec loose\n"},
    )
    yield make(
        "cfg.mem.server_config_behind_a_loose_file",
        "CFG-06",
        "a server-origin config asset of a source in front of a loose file of its name: exec's first search reads the "
        "loose file, as it does before a downloaded pak's config file",
        text,
        calls(local("loose")),
        mode="mems",
        more={"main.cfg": b"kprec loose\n"},
    )
    yield make(
        "cfg.mem.read_server_pak",
        "CFG-06",
        "an asset made from one a pak that arrived by download holds declares the server's origin, and its text is "
        "the server's",
        text,
        calls(server("a")),
        mode="dl",
        entry="players/skinfolder.txt",
        run="made.cfg",
        assets=spec(read("made.cfg", LOCAL, "players/skinfolder.txt"), src(0)),
    )
    yield make(
        "cfg.mem.read_local_file",
        "CFG-06",
        "an asset made from a local file declares the local origin, and its text is the player's",
        text,
        calls(local("a")),
        mode="loose",
        entry="plain.cfg",
        run="made.cfg",
        assets=spec(read("made.cfg", LOCAL, "plain.cfg"), src(0)),
    )
    yield make(
        "cfg.mem.link_tmp",
        "CFG-06",
        "a link to a loose .tmp file runs as the server's text, with a source's list in place",
        text,
        calls(server("a")),
        mode="mem",
        entry="empty.cfg",
        run="lnk/x.tmp",
        link="lnk/",
        more={"linked/x.tmp": text},
        assets=spec(memfile("empty.cfg", LOCAL, "mem.dat"), src(0)),
    )


def cases() -> Iterator[Case]:
    yield from asset_source_cases()
    yield from line_end_cases()
    yield from length_cases()
    yield from token_cases()
    yield from command_cases()
    yield from source_cases()
