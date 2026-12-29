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
"""text.py: config text, the files exec reads: lines with the line ends a file may have, the sizes the tokenizer has
(and the size of Kingpin 1.21's command buffer), and the way the engine loader (`config` in engine.c) writes what ran:
each call of its test command `kprec` as source[rest](arguments), the source L (the player's text) or S (the server's
text), with every character outside letters, digits and `_./$:=@+*-` written as %XX."""

from collections.abc import Sequence

MAX_STRING_CHARS = 1024  # a line of text, and a line after the macros are expanded, is shorter than this
MAX_STRING_TOKENS = 80  # the tokens of a line, the command's name too
MAX_TOKEN_CHARS = 128  # a word of this many characters comes out empty; a quoted string is cut to one less
BUFFER_SIZE_121 = 16384  # Kingpin 1.21's command buffer, which refused text that did not fit (the engine's grows)
ALIAS_LOOP_COUNT = 1024  # the player's own text expands fewer aliases than this in one pass of the buffer
ALIAS_LOOP_COUNT_REMOTE = 16  # text the connected server sent expands fewer aliases than this in one pass

SAFE = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./$:=@+*-")


def escaped(text: str) -> str:
    """text as the loader writes it: the bytes outside SAFE as %XX"""
    return "".join(c if c in SAFE else "".join(f"%{b:02X}" for b in c.encode("utf-8")) for c in text)


def call(source: str, *args: str, rest: str | None = None) -> str:
    """one call of the test command: the source (L or S), the text after its name (the arguments joined with a space
    when not given) and its arguments"""
    text = " ".join(args) if rest is None else rest
    return f"{source}[{escaped(text)}]({','.join(escaped(a) for a in args)})"


def calls(*items: str) -> str:
    """the calls the loader reports, '-' for none"""
    return ",".join(items) or "-"


def console(*lines: str) -> str:
    """what the loader reports of the lines printed: each line's end is a space, a quote or backslash a space"""
    return "".join(line.replace('"', " ").replace("\\", " ") + " " for line in lines)


def lines(rows: Sequence[str], eol: str = "\n", *, final: bool = True) -> bytes:
    """a config file of these lines, with the line end given, and one after the last line unless final is False"""
    return (eol.join(rows) + (eol if final else "")).encode("latin-1")
