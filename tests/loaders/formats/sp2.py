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
"""sp2.py: the sprite format (IDS2, version 2): the header and the frames as qcommon/qfiles.h has them, a Sprite
container, its builder and parser, and the values the renderer's loader computes from a sprite."""

import struct
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field

from construct import Bytes, GreedyRange, Int32sl
from construct_typed import DataclassMixin, DataclassStruct, csfield

from loaders.formats.alias import MAX_SKINNAME, asked_images, c_string, quote, skin
from loaders.formats.common import FormatError

IDENT = b"IDS2"
VERSION = 2
HEADER_SIZE = 12  # ident, version, numframes: the frames follow
MAX_FRAMES = 64  # MAX_MD2SKINS in the Kingpin renderer
MIN_IMAGE_NAME = 5  # a shorter name is no image's


@dataclass
class Frame(DataclassMixin):
    width: int = csfield(Int32sl)
    height: int = csfield(Int32sl)
    origin_x: int = csfield(Int32sl)
    origin_y: int = csfield(Int32sl)
    name: bytes = csfield(Bytes(MAX_SKINNAME))


dsprframe_t = DataclassStruct(Frame)
FRAME_SIZE = 16 + MAX_SKINNAME


def frame(width: int, height: int, origin_x: int, origin_y: int, name: str) -> Frame:
    """a frame whose name is zero-padded to its field"""
    return Frame(width, height, origin_x, origin_y, skin(name))


@dataclass
class Sprite:
    """a sprite: the ident and version, the frames, and header: values written over the ones build() derives (the
    frame count)"""

    ident: bytes = IDENT
    version: int = VERSION
    frames: list[Frame] = field(default_factory=list)
    header: dict[str, int] = field(default_factory=dict)
    trailing: bytes = b""

    def build(self, header: Mapping[str, int] | None = None) -> bytes:
        """the file; header values (numframes) given here and the container's are written over the derived ones"""
        values = {"numframes": len(self.frames)} | self.header | dict(header or {})
        body = b"".join(bytes(dsprframe_t.build(f)) for f in self.frames)
        return self.ident + struct.pack("<2i", self.version, values["numframes"]) + body + self.trailing

    def render_fields(self) -> dict[str, str]:
        """the values the renderer's loader reports: the frames (size, origin, the name up to its last 63 bytes) and the
        pictures asked for"""
        names = [c_string(f.name[: MAX_SKINNAME - 1]) for f in self.frames]
        shown = [
            n.lower() if len(n) >= MIN_IMAGE_NAME else n for n in names
        ]  # the image lookup lowers the name in place
        return {
            "kind": "sp2",
            "numframes": str(len(self.frames)),
            "frames": ",".join(
                f"{f.width}:{f.height}:{f.origin_x}:{f.origin_y}:{quote(n)}"
                for f, n in zip(self.frames, shown, strict=True)
            )
            or "-",
            "asked": ",".join(quote(n) for n in asked_images(names)) or "-",
        }


def parse(data: bytes) -> Sprite:
    """a sprite file read back into a container whose build() gives the file"""
    if len(data) < HEADER_SIZE or data[:4] != IDENT:
        msg = "not a sprite: no IDS2 header"
        raise FormatError(msg)
    version, numframes = struct.unpack_from("<2i", data, 4)
    count = max(0, min(numframes, (len(data) - HEADER_SIZE) // FRAME_SIZE))
    end = HEADER_SIZE + count * FRAME_SIZE
    frames: Sequence[Frame] = list(GreedyRange(dsprframe_t).parse(data[HEADER_SIZE:end]))
    s = Sprite(IDENT, version, list(frames), trailing=data[end:])
    if numframes != count:
        s.header = {"numframes": numframes}
    return s


def minimal(names: Sequence[str] = ("sprites/gen/small.tga",)) -> Sprite:
    """the smallest sprite the renderer takes: one 32 by 32 frame for each name"""
    return Sprite(frames=[frame(32, 32, 16, 16, n) for n in names])
