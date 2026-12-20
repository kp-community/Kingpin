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
"""vorbis.py: a whole Ogg Vorbis file of silence, made by hand: one channel, short blocks only, a floor that no packet
uses. It is the smallest stream the engine's decoder takes, and a sound's replacement test needs no more than a decoded
sound of a known length."""

import struct

BLOCK = 256  # both block sizes: a packet after the first gives BLOCK / 2 samples


class _Bits:
    """a bit writer: the least significant bit of each value first, as Vorbis packs its setup header"""

    def __init__(self) -> None:
        self.value = 0
        self.count = 0

    def put(self, value: int, bits: int) -> None:
        self.value |= value << self.count
        self.count += bits

    def bytes(self) -> bytes:
        return self.value.to_bytes((self.count + 7) // 8, "little")


def _crc(data: bytes) -> int:
    """the checksum of an Ogg page (CRC-32, polynomial 0x04c11db7, not reflected, over the page with its checksum 0)"""
    r = 0
    for b in data:
        r ^= b << 24
        for _ in range(8):
            r = ((r << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if r & 0x80000000 else (r << 1) & 0xFFFFFFFF
    return r


def _page(packets: list[bytes], flags: int, granule: int, seq: int) -> bytes:
    """an Ogg page of whole packets (each under 255 bytes)"""
    table = bytes(len(p) for p in packets)
    head = b"OggS" + bytes([0, flags]) + struct.pack("<qIII", granule, 1, seq, 0) + bytes([len(table)]) + table
    page = head + b"".join(packets)
    return page[:22] + struct.pack("<I", _crc(page)) + page[26:]


def _identification(rate: int) -> bytes:
    log2 = BLOCK.bit_length() - 1
    return b"\x01vorbis" + struct.pack("<IBIiii", 0, 1, rate, 0, 0, 0) + bytes([(log2 << 4) | log2, 1])


def _comment() -> bytes:
    vendor = b"kp-test"
    return b"\x03vorbis" + struct.pack("<I", len(vendor)) + vendor + struct.pack("<I", 0) + b"\x01"


def _setup() -> bytes:
    b = _Bits()
    b.put(0, 8)  # one codebook
    b.put(0x564342, 24)  # its sync pattern
    b.put(1, 16)  # dimensions
    b.put(2, 24)  # entries
    b.put(0, 1)  # not ordered
    b.put(0, 1)  # not sparse
    b.put(0, 5)  # entry 0 has the length 1
    b.put(0, 5)  # entry 1 has the length 1
    b.put(0, 4)  # no lookup table
    b.put(0, 6)  # one time domain transform
    b.put(0, 16)
    b.put(0, 6)  # one floor
    b.put(1, 16)  # of type 1
    b.put(0, 5)  # no partitions
    b.put(0, 2)  # multiplier 1
    b.put(7, 4)  # range bits
    b.put(0, 6)  # one residue
    b.put(0, 16)  # of type 0
    b.put(0, 24)  # begin
    b.put(0, 24)  # end: it decodes nothing
    b.put(0, 24)  # partition size 1
    b.put(0, 6)  # one classification
    b.put(0, 8)  # its classbook is the codebook 0
    b.put(0, 3)  # the classification has no cascade
    b.put(0, 1)
    b.put(0, 6)  # one mapping
    b.put(0, 16)  # of type 0
    b.put(0, 1)  # one submap
    b.put(0, 1)  # no coupling
    b.put(0, 2)  # reserved
    b.put(0, 8)  # the submap's time, floor and residue
    b.put(0, 8)
    b.put(0, 8)
    b.put(0, 6)  # one mode
    b.put(0, 1)  # of short blocks
    b.put(0, 16)  # window type
    b.put(0, 16)  # transform type
    b.put(0, 8)  # its mapping
    b.put(1, 1)  # framing
    return b"\x05vorbis" + b.bytes()


def silence(frames: int, rate: int = 22050) -> bytes:
    """the file: about this many samples of silence at the rate (a multiple of BLOCK / 2, as the decoder gives them)"""
    packets = frames // (BLOCK // 2) + 1  # the first packet gives no samples
    audio = [b"\x00"] * packets
    return (
        _page([_identification(rate)], 2, 0, 0)
        + _page([_comment(), _setup()], 0, 0, 1)
        + _page(audio, 4, (packets - 1) * (BLOCK // 2), 2)
    )
