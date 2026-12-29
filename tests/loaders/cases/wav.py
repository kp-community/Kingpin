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
"""wav.py: WAV files on the engine's sound readers: the whole-file check every WAV passes (SND_WavInfo, with the floats
SND_WavFloats makes) in kploader, and the sound loader (S_LoadSound: the 1999 path for a mono 8 or 16 bit PCM file, the
float path for the rest) in the headless host; and the refusals of the Ogg Vorbis reader."""

import struct
from collections.abc import Iterator, Sequence

from loaders.cases import Case, Expect, Ok, Refuse
from loaders.formats import wav
from loaders.formats.common import f32, pixel_hash
from loaders.formats.wav import Info

STEREO, MAX_RETAIL_BITS = 2, 16
PREFIX = r"sound/gen/c\d+\.(wav|ogg): rejected: "


def engine_fields(info: Info, rate: int, *, loadas8: bool) -> dict[str, str]:
    """what S_LoadSound leaves in the cache of a checked file when the mixer runs at rate (dma.speed)"""
    if info.retail:
        step = f32(info.rate / rate)  # the 1999 path: float arithmetic, 8 bit when s_loadas8bit says so
        length = int(f32(info.frames / step))
        loop = info.loopstart if info.loopstart == -1 else int(f32(info.loopstart / step))
        if loop >= length:
            loop = -1  # rounding left the loop no samples: it is dropped
        return {
            "length": str(length),
            "width": "1" if loadas8 else str(info.bits // 8),
            "loopstart": str(loop),
            "speed": str(rate),
            "stereo": "0",
        }
    frames = info.frames
    loop = info.loopstart
    if info.rate != rate:
        frames = max(1, int(info.frames * rate // info.rate))
        if loop >= 0:
            loop = min(int(loop * rate / info.rate), frames - 1)
    return {
        "length": str(frames),
        "width": "2",
        "loopstart": str(loop),
        "speed": str(rate),
        "stereo": str(info.channels - 1),
    }


def in_line(reason: str) -> str:
    """the reason's pattern as the engine's line holds it: after "rejected: ", with a newline (a space) at its end"""
    body = reason[1:] if reason.startswith("^") else ".*" + reason
    return body[:-1] + r"\s*$" if body.endswith("$") else body + ".*"


def sound(
    name: str,
    part: str,
    doc: str,
    data: bytes,
    was: str = "accept",
    *,
    known: str = "",
    engine: bool = True,
    engine_is: Expect | None = None,
) -> Case:
    """a file, what the whole-file check makes of it (kploader) and, for a file it takes, what the sound loader keeps
    (the host)"""
    got = wav.check(data)
    ref: Expect
    eng: Expect | None = None
    if isinstance(got, str):
        ref = Refuse(wav.REASONS[got])
        eng = Refuse(PREFIX + in_line(wav.REASONS[got]))
    else:
        ref = Ok(
            {
                "format": str(got.format),
                "channels": str(got.channels),
                "rate": str(got.rate),
                "bits": str(got.bits),
                "frames": str(got.frames),
                "loopstart": str(got.loopstart),
                "dataofs": str(got.dataofs),
                "retail": str(got.retail),
                "floats": pixel_hash(wav.floats(data, got)),
            }
        )
        eng = Ok(engine_fields(got, SPEED, loadas8=LOADAS8))
    return Case(
        name,
        part,
        doc,
        data,
        ref,
        was,
        engine=(engine_is or eng) if engine else None,
        was_engine=was,
        loader="wav",
        engine_loader="sound",
        folder="sound/gen",
        ext="wav",
        known=known,
    )


# the host's mixer: dma.speed and s_loadas8bit
SPEED = 22050
LOADAS8 = False


def header_cases() -> Iterator[Case]:
    good = wav.simple(8)
    yield sound("wav.header.valid", "WAV-01", "a mono 16-bit file of 8 samples at 22050 Hz", good)
    for n in (0, 4, 11):
        yield sound(f"wav.header.length_{n}", "WAV-01", f"the first {n} bytes of a WAV", good[:n], "accept-unsafe")
    yield sound("wav.header.length_12", "WAV-01", "a RIFF and WAVE header and nothing after it", good[:12], "drop")
    yield sound("wav.header.length_19", "WAV-01", "a header and 7 bytes: not a whole chunk header", good[:19], "drop")
    yield sound(
        "wav.header.not_riff",
        "WAV-01",
        "a file whose first four bytes are RIFX",
        wav.wav([wav.fmt(), wav.data(wav.pcm_data(8))], ident=b"RIFX"),
        "drop",
    )
    yield sound(
        "wav.header.not_wave",
        "WAV-01",
        "a RIFF file whose form is AVI ",
        wav.wav([wav.fmt(), wav.data(wav.pcm_data(8))], form=b"AVI "),
        "drop",
    )
    for label, size in (
        ("size_zero", 0),
        ("size_small", 10),
        ("size_over_file", 100000),
        ("size_int_max", wav.INT32_MAX),
    ):
        yield sound(
            f"wav.header.riff_{label}",
            "WAV-01",
            f"a file whose RIFF size is {size}",
            wav.wav([wav.fmt(), wav.data(wav.pcm_data(8))], riff_size=size),
        )
    # the 1999 walk of a mono 8 or 16 bit file reads the RIFF size as a signed length, so the check refuses it there;
    # a file the float path plays does not read it
    for size in (0x80000000, 0xFFFFFFFF):
        yield sound(
            f"wav.header.riff_size_{size:x}",
            "WAV-01",
            f"a mono 16-bit file whose RIFF size is {size:#x}: refused",
            wav.wav([wav.fmt(), wav.data(wav.pcm_data(8))], riff_size=size),
            "drop",
        )
        yield sound(
            f"wav.header.riff_size_{size:x}_stereo",
            "WAV-01",
            f"a stereo file whose RIFF size is {size:#x}: the float path does not read it",
            wav.wav([wav.fmt(channels=2), wav.data(wav.pcm_data(8, 2))], riff_size=size),
            "drop",
        )
    yield sound("wav.header.trailing", "WAV-01", "bytes after the last chunk", good + bytes(20))


def chunk_cases() -> Iterator[Case]:
    samples = wav.pcm_data(8)
    fmt_chunk, data_chunk = wav.fmt(), wav.data(samples)
    yield sound(
        "wav.chunks.list_first",
        "WAV-02",
        "a LIST chunk before the fmt chunk",
        wav.wav([wav.chunk(b"LIST", b"INFOabcd"), fmt_chunk, data_chunk]),
    )
    yield sound(
        "wav.chunks.other_between",
        "WAV-02",
        "chunks of other names between fmt and data",
        wav.wav([fmt_chunk, wav.chunk(b"fact", bytes(4)), wav.chunk(b"junk", bytes(10)), data_chunk]),
    )
    yield sound(
        "wav.chunks.odd_with_pad",
        "WAV-02",
        "an odd chunk followed by its pad byte",
        wav.wav([fmt_chunk, wav.chunk(b"junk", bytes(3)), data_chunk]),
    )
    yield sound(
        "wav.chunks.odd_without_pad",
        "WAV-02",
        "an odd chunk with no pad byte: the next chunk is read from the wrong place",
        wav.wav([fmt_chunk, wav.chunk(b"junk", bytes(3), pad=False), data_chunk]),
        "accept-unsafe",
    )
    yield sound(
        "wav.chunks.odd_data",
        "WAV-02",
        "an odd 8-bit data chunk with its pad byte",
        wav.wav([wav.fmt(bits=8), wav.data(wav.pcm_data(7, 1, 8))]),
    )
    yield sound(
        "wav.chunks.data_before_fmt", "WAV-02", "the data chunk before the fmt chunk", wav.wav([data_chunk, fmt_chunk])
    )
    yield sound(
        "wav.chunks.two_fmt",
        "WAV-02",
        "two fmt chunks: the first is read",
        wav.wav([fmt_chunk, wav.fmt(rate=8000), data_chunk]),
    )
    yield sound(
        "wav.chunks.two_data",
        "WAV-02",
        "two data chunks: the first is read",
        wav.wav([fmt_chunk, data_chunk, wav.data(wav.pcm_data(3))]),
    )
    yield sound(
        "wav.chunks.zero_length_chunk",
        "WAV-02",
        "a chunk of no data between fmt and data",
        wav.wav([fmt_chunk, wav.chunk(b"junk", b""), data_chunk]),
    )
    for label, length in (("2_31", 2**31), ("max", 0xFFFFFFFF), ("2_31_less_1", wav.INT32_MAX)):
        yield sound(
            f"wav.chunks.length_{label}",
            "WAV-02",
            f"a chunk before fmt whose length is {length:#x}",
            wav.wav([wav.chunk(b"junk", bytes(4), length=length), fmt_chunk, data_chunk]),
            "accept-unsafe",
        )
    yield sound(
        "wav.chunks.long_before_fmt",
        "WAV-02",
        "a chunk longer than the file before fmt: the walk stops there",
        wav.wav([wav.chunk(b"junk", bytes(4), length=1000), fmt_chunk, data_chunk]),
        "accept-unsafe",
    )
    yield sound(
        "wav.chunks.fmt_past_file",
        "WAV-02",
        "a fmt chunk longer than the file",
        wav.wav([wav.chunk(b"fmt ", fmt_chunk[8:], length=5000), data_chunk]),
        "accept-unsafe",
    )
    yield sound(
        "wav.chunks.data_past_file",
        "WAV-02",
        "a data chunk longer than the file",
        wav.wav([fmt_chunk, wav.data(samples, length=len(samples) + 100)]),
        "accept-unsafe",
    )
    yield sound(
        "wav.chunks.header_cut",
        "WAV-02",
        "5 bytes after the last chunk: not a chunk header",
        wav.wav([fmt_chunk, data_chunk]) + bytes(5),
    )
    yield sound("wav.chunks.no_data", "WAV-09", "a fmt chunk and no data chunk", wav.wav([fmt_chunk]), "drop")
    yield sound("wav.chunks.no_fmt", "WAV-03", "a data chunk and no fmt chunk", wav.wav([data_chunk]), "drop")


def format_cases() -> Iterator[Case]:
    samples = wav.pcm_data(8)
    data = wav.data(samples)
    for size in (16, 18, 40):
        yield sound(
            f"wav.fmt.size_{size}", "WAV-03", f"a fmt chunk of {size} bytes", wav.wav([wav.fmt(size=size), data])
        )
    for size in (0, 8, 14, 15):
        yield sound(
            f"wav.fmt.size_{size}",
            "WAV-03",
            f"a fmt chunk of {size} bytes",
            wav.wav([wav.chunk(b"fmt ", wav.fmt()[8 : 8 + size]), data]),
            "accept",
            known="D-10",
        )
    yield sound(
        "wav.fmt.extensible_pcm",
        "WAV-04",
        "WAVE_FORMAT_EXTENSIBLE with a PCM sub-format",
        wav.wav([wav.fmt(wav.EXTENSIBLE), data]),
        "drop",
    )
    yield sound(
        "wav.fmt.extensible_float",
        "WAV-04",
        "WAVE_FORMAT_EXTENSIBLE with a float sub-format",
        wav.wav([wav.fmt(wav.EXTENSIBLE, bits=32, sub=wav.FLOAT), wav.data(wav.float_data([0.5] * 8))]),
        "drop",
    )
    yield sound(
        "wav.fmt.extensible_other_sub",
        "WAV-04",
        "WAVE_FORMAT_EXTENSIBLE with sub-format 0x55 (MP3)",
        wav.wav([wav.fmt(wav.EXTENSIBLE, sub=0x55), data]),
        "drop",
    )
    yield sound(
        "wav.fmt.extensible_valid_bits",
        "WAV-04",
        "WAVE_FORMAT_EXTENSIBLE whose valid bits are not the sample size",
        wav.wav([wav.fmt(wav.EXTENSIBLE, valid_bits=12), data]),
        "drop",
    )
    yield sound(
        "wav.fmt.extensible_short",
        "WAV-04",
        "WAVE_FORMAT_EXTENSIBLE in a fmt chunk of 18 bytes",
        wav.wav([wav.chunk(b"fmt ", wav.fmt(size=18)[8:].replace(b"\x01\x00", b"\xfe\xff", 1)), data]),
        "drop",
    )
    yield sound(
        "wav.fmt.float",
        "WAV-04",
        "a 32-bit float file",
        wav.wav([wav.fmt(wav.FLOAT, bits=32), wav.data(wav.float_data([(i % 5 - 2) / 3 for i in range(8)]))]),
        "drop",
    )
    yield sound(
        "wav.fmt.float_stereo",
        "WAV-04",
        "a stereo 32-bit float file at 48000 Hz",
        wav.wav([wav.fmt(wav.FLOAT, 2, 48000, 32), wav.data(wav.float_data([(i % 5 - 2) / 3 for i in range(16)]))]),
        "drop",
    )
    for tag, label in ((0x55, "mp3"), (2, "adpcm"), (0, "zero"), (0x11, "ima"), (0x7FFF, "other")):
        yield sound(
            f"wav.fmt.tag_{label}",
            "WAV-04",
            f"a file whose format tag is {tag:#x}",
            wav.wav([wav.fmt(tag), data]),
            "drop",
        )


def channel_cases() -> Iterator[Case]:
    for channels in (1, 2):
        yield sound(
            f"wav.channels.{channels}",
            "WAV-05",
            f"{channels} channel(s), 16 bits",
            wav.simple(8, channels),
            "drop" if channels == STEREO else "accept",
        )
    for channels in (0, 3, 6, 65535):
        yield sound(
            f"wav.channels.{channels}",
            "WAV-05",
            f"a header that says {channels} channels",
            wav.wav([wav.fmt(channels=channels, align=2), wav.data(wav.pcm_data(8))]),
            "drop",
        )


def bits_cases() -> Iterator[Case]:
    for bits in (8, 16, 24, 32):
        yield sound(
            f"wav.bits.{bits}",
            "WAV-06",
            f"mono, {bits} bits",
            wav.simple(8, 1, 22050, bits),
            "accept" if bits <= MAX_RETAIL_BITS else "accept-unsafe",
        )
        yield sound(f"wav.bits.{bits}_stereo", "WAV-06", f"stereo, {bits} bits", wav.simple(8, 2, 22050, bits), "drop")
    for bits in (0, 4, 12, 64):
        yield sound(
            f"wav.bits.{bits}_bad",
            "WAV-06",
            f"a header that says {bits} bits",
            wav.wav([wav.fmt(bits=bits, align=2), wav.data(wav.pcm_data(8))]),
            "accept-unsafe",
        )
    for bits in (16, 64):
        yield sound(
            f"wav.bits.float_{bits}",
            "WAV-06",
            f"a float file of {bits} bits",
            wav.wav([wav.fmt(wav.FLOAT, bits=bits), wav.data(bytes(32))]),
            "drop",
        )


def align_cases() -> Iterator[Case]:
    samples = wav.pcm_data(8)
    yield sound("wav.align.right", "WAV-07", "a block align of channels times bytes", wav.simple(8))
    for align in (0, 1, 3, 4, 0xFFFF):
        yield sound(
            f"wav.align.{align}",
            "WAV-07",
            f"a mono 16-bit file whose block align is {align}",
            wav.wav([wav.fmt(align=align), wav.data(samples)]),
            "accept",
            known="D-10",
        )
    yield sound(
        "wav.align.byte_rate_ignored",
        "WAV-07",
        "a byte rate that is wrong (not read)",
        wav.wav([wav.fmt(byterate=1), wav.data(samples)]),
    )


def rate_cases() -> Iterator[Case]:
    for rate in (11025, 22050, 44100, 48000, 1000, 8000, 96000, 192000, 12345):
        yield sound(f"wav.rate.{rate}", "WAV-08", f"mono 16-bit at {rate} Hz", wav.simple(8, 1, rate))
    for rate in (999, 192001, 500000):
        yield sound(
            f"wav.rate.{rate}", "WAV-08", f"mono 16-bit at {rate} Hz", wav.simple(8, 1, rate), "accept", known="D-10"
        )
    for rate in (0, 1, 0xFFFFFFFF):
        yield sound(f"wav.rate.{rate}", "WAV-08", f"mono 16-bit at {rate} Hz", wav.simple(8, 1, rate), "accept-unsafe")
    for rate in (44100, 44101):
        for bits in (8, 16):
            for channels in (1, 2):
                yield sound(
                    f"wav.retail.{rate}_{bits}_{channels}",
                    "WAV-08",
                    f"{channels} channel(s), {bits} bits, {rate} Hz: the 1999 path or the float path",
                    wav.simple(8, channels, rate, bits),
                    "accept" if channels == 1 else "drop",
                )


def data_cases() -> Iterator[Case]:
    yield sound("wav.data.one_frame", "WAV-09", "one sample", wav.simple(1))
    yield sound("wav.data.one_frame_8bit", "WAV-09", "one 8-bit sample", wav.simple(1, 1, 22050, 8))
    yield sound("wav.data.odd_8bit", "WAV-09", "an odd number of 8-bit samples", wav.simple(131, 1, 22050, 8))
    yield sound("wav.data.long", "WAV-09", "31 seconds of 8-bit mono at 8000 Hz", wav.simple(31 * 8000, 1, 8000, 8))
    yield sound(
        "wav.data.stereo_long",
        "WAV-09",
        "two seconds of 16-bit stereo at 22050 Hz",
        wav.simple(44100, 2, 22050, 16),
        "drop",
    )
    yield sound(
        "wav.data.empty",
        "WAV-09",
        "a data chunk of no samples",
        wav.wav([wav.fmt(), wav.data(b"")]),
        "accept",
        known="D-5",
    )
    for label, extra in (("16bit_odd", 1), ("16bit_3", 3)):
        yield sound(
            f"wav.data.not_whole_{label}",
            "WAV-09",
            f"a 16-bit data chunk of {extra} bytes over a whole number of samples",
            wav.wav([wav.fmt(), wav.data(wav.pcm_data(8) + bytes(extra))]),
            "accept",
            known="D-10",
        )
    yield sound(
        "wav.data.not_whole_stereo",
        "WAV-09",
        "a stereo 16-bit data chunk of 2 bytes over",
        wav.wav([wav.fmt(channels=2), wav.data(wav.pcm_data(8, 2) + bytes(2))]),
        "drop",
        known="D-10",
    )
    yield sound(
        "wav.data.longer_than_file",
        "WAV-09",
        "a data chunk that says 1000 bytes and holds 16",
        wav.wav([wav.fmt(), wav.data(wav.pcm_data(8), length=1000)]),
        "accept-unsafe",
    )
    yield sound(
        "wav.data.negative",
        "WAV-09",
        "a data chunk whose length is 0xffffffff",
        wav.wav([wav.fmt(), wav.data(wav.pcm_data(8), length=0xFFFFFFFF)]),
        "accept-unsafe",
    )
    yield sound(
        "wav.data.over_64m_frames",
        "WAV-09",
        "a data chunk of 64 M + 1 samples of 8 bits",
        wav.wav([wav.fmt(bits=8), wav.data(bytes(wav.SND_MAX_FRAMES + 1))]),
        "accept-unsafe",
        engine=False,
    )


def loop_cases() -> Iterator[Case]:
    n = 16
    base = [wav.fmt(rate=22050, bits=16)]
    body = wav.data(wav.pcm_data(n))

    def file(*mid: bytes, tail: Sequence[bytes] = ()) -> bytes:
        return wav.wav([*base, *mid, body, *tail])

    yield sound("wav.loop.no_cue", "WAV-10", "no cue chunk", file())
    yield sound("wav.loop.cue_0", "WAV-10", "a cue point at sample 0", file(wav.cue(0)))
    yield sound("wav.loop.cue_last", "WAV-10", "a cue point at the last sample", file(wav.cue(n - 1)))
    yield sound("wav.loop.cue_after_data", "WAV-10", "a cue chunk after the data", file(tail=[wav.cue(5)]))
    yield sound(
        "wav.loop.cue_mark",
        "WAV-10",
        "a cue point at 4 and a LIST mark of length 6",
        file(wav.cue(4), wav.list_mark(6)),
    )
    yield sound(
        "wav.loop.mark_to_end", "WAV-10", "a loop that ends at the last sample", file(wav.cue(4), wav.list_mark(n - 4))
    )
    yield sound(
        "wav.loop.mark_zero_from_0",
        "WAV-10",
        "a cue point at 0 and a mark of length 0: the whole sound plays",
        file(wav.cue(0), wav.list_mark(0)),
    )
    yield sound(
        "wav.loop.mark_zero_from_4",
        "WAV-10",
        "a cue point at 4 and a mark of length 0: the sound ends at 4 and plays once (its loop has no samples)",
        file(wav.cue(4), wav.list_mark(0)),
        "accept-unsafe",
    )
    # the 1999 path at 44100 Hz is halved to the mixer's 22050: a loop start on the last of an odd number of samples
    # rounds to the new length, and a sound of one sample to a length of 0; the loop is then dropped
    for frames, start in ((15, 14), (1, 0)):
        yield sound(
            f"wav.loop.halved_{frames}_from_{start}",
            "WAV-10",
            f"{frames} samples at 44100 Hz with a cue point at {start}: halving leaves the loop no samples",
            wav.wav([wav.fmt(rate=44100, bits=16), wav.cue(start), wav.data(wav.pcm_data(frames))]),
            "accept-unsafe",
        )
    yield sound(
        "wav.loop.mark_after_data",
        "WAV-10",
        "a LIST mark chunk after the data",
        file(wav.cue(4), tail=[wav.list_mark(3)]),
    )
    yield sound(
        "wav.loop.list_before_cue",
        "WAV-10",
        "a LIST mark chunk before the cue chunk (not read)",
        file(wav.list_mark(3), wav.cue(4)),
    )
    yield sound(
        "wav.loop.list_not_mark",
        "WAV-10",
        "a LIST chunk after the cue whose label is not mark",
        file(wav.cue(4), wav.chunk(b"LIST", b"adtl" + bytes(40))),
    )
    for start in (n, n + 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF):
        yield sound(
            f"wav.loop.start_{start:x}",
            "WAV-10",
            f"a cue point at {start:#x} in a sound of {n} samples",
            file(wav.cue(start)),
            "accept-unsafe",
        )
    for length in (n - 3, n, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF):
        yield sound(
            f"wav.loop.mark_{length:x}",
            "WAV-10",
            f"a cue point at 4 and a mark of length {length:#x}",
            file(wav.cue(4), wav.list_mark(length)),
            "drop",
        )
    for size in (0, 4, 27):
        yield sound(
            f"wav.loop.cue_size_{size}",
            "WAV-10",
            f"a cue chunk of {size} bytes",
            file(wav.cue(2, size=size)),
            "accept-unsafe",
        )
    yield sound(
        "wav.loop.cue_two_points", "WAV-10", "a cue chunk of two points: the first is read", file(wav.cue(3, count=2))
    )


# ---- Ogg ----


def ogg_page(payload: bytes, *, flags: int = 2, serial: int = 1, seq: int = 0, crc: int | None = None) -> bytes:
    """an Ogg page of one packet (a payload under 255 bytes), with its checksum"""
    head = b"OggS" + bytes([0, flags]) + struct.pack("<qIII", 0, serial, seq, 0) + bytes([1, len(payload)])
    page = head + payload
    value = ogg_crc(page) if crc is None else crc
    return page[:22] + struct.pack("<I", value) + page[26:]


def ogg_crc(data: bytes) -> int:
    """the checksum of an Ogg page (CRC-32, polynomial 0x04c11db7, not reflected, over the page with its checksum 0)"""
    r = 0
    for b in data:
        r ^= b << 24
        for _ in range(8):
            r = ((r << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if r & 0x80000000 else (r << 1) & 0xFFFFFFFF
    return r


def ogg(name: str, doc: str, data: bytes, reason: str) -> Case:
    return Case(
        name,
        "WAV-11",
        doc,
        data,
        Refuse(reason),
        "n/a",
        loader="ogg",
        folder="sound/gen",
        ext="ogg",
    )


def ogg_cases() -> Iterator[Case]:
    vorbis_head = b"\x01vorbis" + bytes(23)
    page = ogg_page(vorbis_head)
    yield ogg("wav.ogg.empty", "an empty file", b"", r"^not an Ogg file$")
    yield ogg("wav.ogg.text", "a text file", b"hello, this is not a sound", r"^not an Ogg file$")
    yield ogg("wav.ogg.riff", "a WAV file given to the Ogg reader", wav.simple(8), r"^not an Ogg file$")
    yield ogg("wav.ogg.capture_only", "the four bytes OggS", b"OggS", r"^truncated \(unexpected end of the file\)$")
    yield ogg(
        "wav.ogg.cut_in_page_header",
        "a page header cut at byte 26",
        page[:26],
        r"^truncated \(unexpected end of the file\)$",
    )
    yield ogg(
        "wav.ogg.cut_after_segment_table",
        "a page cut before its first packet's name",
        page[:28],
        r"^truncated \(unexpected end of the file\)$",
    )
    for label, packet, reason in (
        ("opus", b"OpusHead" + bytes(19), r"^unsupported codec: Ogg Opus"),
        ("flac", b"\x7fFLAC" + bytes(20), r"^unsupported codec: Ogg FLAC"),
        ("speex", b"Speex   " + bytes(20), r"^unsupported codec: Ogg Speex"),
        ("skeleton", b"fishead\0" + bytes(20), r"^Ogg Skeleton streams are not supported$"),
        ("other", b"theora\0\0" + bytes(20), r"^unsupported codec: the Ogg stream is not Vorbis$"),
    ):
        yield ogg(f"wav.ogg.{label}", f"an Ogg page whose first packet is {label}", ogg_page(packet), reason)
    yield ogg(
        "wav.ogg.vorbis_bad_crc",
        "a page that begins a Vorbis stream and whose checksum is wrong",
        ogg_page(vorbis_head, crc=0x12345678),
        r"^corrupt: page 0 fails its checksum \(byte 0 of the file\)$",
    )
    yield ogg(
        "wav.ogg.vorbis_no_end",
        "a Vorbis identification page and no end-of-stream page after it",
        page,
        r"^truncated: no end-of-stream page \(1 pages\)$",
    )
    yield ogg(
        "wav.ogg.vorbis_junk_after",
        "a Vorbis identification page and bytes that are not a page",
        page + bytes(40),
        r"^corrupt: page 1 has no capture pattern$",
    )
    yield ogg(
        "wav.ogg.vorbis_short_after",
        "a Vorbis identification page and 10 bytes after it",
        page + bytes(10),
        r"^truncated: page 1 is incomplete$",
    )
    yield ogg(
        "wav.ogg.page_cut",
        "a page with its last 5 bytes missing",
        page[:-5],
        r"^truncated: page 0 is incomplete \(\d+ of \d+ bytes\)$",
    )
    yield ogg(
        "wav.ogg.segments_past_file",
        "a page whose segment table (200 entries) goes past the end of the file",
        page[:26] + bytes([200]) + page[27:],
        r"^truncated \(unexpected end of the file\)$",
    )
    last = ogg_page(vorbis_head, flags=6)
    yield ogg(
        "wav.ogg.after_end_page",
        "a complete stream and 30 bytes after its end-of-stream page",
        last + bytes(30),
        r"^30 bytes after the end-of-stream page \(chained streams are not supported\)$",
    )
    yield ogg(
        "wav.ogg.second_serial",
        "a second page of another logical stream",
        page + ogg_page(vorbis_head, flags=4, serial=2, seq=1),
        r"^more than one logical stream",
    )
    yield ogg(
        "wav.ogg.second_begin",
        "a second page that also begins a stream",
        page + ogg_page(vorbis_head, flags=6, seq=1),
        r"^page 1: wrong beginning-of-stream flag",
    )
    yield ogg(
        "wav.ogg.no_begin",
        "a first page without the beginning-of-stream flag",
        ogg_page(vorbis_head, flags=4),
        r"^page 0: wrong beginning-of-stream flag",
    )
    yield ogg(
        "wav.ogg.vorbis_whole_stream_bad_setup",
        "a Vorbis stream of one page whose packet is the identification header and nothing else",
        last,
        r"^not a valid Ogg Vorbis file: ",
    )


def cases() -> Iterator[Case]:
    yield from header_cases()
    yield from chunk_cases()
    yield from format_cases()
    yield from channel_cases()
    yield from bits_cases()
    yield from align_cases()
    yield from rate_cases()
    yield from data_cases()
    yield from loop_cases()
    yield from ogg_cases()
