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
# ruff: noqa: PLR2004
"""wav.py: RIFF / WAVE sound files as the engine reads them: the chunks (fmt, data, cue, LIST), a builder for each, the
WAVE_FORMAT_EXTENSIBLE form, and a checker that states what the whole-file check (SND_WavInfo) must make of a file: its
values, or why it is refused, and the floats the samples become."""

import struct
from collections.abc import Sequence
from dataclasses import dataclass

from loaders.formats.common import f32

SND_MIN_RATE, SND_MAX_RATE = 1000, 192000
SND_MAX_FRAMES = 64 * 1024 * 1024
SND_RETAIL_MAX_RATE = 44100
PCM, FLOAT, EXTENSIBLE = 1, 3, 0xFFFE
GUID_TAIL = bytes([0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71])
INT32_MAX = 2**31 - 1


def le32(v: int) -> bytes:
    return struct.pack("<I", v & 0xFFFFFFFF)


def chunk(ident: bytes, data: bytes, *, length: int | None = None, pad: bool = True) -> bytes:
    """a chunk: the id, the length (the data's unless given), the data, and a zero byte when the data is odd"""
    out = ident + le32(len(data) if length is None else length) + data
    return out + b"\0" if pad and len(data) % 2 else out


def fmt(
    tag: int = PCM,
    channels: int = 1,
    rate: int = 22050,
    bits: int = 16,
    *,
    align: int | None = None,
    byterate: int | None = None,
    size: int = 16,
    sub: int = PCM,
    valid_bits: int | None = None,
) -> bytes:
    """a fmt chunk of 16, 18 or 40 bytes (size). For tag 0xFFFE (WAVE_FORMAT_EXTENSIBLE) the size is 40: the extension
    holds the valid bits, a channel mask and the sub-format (sub) with the GUID tail"""
    if align is None:
        align = channels * bits // 8
    if byterate is None:
        byterate = (rate * align) & 0xFFFFFFFF
    body = struct.pack("<HHIIHH", tag, channels, rate, byterate, align, bits)
    if tag == EXTENSIBLE:
        size = 40
        body += (
            struct.pack("<HHI", 22, bits if valid_bits is None else valid_bits, 4) + struct.pack("<H", sub) + GUID_TAIL
        )
    elif size > len(body):
        body += bytes(size - len(body))
    return chunk(b"fmt ", body[:size] if tag != EXTENSIBLE else body)


def pcm_data(frames: int, channels: int = 1, bits: int = 16) -> bytes:
    """samples that differ from one to the next (a ramp that wraps), so a sample in the wrong place shows"""
    out = bytearray()
    for i in range(frames):
        for c in range(channels):
            v = (i * 37 + c * 101 + 5) % 256
            out += (
                bytes([v])
                if bits == 8
                else bytes([(v * 7) % 256, v])
                if bits == 16
                else bytes([v ^ 0x55, (v * 3) % 256, v])
                if bits == 24
                else bytes([v ^ 0x33, v ^ 0x44, (v * 5) % 256, v & 0x7F])
            )
    return bytes(out)


def float_data(values: Sequence[float]) -> bytes:
    return b"".join(struct.pack("<f", v) for v in values)


def data(samples: bytes, *, length: int | None = None) -> bytes:
    return chunk(b"data", samples, length=length)


def cue(start: int = 0, *, count: int = 1, size: int | None = None) -> bytes:
    """a cue chunk of cue points (28 bytes with one: the count and a point of 24 bytes whose last field is the start)"""
    body = struct.pack("<I", count) + struct.pack("<IIIIII", 1, start, 0x61746164, 0, 0, start)
    return chunk(b"cue ", body if size is None else body[:size])


def list_mark(length: int) -> bytes:
    """a LIST chunk the 1999 loader reads as a loop length: a label "mark" at byte 28 of the chunk, its length at 24"""
    body = b"adtl" + b"ltxt" + le32(20) + le32(1) + le32(length) + b"mark" + bytes(12)
    return chunk(b"LIST", body)


def wav(
    chunks: Sequence[bytes], *, riff_size: int | None = None, form: bytes = b"WAVE", ident: bytes = b"RIFF"
) -> bytes:
    """the file: RIFF, its size (the chunks' and the form's unless given), WAVE and the chunks"""
    body = form + b"".join(chunks)
    return ident + le32(len(body) if riff_size is None else riff_size) + body


def simple(
    frames: int = 8,
    channels: int = 1,
    rate: int = 22050,
    bits: int = 16,
    *,
    tag: int = PCM,
    extra: Sequence[bytes] = (),
) -> bytes:
    """a file of a fmt chunk, the extra chunks, and the data: a ramp of frames samples"""
    samples = (
        float_data([(i % 7 - 3) / 4.0 for i in range(frames * channels)])
        if tag == FLOAT
        else pcm_data(frames, channels, bits)
    )
    return wav([fmt(tag, channels, rate, bits), *extra, data(samples)])


# ---- what the whole-file check must make of a file ----


@dataclass
class Info:
    format: int
    channels: int
    rate: int
    bits: int
    frames: int
    loopstart: int
    dataofs: int
    retail: int


def u16(d: bytes, p: int) -> int:
    return int(struct.unpack_from("<H", d, p)[0])


def u32(d: bytes, p: int) -> int:
    return int(struct.unpack_from("<I", d, p)[0])


def check(d: bytes) -> Info | str:  # noqa: C901, PLR0911, PLR0912, PLR0915
    """the values the check gives a file, or the key of the reason it refuses it: not_wav, length, truncated, no_fmt,
    short_fmt, extensible, codec, valid_bits, channels, bits, align, rate, no_data, whole, no_samples, frames, cue,
    loop_start, loop_end, riff_size"""
    n = len(d)
    if n < 12 or d[:4] != b"RIFF" or d[8:12] != b"WAVE":
        return "not_wav"
    fmt_at = cue_at = mark_at = -1
    fmtlen = cuelen = datapos = -1
    datalen = 0
    p = 12
    while p + 8 <= n:
        clen = u32(d, p + 4)
        if clen >= 2**31:
            return "length"
        ident = d[p : p + 4]
        if ident == b"fmt " and fmt_at < 0:
            fmt_at, fmtlen = p + 8, clen
            if clen > n - p - 8:
                return "truncated"
        elif ident == b"data" and datapos < 0:
            datapos, datalen = p + 8, clen
        elif ident == b"cue " and cue_at < 0:
            cue_at, cuelen = p + 8, clen
            if clen > n - p - 8:
                return "truncated"
        elif ident == b"LIST" and cue_at >= 0 and mark_at < 0 and p + 32 <= n and d[p + 28 : p + 32] == b"mark":
            mark_at = p
        if clen > n - p - 8:
            break
        p += 8 + ((clen + 1) & ~1)
    if fmt_at < 0:
        return "no_fmt"
    if fmtlen < 16:
        return "short_fmt"
    tag, channels, rate = u16(d, fmt_at), u16(d, fmt_at + 2), u32(d, fmt_at + 4)
    align, bits = u16(d, fmt_at + 12), u16(d, fmt_at + 14)
    plain = tag
    if tag == EXTENSIBLE:
        if fmtlen < 40 or u16(d, fmt_at + 16) < 22:
            return "extensible"
        if d[fmt_at + 26 : fmt_at + 40] != GUID_TAIL or u16(d, fmt_at + 24) not in (PCM, FLOAT):
            return "codec"
        if u16(d, fmt_at + 18) != bits:
            return "valid_bits"
        tag = u16(d, fmt_at + 24)
    elif tag not in (PCM, FLOAT):
        return "codec"
    if channels < 1 or channels > 2:
        return "channels"
    if (tag == PCM and bits not in (8, 16, 24, 32)) or (tag == FLOAT and bits != 32):
        return "bits"
    if align != channels * bits // 8:
        return "align"
    if rate < SND_MIN_RATE or rate > SND_MAX_RATE:
        return "rate"
    if datapos < 0:
        return "no_data"
    if datalen > n - datapos:
        return "truncated"
    if datalen % align:
        return "whole"
    frames = datalen // align
    if not frames:
        return "no_samples"
    if frames > SND_MAX_FRAMES:
        return "frames"
    loopstart = -1
    if cue_at >= 0:
        if cuelen < 28:
            return "cue"
        loopstart = u32(d, cue_at + 24)
        if loopstart >= frames:
            return "loop_start"
        if mark_at >= 0:
            looplen = u32(d, mark_at + 24)
            if looplen >= 2**31 or loopstart + looplen > frames:
                return "loop_end"
            if loopstart + looplen > 0:
                frames = loopstart + looplen
        if loopstart >= frames:
            loopstart = -1  # a loop of no samples (a mark of length 0): the sound plays once
    retail = int(plain == PCM and channels == 1 and bits in (8, 16) and rate <= SND_RETAIL_MAX_RATE)
    if retail and u32(d, 4) >= 2**31:
        return "riff_size"
    return Info(tag, channels, rate, bits, frames, loopstart, datapos, retail)


# the text the check gives for each key (a regular expression)
REASONS = {
    "not_wav": r"^not a WAV file",
    "length": r"has an impossible length",
    "truncated": r"^truncated: the (fmt|cue|data) chunk says",
    "no_fmt": r"^no fmt chunk$",
    "short_fmt": r"^the fmt chunk is \d+ bytes, at least 16 are needed$",
    "extensible": r"^WAVE_FORMAT_EXTENSIBLE with a short fmt chunk$",
    "codec": r"^unsupported codec: ",
    "valid_bits": r"valid bits in \d+-bit samples are not supported",
    "channels": r"^\d+ channels: only mono and stereo are supported$",
    "bits": r"^unsupported sample size: ",
    "align": r"^inconsistent fmt chunk: block align",
    "rate": r"^sample rate -?\d+ Hz is outside 1000\.\.192000$",
    "no_data": r"^no data chunk$",
    "whole": r"is not a whole number of \d+-byte sample frames$",
    "no_samples": r"^no samples$",
    "frames": r"sample frames: more than 67108864$",
    "cue": r"^the cue chunk is \d+ bytes, a cue point needs 28$",
    "loop_start": r"^loop start -?\d+ \(cue point\) is not inside the \d+ sample frames$",
    "loop_end": r"^loop end -?\d+ \(cue point \+ LIST mark length\) is past the end",
    "riff_size": r"^the RIFF size \(\d+\) is 0x80000000 or more: a mono 8 or 16 bit file with it cannot be read$",
}


def floats(d: bytes, info: Info) -> bytes:
    """the samples as the float array the loader makes of them (little-endian float32 bytes): 8 bit (s - 128) / 128, 16
    bit / 32768, 24 bit / 8388608, 32 bit PCM / 2 ** 31, float as it is"""
    out = bytearray()
    s = d[info.dataofs :]
    for i in range(info.frames * info.channels):
        if info.format == FLOAT:
            out += s[i * 4 : i * 4 + 4]
            continue
        if info.bits == 8:
            v = (s[i] - 128) / 128.0
        elif info.bits == 16:
            v = struct.unpack_from("<h", s, i * 2)[0] / 32768.0
        elif info.bits == 24:
            raw = s[i * 3] | s[i * 3 + 1] << 8 | s[i * 3 + 2] << 16
            v = (raw - 0x1000000 if raw & 0x800000 else raw) / 8388608.0
        else:
            v = struct.unpack_from("<i", s, i * 4)[0] / 2147483648.0
        out += struct.pack("<f", f32(v))
    return bytes(out)
