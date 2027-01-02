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
"""formats.py: writers for the game's file formats, from numbers: PCX, TGA, PNG, MD2, MDX, MD3, glTF (.glb) and SP2."""

import json
import math
import struct
import zlib
from collections.abc import Sequence
from functools import cache
from pathlib import Path

RGB = tuple[int, int, int]
RGBA = tuple[int, int, int, int]
Vec = Sequence[float]
UV = tuple[float, float]
Point = tuple[float, ...]
Face = tuple[Vec, Sequence[Vec], Sequence[UV]]
Json = dict[str, object]

PCX_RUN = 0xC0
PCX_MAX_RUN = 63
TWO_PI = 2.0 * math.pi
EPSILON = 1e-12

# ---- images ----


def palette() -> list[RGB]:
    """a 256-colour palette: a colour ramp per 16 entries (16 hues x 16 levels), entry 255 black (the transparent
    index)"""
    pal = []
    for i in range(256):
        hue, level = i >> 4, (i & 15) + 1
        r = int(255 * level / 16 * (0.5 + 0.5 * math.cos(hue * 0.4)))
        g = int(255 * level / 16 * (0.5 + 0.5 * math.cos(hue * 0.4 + 2.1)))
        b = int(255 * level / 16 * (0.5 + 0.5 * math.cos(hue * 0.4 + 4.2)))
        pal.append((r, g, b))
    pal[255] = (0, 0, 0)
    return pal


def pcx(w: int, h: int, pixels: Sequence[int], pal: Sequence[RGB]) -> bytes:
    """an 8-bit PCX (run-length encoded, palette appended): pixels row by row, palette indices"""
    hdr = struct.pack(
        "<4B6H48sBBHHHH54s", 10, 5, 1, 8, 0, 0, w - 1, h - 1, 72, 72, b"\0" * 48, 0, 1, w, 1, 0, 0, b"\0" * 54
    )
    body = bytearray()
    for y in range(h):
        row = pixels[y * w : (y + 1) * w]
        x = 0
        while x < w:
            v, run = row[x], 1
            while x + run < w and row[x + run] == v and run < PCX_MAX_RUN:
                run += 1
            if run > 1 or v >= PCX_RUN:
                body += bytes([PCX_RUN | run, v])
            else:
                body.append(v)
            x += run
    return hdr + bytes(body) + b"\x0c" + b"".join(bytes(c) for c in pal)


def tga(w: int, h: int, px: Sequence[RGBA]) -> bytes:
    """an uncompressed 32-bit TGA: px is a list of w * h (r, g, b, a), the top row first. The rows are stored bottom-up,
    the only order the renderer reads (as Quake II's loader, it ignores the descriptor's top-down bit)"""
    hdr = bytearray(18)
    hdr[2] = 2
    hdr[12], hdr[13], hdr[14], hdr[15] = w & 255, w >> 8, h & 255, h >> 8
    hdr[16] = 32
    hdr[17] = 8
    rows = (px[y * w : (y + 1) * w] for y in reversed(range(h)))
    return bytes(hdr) + b"".join(bytes((b, g, r, a)) for row in rows for (r, g, b, a) in row)


def png(w: int, h: int, px: Sequence[RGBA]) -> bytes:
    """an RGBA PNG: px is a list of w * h (r, g, b, a)"""

    def chunk(t: bytes, d: bytes) -> bytes:
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    raw = b"".join(b"\0" + b"".join(bytes(px[y * w + x]) for x in range(w)) for y in range(h))
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw))
        + chunk(b"IEND", b"")
    )


def checker(w: int, h: int, c0: RGB, c1: RGB, *, cell: int = 8, alpha: int = 255) -> list[RGBA]:
    return [(*(c0 if ((x // cell) + (y // cell)) & 1 else c1), alpha) for y in range(h) for x in range(w)]


def fence(*, border: bool, wire_colour: RGBA = (170, 175, 190, 255)) -> bytes:
    """a wire fence texture: a diagonal mesh of opaque wire on a transparent ground, with a frame of opaque texels
    around the edge, or (border) with the edge transparent all round"""
    size, frame, width = 64, 2, 3  # the texture's size, the frame's width and the wire's, in texels
    px = []
    for y in range(size):
        for x in range(size):
            edge = min(x, y) < frame or max(x, y) >= size - frame
            wire = (x + y) % 16 < width or (x - y) % 16 < width
            opaque = wire and not edge if border else wire or edge
            px.append(wire_colour if opaque else (60, 60, 60, 0))
    return tga(size, size, px)


# 5 x 7 glyphs for the captions: each row a 5-bit number, the leftmost column the highest bit
GLYPHS = {
    "0": "0e 11 13 15 19 11 0e",
    "1": "04 0c 04 04 04 04 0e",
    "2": "0e 11 01 02 04 08 1f",
    "3": "1f 02 04 02 01 11 0e",
    "4": "02 06 0a 12 1f 02 02",
    "5": "1f 10 1e 01 01 11 0e",
    "6": "06 08 10 1e 11 11 0e",
    "7": "1f 01 02 04 08 08 08",
    "8": "0e 11 11 0e 11 11 0e",
    "9": "0e 11 11 0f 01 02 0c",
    "A": "0e 11 11 1f 11 11 11",
    "B": "1e 11 11 1e 11 11 1e",
    "C": "0e 11 10 10 10 11 0e",
    "D": "1c 12 11 11 11 12 1c",
    "E": "1f 10 10 1e 10 10 1f",
    "F": "1f 10 10 1e 10 10 10",
    "G": "0e 11 10 17 11 11 0f",
    "H": "11 11 11 1f 11 11 11",
    "I": "0e 04 04 04 04 04 0e",
    "J": "07 02 02 02 02 12 0c",
    "K": "11 12 14 18 14 12 11",
    "L": "10 10 10 10 10 10 1f",
    "M": "11 1b 15 15 11 11 11",
    "N": "11 11 19 15 13 11 11",
    "O": "0e 11 11 11 11 11 0e",
    "P": "1e 11 11 1e 10 10 10",
    "Q": "0e 11 11 11 15 12 0d",
    "R": "1e 11 11 1e 14 12 11",
    "S": "0f 10 10 0e 01 01 1e",
    "T": "1f 04 04 04 04 04 04",
    "U": "11 11 11 11 11 11 0e",
    "V": "11 11 11 11 11 0a 04",
    "W": "11 11 11 15 15 15 0a",
    "X": "11 11 0a 04 0a 11 11",
    "Y": "11 11 11 0a 04 04 04",
    "Z": "1f 01 02 04 08 10 1f",
    ".": "00 00 00 00 00 0c 0c",
    ",": "00 00 00 00 0c 04 08",
    ":": "00 0c 0c 00 0c 0c 00",
    "/": "00 01 02 04 08 10 00",
    "-": "00 00 00 1f 00 00 00",
    "+": "00 04 04 1f 04 04 00",
    "=": "00 00 1f 00 1f 00 00",
    "(": "02 04 08 08 08 04 02",
    ")": "08 04 02 02 02 04 08",
    "'": "04 04 08 00 00 00 00",
    "!": "04 04 04 04 04 00 04",
    "?": "0e 11 01 02 04 00 04",
    "%": "18 19 02 04 08 13 03",
    "<": "02 04 08 10 08 04 02",
    ">": "08 04 02 01 02 04 08",
    "_": "00 00 00 00 00 00 1f",
    "*": "00 04 15 0e 15 04 00",
    "#": "0a 0a 1f 0a 1f 0a 0a",
    "|": "04 04 04 04 04 04 04",
    ";": "00 0c 0c 00 0c 04 08",
}


def font(w: int = 128, h: int = 128, colour: RGB = (230, 230, 230)) -> list[RGBA]:
    """a 16 x 16 cell console font: the letters (either case drawn as capitals), digits and the punctuation of
    GLYPHS below code 128 are readable, for the captions; every other character is a pattern of its code's bits"""
    px = [(0, 0, 0, 0)] * (w * h)
    cw, ch = w // 16, h // 16
    for code in range(256):
        cx, cy = (code & 15) * cw, (code >> 4) * ch
        glyph = GLYPHS.get(chr(code).upper()) if chr(code).isascii() else None
        if glyph is not None:
            for y, row in enumerate(glyph.split()):
                bits = int(row, 16)
                for x in range(5):
                    if bits & (16 >> x):
                        px[(cy + y) * w + cx + 1 + x] = (*colour, 255)
            continue
        for k in range(8):
            if (code | 0x80) & (1 << k):
                x0, y0 = cx + 1 + (k & 1) * (cw // 2 - 1), cy + 1 + (k >> 1) * (ch // 4)
                for y in range(y0, min(y0 + ch // 4 - 1, cy + ch)):
                    for x in range(x0, min(x0 + cw // 2 - 2, cx + cw)):
                        px[y * w + x] = (*colour, 255)
    return px


# ---- alias models ----
# winding: (p1 - p0) x (p2 - p0) points into the solid (the MD2 / MDX order)


ANORMS_H = Path(__file__).resolve().parents[3] / "client" / "anorms.h"


@cache
def _anorms() -> tuple[Point, ...]:
    """the 162 normals of the MD2 / MDX format, from client/anorms.h"""
    lines = (line.strip() for line in ANORMS_H.read_text(encoding="latin-1").splitlines())
    return tuple(tuple(float(v) for v in line.strip("{},").split(",")) for line in lines if line.startswith("{"))


def normal_index(n: Vec) -> int:
    """the index of the format's normal nearest n"""
    return _nearest_normal(tuple(n))


@cache
def _nearest_normal(n: Point) -> int:
    """normal_index's search, once for each normal (the generated models share a few)"""
    anorms = _anorms()
    return max(range(len(anorms)), key=lambda i: sum(a * b for a, b in zip(anorms[i], n, strict=True)))


def box_faces(mn: Vec, mx: Vec) -> list[Face]:
    """the 12 triangles of a box, wound into the solid (alias order), with their outward normals and texture corners"""
    x0, y0, z0 = mn
    x1, y1, z1 = mx
    quads = [  # outward normal, four corners counter-clockwise seen from outside
        ((0, 0, 1), [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]),
        ((0, 0, -1), [(x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)]),
        ((1, 0, 0), [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)]),
        ((-1, 0, 0), [(x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)]),
        ((0, 1, 0), [(x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1)]),
        ((0, -1, 0), [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)]),
    ]
    uv = [(0, 1), (1, 1), (1, 0), (0, 0)]
    tris: list[Face] = []
    for n, q in quads:
        # counter-clockwise from outside is clockwise from inside: reverse for the into-the-solid winding
        tris.append((n, (q[0], q[2], q[1]), (uv[0], uv[2], uv[1])))
        tris.append((n, (q[0], q[3], q[2]), (uv[0], uv[3], uv[2])))
    return tris


def box_vertices(mn: Vec, mx: Vec) -> tuple[list[Vec], list[Vec], list[UV], list[int]]:
    """a box's triangles as glTF wants them: counter-clockwise from outside, glTF axes (positions, normals, texture
    corners, indices)"""
    pos: list[Vec] = []
    nrm: list[Vec] = []
    uvs: list[UV] = []
    idx: list[int] = []
    for n, pts, uv in box_faces(mn, mx):
        base = len(pos)
        # box_faces winds into the solid; glTF wants counter-clockwise from outside: reverse
        for p, t in zip(reversed(pts), reversed(uv), strict=True):
            pos.append(from_game(p))
            nrm.append(from_game(n))
            uvs.append(t)
        idx += [base, base + 1, base + 2]
    return pos, nrm, uvs, idx


class AliasMesh:
    """triangles with a sub-object each over indexed vertices; frames are lists of per-vertex positions"""

    def __init__(self) -> None:
        self.tris: list[tuple[int, tuple[int, int, int], Sequence[UV]]] = []  # (subobject, vertices, uv corners)
        self.normals: list[Vec] = []  # per vertex
        self.frames: list[list[Point]] = []  # [frame][vertex] -> (x, y, z)
        self.names: list[str] = []

    def add_frames(self, frames: Sequence[Sequence[Point]], names: Sequence[str] | None) -> None:
        for f, fr in enumerate(frames):
            self.frames.append(list(fr))
            self.names.append(names[f] if names else f"frame{f:02d}")

    def vertex_objects(self) -> list[int]:
        """the sub-object of each vertex"""
        obj = [0] * len(self.normals)
        for o, idx, _ in self.tris:
            for v in idx:
                obj[v] = o
        return obj

    @staticmethod
    def boxes(
        parts: Sequence[tuple[int, Vec, Vec]], frames: Sequence[Sequence[Vec]], names: Sequence[str] | None = None
    ) -> "AliasMesh":
        """parts: [(subobject, mins, maxs)]; frames: list of per-frame offsets [(dx, dy, dz) per part]. Each face has
        its own corners with the face's normal (flat shading)"""
        m = AliasMesh()
        base = [(obj, box_faces(mn, mx)) for obj, mn, mx in parts]
        for obj, faces in base:
            for n, _, uv in faces:
                v = len(m.normals)
                m.tris.append((obj, (v, v + 1, v + 2), uv))
                m.normals += [n, n, n]
        m.add_frames(
            [
                [
                    tuple(p[i] + off[i] for i in range(3))
                    for (_, faces), off in zip(base, offs, strict=True)
                    for _, pts, _ in faces
                    for p in pts
                ]
                for offs in frames
            ],
            names,
        )
        return m

    @staticmethod
    def sphere(centre: Vec, radius: float, *, stacks: int, slices: int, nframes: int) -> "AliasMesh":
        """a low-poly sphere (one sub-object, nframes identical frames): neighbouring triangles share their vertices,
        whose normals point away from the centre (the average of the faces around them), as an exported model's do"""
        m = AliasMesh()
        pts: list[Point] = [(centre[0], centre[1], centre[2] + radius)]
        for i in range(1, stacks):
            lat = math.pi * i / stacks
            for j in range(slices):
                lng = TWO_PI * j / slices
                d = (math.sin(lat) * math.cos(lng), math.sin(lat) * math.sin(lng), math.cos(lat))
                pts.append(tuple(centre[k] + radius * d[k] for k in range(3)))
        pts.append((centre[0], centre[1], centre[2] - radius))
        m.normals = [tuple((p[k] - centre[k]) / radius for k in range(3)) for p in pts]

        def vertex(i: int, j: int) -> int:
            """the vertex of ring i (0 the top, stacks the bottom) at slice j"""
            if i == 0:
                return 0
            return len(pts) - 1 if i == stacks else 1 + (i - 1) * slices + j % slices

        def tri(*corners: tuple[int, int]) -> None:
            idx = [vertex(i, j) for i, j in corners]
            uvs = [(j / slices, i / stacks) for i, j in corners]
            p0, p1, p2 = (pts[v] for v in idx)
            e1, e2 = [p1[k] - p0[k] for k in range(3)], [p2[k] - p0[k] for k in range(3)]
            cross = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
            if sum(cross[k] * (p0[k] - centre[k]) for k in range(3)) > 0:  # alias order winds into the solid
                idx, uvs = [idx[0], idx[2], idx[1]], [uvs[0], uvs[2], uvs[1]]
            m.tris.append((0, (idx[0], idx[1], idx[2]), uvs))

        for j in range(slices):
            tri((0, j), (1, j + 1), (1, j))
            tri((stacks, j), (stacks - 1, j), (stacks - 1, j + 1))
            for i in range(1, stacks - 1):
                tri((i, j), (i, j + 1), (i + 1, j + 1))
                tri((i, j), (i + 1, j + 1), (i + 1, j))
        m.add_frames([pts] * nframes, None)
        return m


def _quantise(frame: Sequence[Point]) -> tuple[list[float], list[float], list[tuple[int, ...]]]:
    mn = [min(p[i] for p in frame) for i in range(3)]
    mx = [max(p[i] for p in frame) for i in range(3)]
    scale = [(mx[i] - mn[i]) / 255.0 or 1.0 for i in range(3)]
    q = [tuple(round((p[i] - mn[i]) / scale[i]) for i in range(3)) for p in frame]
    return scale, mn, q


def mdx(mesh: AliasMesh, skins: Sequence[str], skin_wh: tuple[int, int] = (64, 64)) -> bytes:
    """an MDX (Kingpin) file: one strip of three per triangle, per-object bounding boxes"""
    ntri = len(mesh.tris)
    nxyz = len(mesh.normals)
    nobj = max(t[0] for t in mesh.tris) + 1
    nf = len(mesh.frames)
    framesize = 40 + 4 * nxyz
    ofs_skins = 92
    ofs_tris = ofs_skins + 64 * len(skins)
    ofs_frames = ofs_tris + 12 * ntri
    g = b""
    for obj, idx, uv in mesh.tris:
        g += struct.pack("<ii", 3, obj) + b"".join(struct.pack("<ffi", uv[c][0], uv[c][1], idx[c]) for c in range(3))
    g += struct.pack("<i", 0)
    ofs_glcmds = ofs_frames + framesize * nf
    ofs_vi = ofs_glcmds + len(g)
    ofs_bbox = ofs_vi + 4 * nxyz
    ofs_end = ofs_bbox + nobj * nf * 24
    hdr = struct.pack(
        "<23i",
        0x58504449,
        4,
        skin_wh[0],
        skin_wh[1],
        framesize,
        len(skins),
        nxyz,
        ntri,
        len(g) // 4,
        nf,
        0,
        0,
        nobj,
        ofs_skins,
        ofs_tris,
        ofs_frames,
        ofs_glcmds,
        ofs_vi,
        ofs_vi,
        ofs_vi,
        ofs_bbox,
        0,
        ofs_end,
    )
    vobj = mesh.vertex_objects()
    body = b"".join(s.encode().ljust(64, b"\0") for s in skins)
    body += b"".join(struct.pack("<6h", *idx, 0, 0, 0) for _, idx, _ in mesh.tris)
    body += _frames(mesh)
    body += g
    body += b"".join(struct.pack("<i", o) for o in vobj)
    for obj in range(nobj):
        for frame in mesh.frames:
            pts = [p for v, p in enumerate(frame) if vobj[v] == obj]
            mn = [min(p[i] for p in pts) for i in range(3)]
            mx = [max(p[i] for p in pts) for i in range(3)]
            body += struct.pack("<6f", *mn, *mx)
    return hdr + body


def mdx_emitting(mesh: AliasMesh, skins: Sequence[str], *, vertex: int) -> bytes:
    """an MDX of at most 1,024 frames whose vertex `vertex` emits one sprite effect in every frame: the file of mdx()
    with an effect definition and the entry that binds it to the vertex after it"""
    data = bytearray(mdx(mesh, skins))
    header = list(struct.unpack_from("<23i", data))
    frames = len(mesh.frames)
    mask = bytearray(128)
    for frame in range(frames):
        mask[frame >> 3] |= 0x80 >> (frame & 7)
    # an sfxdef_t and an sfxentry_t (qcommon/qfiles.h): sprite type 1, 4 units along z, always, fading out over its
    # life of a second, 8 x 8
    define = struct.pack("<4ifi11f", 1, 0, 0, 0, 4.0, 0, 1.0, 1.0, 0.0, 0.5, 1.0, 0.0, 8.0, 8.0, 8.0, 8.0, 0.0)
    entry = struct.pack("<3i", vertex, 0, 0) + bytes(mask)
    header[10], header[11] = 1, 1
    header[18], header[19] = header[22], header[22] + len(define)
    header[22] += len(define) + len(entry)
    struct.pack_into("<23i", data, 0, *header)
    return bytes(data) + define + entry


def _frames(mesh: AliasMesh) -> bytes:
    """the frames of an MD2 or MDX: per frame its scale, offset and name, then each vertex quantised with its normal
    index"""
    ni = [normal_index(n) for n in mesh.normals]
    out = b""
    for f, frame in enumerate(mesh.frames):
        scale, mn, q = _quantise(frame)
        out += struct.pack("<3f3f", *scale, *mn) + mesh.names[f].encode()[:15].ljust(16, b"\0")
        out += b"".join(bytes((v[0], v[1], v[2], ni[k])) for k, v in enumerate(q))
    return out


def md2(mesh: AliasMesh, skins: Sequence[str], skin_wh: tuple[int, int] = (64, 64)) -> bytes:
    """an MD2 file (one sub-object): one st per triangle corner, one strip of three per triangle"""
    ntri = len(mesh.tris)
    nxyz = len(mesh.normals)
    nst = ntri * 3
    nf = len(mesh.frames)
    framesize = 40 + 4 * nxyz
    ofs_skins = 68
    ofs_st = ofs_skins + 64 * len(skins)
    ofs_tris = ofs_st + 4 * nst
    ofs_frames = ofs_tris + 12 * ntri
    g = b""
    for _, idx, uv in mesh.tris:
        g += struct.pack("<i", 3) + b"".join(struct.pack("<ffi", uv[c][0], uv[c][1], idx[c]) for c in range(3))
    g += struct.pack("<i", 0)
    ofs_glcmds = ofs_frames + framesize * nf
    ofs_end = ofs_glcmds + len(g)
    hdr = struct.pack(
        "<17i",
        0x32504449,
        8,
        skin_wh[0],
        skin_wh[1],
        framesize,
        len(skins),
        nxyz,
        nst,
        ntri,
        len(g) // 4,
        nf,
        ofs_skins,
        ofs_st,
        ofs_tris,
        ofs_frames,
        ofs_glcmds,
        ofs_end,
    )
    body = b"".join(s.encode().ljust(64, b"\0") for s in skins)
    body += b"".join(
        struct.pack("<hh", int(uv[c][0] * skin_wh[0]), int(uv[c][1] * skin_wh[1]))
        for (_, _, uv) in mesh.tris
        for c in range(3)
    )
    body += b"".join(struct.pack("<6h", *idx, k * 3, k * 3 + 1, k * 3 + 2) for k, (_, idx, _) in enumerate(mesh.tris))
    body += _frames(mesh)
    return hdr + body + g


# ---- MD3 ----


def md3_normal(n: Vec) -> int:
    x, y, z = n
    length = math.sqrt(x * x + y * y + z * z) or 1.0
    x, y, z = x / length, y / length, z / length
    lng = math.acos(max(-1.0, min(1.0, z)))
    lat = math.atan2(y, x) if abs(x) > EPSILON or abs(y) > EPSILON else 0.0
    v = ((round(lat * 256 / TWO_PI) & 255) << 8) | (round(lng * 256 / TWO_PI) & 255)
    return v - 0x10000 if v & 0x8000 else v


def md3(mesh: AliasMesh, shader: str = "", name: str = "gen") -> bytes:
    """an MD3 file of one surface from an AliasMesh (one vertex per triangle corner, the same winding)"""
    nf, ntri = len(mesh.frames), len(mesh.tris)
    nv = ntri * 3
    ofs_sh, ofs_tri = 108, 108 + 68
    ofs_st = ofs_tri + 12 * ntri
    ofs_xyz = ofs_st + 8 * nv
    ofs_send = ofs_xyz + 8 * nv * nf
    surf = (
        b"IDP3"
        + b"surf".ljust(64, b"\0")
        + struct.pack("<10i", 0, nf, 1, nv, ntri, ofs_tri, ofs_sh, ofs_st, ofs_xyz, ofs_send)
    )
    surf += shader.encode().ljust(64, b"\0") + struct.pack("<i", 0)
    surf += b"".join(struct.pack("<3i", k * 3, k * 3 + 1, k * 3 + 2) for k in range(ntri))
    surf += b"".join(struct.pack("<2f", *uv[c]) for (_, _, uv) in mesh.tris for c in range(3))
    codes = [md3_normal(n) for n in mesh.normals]
    for frame in mesh.frames:
        for _, idx, _ in mesh.tris:
            surf += b"".join(struct.pack("<4h", *(round(c * 64) for c in frame[v]), codes[v]) for v in idx)
    ofs_frames, ofs_surf = 108, 108 + 56 * nf
    out = (
        b"IDP3"
        + struct.pack("<i", 15)
        + name.encode().ljust(64, b"\0")
        + struct.pack("<9i", 0, nf, 0, 1, 0, ofs_frames, ofs_surf, ofs_surf, ofs_surf + len(surf))
    )
    for f, frame in enumerate(mesh.frames):
        mn = [min(p[i] for p in frame) for i in range(3)]
        mx = [max(p[i] for p in frame) for i in range(3)]
        out += (
            struct.pack("<6f", *mn, *mx) + struct.pack("<4f", 0, 0, 0, 0) + mesh.names[f].encode()[:15].ljust(16, b"\0")
        )
    return out + surf


# ---- glTF ----


class Glb:
    """a minimal glTF binary: meshes of triangle lists, materials, embedded PNG images"""

    def __init__(self) -> None:
        self.nodes: list[Json] = []
        self.meshes: list[Json] = []
        self.views: list[Json] = []
        self.accessors: list[Json] = []
        self.images: list[Json] = []
        self.textures: list[Json] = []
        self.materials: list[Json] = []
        self.bin = bytearray()
        self.extensions: list[str] = []  # extensionsUsed
        self.lights: list[Json] = []  # KHR_lights_punctual
        self.skins: list[Json] = []
        self.animations: list[Json] = []

    def use(self, name: str) -> None:
        if name not in self.extensions:
            self.extensions.append(name)

    def texture(self, name: str, png_bytes: bytes) -> int:
        """an embedded PNG as a texture of the file; returns the texture index"""
        self.images.append({"bufferView": self.view(png_bytes), "mimeType": "image/png", "name": name})
        self.textures.append({"source": len(self.images) - 1})
        return len(self.textures) - 1

    def material_pbr(
        self,
        name: str,
        *,
        base: int | None = None,
        factor: Sequence[float] | None = None,
        normal: int | None = None,
        normal_scale: float = 1.0,
        roughness: float | None = None,
        emissive: Sequence[float] | None = None,
        strength: float | None = None,
        mode: str | None = None,
        extras: Json | None = None,
    ) -> int:
        """a material from textures of the file (texture()) and factors: a base colour, a normal map, a roughness, an
        emissive colour with its strength (KHR_materials_emissive_strength)"""
        pbr: Json = {}
        if base is not None:
            pbr["baseColorTexture"] = {"index": base}
        if factor is not None:
            pbr["baseColorFactor"] = list(factor)
        if roughness is not None:
            pbr["roughnessFactor"] = roughness
        m: Json = {"name": name, "pbrMetallicRoughness": pbr}
        if normal is not None:
            m["normalTexture"] = {"index": normal, "scale": normal_scale}
        if emissive is not None:
            m["emissiveFactor"] = list(emissive)
        if strength is not None:
            m["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strength}}
            self.use("KHR_materials_emissive_strength")
        if mode:
            m["alphaMode"] = mode
        if extras:
            m["extras"] = extras
        self.materials.append(m)
        return len(self.materials) - 1

    def tune_material(
        self,
        material: int,
        *,
        metallic: float | None = None,
        mr: int | None = None,
        occlusion: int | None = None,
        double_sided: bool = False,
        cutoff: float | None = None,
        transform: Json | None = None,
    ) -> None:
        """sets what material_pbr leaves out: the metallic factor, the metallic-roughness and occlusion textures, double
        sides, the mask's cutoff, and KHR_texture_transform (offset, rotation, scale) on the base colour texture"""
        m = self.materials[material]
        pbr: Json = m["pbrMetallicRoughness"]  # type: ignore[assignment]
        if metallic is not None:
            pbr["metallicFactor"] = metallic
        if mr is not None:
            pbr["metallicRoughnessTexture"] = {"index": mr}
        if occlusion is not None:
            m["occlusionTexture"] = {"index": occlusion}
        if double_sided:
            m["doubleSided"] = True
        if cutoff is not None:
            m["alphaCutoff"] = cutoff
        if transform is not None:
            pbr["baseColorTexture"]["extensions"] = {"KHR_texture_transform": transform}  # type: ignore[index]
            self.use("KHR_texture_transform")

    def point_light(
        self,
        name: str,
        position: Vec,
        *,
        colour: Sequence[float] = (1.0, 0.9, 0.7),
        intensity: float = 4000.0,
        rng: float = 400.0,
    ) -> None:
        """a KHR_lights_punctual point light at a game position (candela, game units)"""
        self.use("KHR_lights_punctual")
        self.lights.append({"type": "point", "name": name, "color": list(colour), "intensity": intensity, "range": rng})
        light = {"KHR_lights_punctual": {"light": len(self.lights) - 1}}
        self.nodes.append({"name": name, "translation": list(from_game(position)), "extensions": light})

    def empty(self, name: str, position: Vec, extras: Json) -> None:
        """a node without a mesh at a game position (a drip emitter)"""
        self.nodes.append({"name": name, "translation": list(from_game(position)), "extras": extras})

    def view(self, data: bytes) -> int:
        while len(self.bin) % 4:
            self.bin.append(0)
        self.views.append({"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data)})
        self.bin += data
        return len(self.views) - 1

    def accessor(
        self,
        data: bytes,
        comp: int,
        count: int,
        typ: str,
        *,
        mn: list[float] | None = None,
        mx: list[float] | None = None,
    ) -> int:
        a: Json = {"bufferView": self.view(data), "componentType": comp, "count": count, "type": typ}
        if mn is not None:
            a["min"], a["max"] = mn, mx
        self.accessors.append(a)
        return len(self.accessors) - 1

    def material_png(self, name: str, png_bytes: bytes, factor: Sequence[float] | None = None) -> int:
        return self.material_pbr(name, base=self.texture(name, png_bytes), factor=factor)

    def mesh(
        self,
        positions: Sequence[Vec],
        normals: Sequence[Vec],
        uvs: Sequence[UV],
        indices: Sequence[int],
        material: int | None = None,
        *,
        name: str = "m",
        extras: Json | None = None,
        uv1: Sequence[UV] | None = None,
        joint: Sequence[int] | None = None,
    ) -> None:
        """positions in glTF axes (x, y up, z): use from_game(); uv1: the second texture set (a lightmap's); joint: the
        joint each vertex follows with full weight (the node then uses skin 0)"""
        p: Json = {
            "attributes": {
                "POSITION": self.accessor(
                    b"".join(struct.pack("<3f", *v) for v in positions),
                    5126,
                    len(positions),
                    "VEC3",
                    mn=[min(v[i] for v in positions) for i in range(3)],
                    mx=[max(v[i] for v in positions) for i in range(3)],
                ),
                "NORMAL": self.accessor(b"".join(struct.pack("<3f", *v) for v in normals), 5126, len(normals), "VEC3"),
                "TEXCOORD_0": self.accessor(b"".join(struct.pack("<2f", *v) for v in uvs), 5126, len(uvs), "VEC2"),
            },
            "indices": self.accessor(b"".join(struct.pack("<H", i) for i in indices), 5123, len(indices), "SCALAR"),
        }
        if uv1 is not None:
            uv1_data = b"".join(struct.pack("<2f", *v) for v in uv1)
            p["attributes"]["TEXCOORD_1"] = self.accessor(uv1_data, 5126, len(uv1), "VEC2")  # type: ignore[index]
        if joint is not None:
            p["attributes"]["JOINTS_0"] = self.accessor(  # type: ignore[index]
                b"".join(struct.pack("<4B", j, 0, 0, 0) for j in joint), 5121, len(joint), "VEC4"
            )
            p["attributes"]["WEIGHTS_0"] = self.accessor(  # type: ignore[index]
                struct.pack("<4f", 1.0, 0.0, 0.0, 0.0) * len(joint), 5126, len(joint), "VEC4"
            )
        if material is not None:
            p["material"] = material
        self.meshes.append({"primitives": [p]})
        n: Json = {"name": name, "mesh": len(self.meshes) - 1}
        if joint is not None:
            n["skin"] = 0
        if extras:
            n["extras"] = extras
        self.nodes.append(n)

    def box(self, mn: Vec, mx: Vec, material: int, *, name: str = "m") -> None:
        """a box between two game positions, its faces outward (counter-clockwise from outside in glTF terms)"""
        self.mesh(*box_vertices(mn, mx), material, name=name)

    def panel(self, corners: Sequence[Vec], material: int, *, name: str = "panel") -> None:
        """a flat rectangle from its four corners (game positions, in order round the edge); its front is the side from
        which they run counter-clockwise"""
        c = [from_game(p) for p in corners]
        e1 = [c[1][k] - c[0][k] for k in range(3)]
        e2 = [c[2][k] - c[0][k] for k in range(3)]
        n = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        length = math.sqrt(sum(v * v for v in n))
        self.mesh(
            c,
            [tuple(v / length for v in n)] * 4,
            [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)],
            [0, 1, 2, 0, 2, 3],
            material,
            name=name,
        )

    def alias_mesh(self, mesh: AliasMesh, material: int, *, name: str = "mesh") -> None:
        """the triangles of an alias mesh at its first frame, with its vertex normals and texture corners, as a glTF
        mesh"""
        pos: list[Vec] = []
        nrm: list[Vec] = []
        uvs: list[UV] = []
        for _, idx, uv in mesh.tris:
            # alias triangles wind into the solid: reversed for glTF
            for v, t in zip(reversed(idx), reversed(uv), strict=True):
                pos.append(from_game(mesh.frames[0][v]))
                nrm.append(from_game(mesh.normals[v]))
                uvs.append(t)
        self.mesh(pos, nrm, uvs, list(range(len(pos))), material, name=name)

    def morph_box(self, mn: Vec, mx: Vec, material: int, lifts: Sequence[float]) -> None:
        """a box between two game positions with one morph target per game frame: frame k is the box raised lifts[k]"""
        self.box(mn, mx, material)
        prim: Json = self.meshes[-1]["primitives"][0]  # type: ignore[index]
        count: int = self.accessors[prim["attributes"]["POSITION"]]["count"]  # type: ignore[index,assignment]
        prim["targets"] = [
            {"POSITION": self.accessor(struct.pack("<3f", 0.0, lift, 0.0) * count, 5126, count, "VEC3")}
            for lift in lifts
        ]

    def skinned_bar(self, mn: Vec, mx: Vec, material: int, *, pivot_z: float, degrees: float) -> None:
        """a box between two game positions cut at pivot_z: the lower part follows joint 0, the upper part joint 1, and
        the clip "bend" (1 second) turns joint 1 about the game x axis by degrees. One skin per file"""
        pos: list[Vec] = []
        nrm: list[Vec] = []
        uvs: list[UV] = []
        idx: list[int] = []
        joint: list[int] = []
        for k, (lo, hi) in enumerate(((mn[2], pivot_z), (pivot_z, mx[2]))):
            p, n, t, i = box_vertices((mn[0], mn[1], lo), (mx[0], mx[1], hi))
            idx += [len(pos) + v for v in i]
            pos += p
            nrm += n
            uvs += t
            joint += [k] * len(p)
        self.mesh(pos, nrm, uvs, idx, material, name="bar", joint=joint)
        # the two joints, the second a child of the first, at the pivot
        first = len(self.nodes)
        self.nodes.append({"name": "j0", "translation": [0.0, 0.0, 0.0], "children": [first + 1]})
        self.nodes.append({"name": "j1", "translation": [0.0, pivot_z, 0.0]})
        rotation = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
        inverse_bind = b"".join(struct.pack("<16f", *rotation, 0.0, -dy, 0.0, 1.0) for dy in (0.0, pivot_z))
        self.skins.append(
            {
                "joints": [first, first + 1],
                "inverseBindMatrices": self.accessor(inverse_bind, 5126, 2, "MAT4"),
                "skeleton": first,
            }
        )
        half = math.radians(degrees) / 2
        times = self.accessor(struct.pack("<2f", 0.0, 1.0), 5126, 2, "SCALAR", mn=[0.0], mx=[1.0])
        quats = self.accessor(
            struct.pack("<8f", 0.0, 0.0, 0.0, 1.0, math.sin(half), 0.0, 0.0, math.cos(half)), 5126, 2, "VEC4"
        )
        self.animations.append(
            {
                "name": "bend",
                "samplers": [{"input": times, "output": quats, "interpolation": "LINEAR"}],
                "channels": [{"sampler": 0, "target": {"node": first + 1, "path": "rotation"}}],
            }
        )

    def pack(self, asset_extras: Json | None = None) -> bytes:
        while len(self.bin) % 4:
            self.bin.append(0)
        children = {c for n in self.nodes for c in n.get("children", ())}  # type: ignore[attr-defined]
        j: Json = {
            "asset": {"version": "2.0", **({"extras": asset_extras} if asset_extras else {})},
            "scene": 0,
            "scenes": [{"nodes": [k for k in range(len(self.nodes)) if k not in children]}],
            "nodes": self.nodes,
            "meshes": self.meshes,
            "buffers": [{"byteLength": len(self.bin)}],
            "bufferViews": self.views,
            "accessors": self.accessors,
        }
        if self.extensions:
            j["extensionsUsed"] = self.extensions
        if self.lights:
            j["extensions"] = {"KHR_lights_punctual": {"lights": self.lights}}
        for key, items in (
            ("images", self.images),
            ("textures", self.textures),
            ("materials", self.materials),
            ("skins", self.skins),
            ("animations", self.animations),
        ):
            if items:
                j[key] = items
        js = json.dumps(j, separators=(",", ":")).encode()
        js += b" " * (-len(js) % 4)
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        return (
            struct.pack("<III", 0x46546C67, 2, total)
            + struct.pack("<II", len(js), 0x4E4F534A)
            + js
            + struct.pack("<II", len(self.bin), 0x004E4942)
            + bytes(self.bin)
        )


def from_game(p: Vec) -> tuple[float, float, float]:
    """game (x forward, y left, z up) -> glTF (x, z, -y)"""
    return (p[0], p[2], -p[1])


def glb_box(mn: Vec, mx: Vec, png_bytes: bytes, factor: Sequence[float] | None = None) -> bytes:
    """a static glTF box (outward faces, counter-clockwise from outside in glTF terms)"""
    g = Glb()
    g.box(mn, mx, g.material_png("box", png_bytes, factor))
    return g.pack()


# ---- sprite ----


def wav(samples: int = 64, rate: int = 11025) -> bytes:
    """a silent 8-bit mono WAV of that many samples"""
    data = bytes([128]) * samples
    fmt = struct.pack("<HHIIHH", 1, 1, rate, rate, 1, 8)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def sp2(frames: Sequence[tuple[int, int, int, int, str]]) -> bytes:
    """frames: [(width, height, origin_x, origin_y, image name)]"""
    out = struct.pack("<3i", 0x32534449, 2, len(frames))
    for w, h, ox, oy, name in frames:
        out += struct.pack("<4i", w, h, ox, oy) + name.encode().ljust(64, b"\0")
    return out
