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
"""formats.py: writers for the game's file formats, from numbers: PCX (palette), TGA, PNG, MD2, MDX, MD3, glTF (.glb),
SP2 and the IBSP 38 map (bsp.py). Nothing here comes from game data. Standard library only.

Alias model winding: (p1 - p0) x (p2 - p0) points INTO the solid (the MD2 / MDX order).
"""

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
    """an uncompressed 32-bit TGA, top-down: px is a list of w * h (r, g, b, a)"""
    hdr = bytearray(18)
    hdr[2] = 2
    hdr[12], hdr[13], hdr[14], hdr[15] = w & 255, w >> 8, h & 255, h >> 8
    hdr[16] = 32
    hdr[17] = 8 | 0x20
    return bytes(hdr) + b"".join(bytes((b, g, r, a)) for (r, g, b, a) in px)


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


def font(w: int = 128, h: int = 128, colour: RGB = (230, 230, 230)) -> list[RGBA]:
    """a 16 x 16 cell console font: each character is a pattern of its code's bits (unreadable, but every glyph
    differs)"""
    px = [(0, 0, 0, 0)] * (w * h)
    cw, ch = w // 16, h // 16
    for code in range(256):
        cx, cy = (code & 15) * cw, (code >> 4) * ch
        for k in range(8):
            if (code | 0x80) & (1 << k):
                x0, y0 = cx + 1 + (k & 1) * (cw // 2 - 1), cy + 1 + (k >> 1) * (ch // 4)
                for y in range(y0, min(y0 + ch // 4 - 1, cy + ch)):
                    for x in range(x0, min(x0 + cw // 2 - 2, cx + cw)):
                        px[y * w + x] = (*colour, 255)
    return px


# ---- alias models ----


ANORMS_H = Path(__file__).resolve().parents[3] / "ref_gl" / "anorms.h"


@cache
def _anorms() -> tuple[Point, ...]:
    """the 162 normals of the MD2 / MDX format, from the renderer's ref_gl/anorms.h"""
    lines = (line.strip() for line in ANORMS_H.read_text(encoding="latin-1").splitlines())
    return tuple(tuple(float(v) for v in line.strip("{},").split(",")) for line in lines if line.startswith("{"))


def normal_index(n: Vec) -> int:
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


class AliasMesh:
    """triangles with a sub-object each; frames are lists of per-corner positions (one vertex per triangle corner)"""

    def __init__(self) -> None:
        self.tris: list[tuple[int, Vec, Sequence[UV]]] = []  # (subobject, normal, uv corners)
        self.frames: list[list[list[Point]]] = []  # [frame][tri][corner] -> (x, y, z)
        self.names: list[str] = []

    @staticmethod
    def boxes(
        parts: Sequence[tuple[int, Vec, Vec]], frames: Sequence[Sequence[Vec]], names: Sequence[str] | None = None
    ) -> "AliasMesh":
        """parts: [(subobject, mins, maxs)]; frames: list of per-frame offsets [(dx, dy, dz) per part]"""
        m = AliasMesh()
        base = [(obj, box_faces(mn, mx)) for obj, mn, mx in parts]
        for obj, faces in base:
            for n, _, uv in faces:
                m.tris.append((obj, n, uv))
        for f, offs in enumerate(frames):
            fr = []
            for (_, faces), off in zip(base, offs, strict=True):
                for _, pts, _ in faces:
                    fr.append([tuple(p[i] + off[i] for i in range(3)) for p in pts])
            m.frames.append(fr)
            m.names.append(names[f] if names else f"frame{f:02d}")
        return m


def _quantise(frame: Sequence[Sequence[Point]]) -> tuple[list[float], list[float], list[list[tuple[int, ...]]]]:
    pts = [p for tri in frame for p in tri]
    mn = [min(p[i] for p in pts) for i in range(3)]
    mx = [max(p[i] for p in pts) for i in range(3)]
    scale = [(mx[i] - mn[i]) / 255.0 or 1.0 for i in range(3)]
    q = [[tuple(round((p[i] - mn[i]) / scale[i]) for i in range(3)) for p in tri] for tri in frame]
    return scale, mn, q


def mdx(mesh: AliasMesh, skins: Sequence[str], skin_wh: tuple[int, int] = (64, 64)) -> bytes:
    """an MDX (Kingpin) file: one vertex per triangle corner, one strip of three per triangle, per-object bounding
    boxes"""
    ntri = len(mesh.tris)
    nxyz = ntri * 3
    nobj = max(t[0] for t in mesh.tris) + 1
    nf = len(mesh.frames)
    framesize = 40 + 4 * nxyz
    ofs_skins = 92
    ofs_tris = ofs_skins + 64 * len(skins)
    ofs_frames = ofs_tris + 12 * ntri
    g = b""
    for k, (obj, _, uv) in enumerate(mesh.tris):
        g += struct.pack("<ii", 3, obj) + b"".join(struct.pack("<ffi", uv[c][0], uv[c][1], k * 3 + c) for c in range(3))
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
    body = b"".join(s.encode().ljust(64, b"\0") for s in skins)
    body += b"".join(struct.pack("<6h", k * 3, k * 3 + 1, k * 3 + 2, 0, 0, 0) for k in range(ntri))
    body += _frames(mesh)
    body += g
    body += b"".join(struct.pack("<i", mesh.tris[v // 3][0]) for v in range(nxyz))
    for obj in range(nobj):
        for frame in mesh.frames:
            pts = [p for k, tri in enumerate(frame) if mesh.tris[k][0] == obj for p in tri]
            mn = [min(p[i] for p in pts) for i in range(3)]
            mx = [max(p[i] for p in pts) for i in range(3)]
            body += struct.pack("<6f", *mn, *mx)
    return hdr + body


def _frames(mesh: AliasMesh) -> bytes:
    """the frames of an MD2 or MDX: per frame its scale, offset and name, then each vertex quantised with its normal
    index"""
    out = b""
    for f, frame in enumerate(mesh.frames):
        scale, mn, q = _quantise(frame)
        out += struct.pack("<3f3f", *scale, *mn) + mesh.names[f].encode()[:15].ljust(16, b"\0")
        for k, tri in enumerate(q):
            ni = normal_index(mesh.tris[k][1])
            out += b"".join(bytes((v[0], v[1], v[2], ni)) for v in tri)
    return out


def md2(mesh: AliasMesh, skins: Sequence[str], skin_wh: tuple[int, int] = (64, 64)) -> bytes:
    """an MD2 file (one sub-object): one vertex and one st per triangle corner, one strip of three per triangle"""
    ntri = len(mesh.tris)
    nxyz = ntri * 3
    nf = len(mesh.frames)
    framesize = 40 + 4 * nxyz
    ofs_skins = 68
    ofs_st = ofs_skins + 64 * len(skins)
    ofs_tris = ofs_st + 4 * nxyz
    ofs_frames = ofs_tris + 12 * ntri
    g = b""
    for k, (_, _, uv) in enumerate(mesh.tris):
        g += struct.pack("<i", 3) + b"".join(struct.pack("<ffi", uv[c][0], uv[c][1], k * 3 + c) for c in range(3))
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
        nxyz,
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
    body += b"".join(struct.pack("<6h", k * 3, k * 3 + 1, k * 3 + 2, k * 3, k * 3 + 1, k * 3 + 2) for k in range(ntri))
    body += _frames(mesh)
    return hdr + body + g


# ---- MD3 ----

TWO_PI = 2.0 * math.pi
EPSILON = 1e-12


def md3_normal(n: Vec) -> int:
    x, y, z = n
    length = math.sqrt(x * x + y * y + z * z) or 1.0
    x, y, z = x / length, y / length, z / length
    lng = math.acos(max(-1.0, min(1.0, z)))
    lat = math.atan2(y, x) if abs(x) > EPSILON or abs(y) > EPSILON else 0.0
    v = ((round(lat * 256 / TWO_PI) & 255) << 8) | (round(lng * 256 / TWO_PI) & 255)
    return v - 0x10000 if v & 0x8000 else v


def md3(mesh: AliasMesh, shader: str = "", name: str = "gen") -> bytes:
    """an MD3 file of one surface from an AliasMesh (the same corner order and winding)"""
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
    for frame in mesh.frames:
        for k, tri in enumerate(frame):
            code = md3_normal(mesh.tris[k][1])
            surf += b"".join(struct.pack("<4h", *(round(c * 64) for c in p), code) for p in tri)
    ofs_frames, ofs_surf = 108, 108 + 56 * nf
    out = (
        b"IDP3"
        + struct.pack("<i", 15)
        + name.encode().ljust(64, b"\0")
        + struct.pack("<9i", 0, nf, 0, 1, 0, ofs_frames, ofs_surf, ofs_surf, ofs_surf + len(surf))
    )
    for f, frame in enumerate(mesh.frames):
        pts = [p for tri in frame for p in tri]
        mn = [min(p[i] for p in pts) for i in range(3)]
        mx = [max(p[i] for p in pts) for i in range(3)]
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
        self.images.append({"bufferView": self.view(png_bytes), "mimeType": "image/png", "name": name})
        self.textures.append({"source": len(self.images) - 1})
        pbr: Json = {"baseColorTexture": {"index": len(self.textures) - 1}}
        if factor is not None:
            pbr["baseColorFactor"] = factor
        self.materials.append({"name": name, "pbrMetallicRoughness": pbr})
        return len(self.materials) - 1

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
    ) -> None:
        """positions in glTF axes (x, y up, z): use from_game()"""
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
        if material is not None:
            p["material"] = material
        self.meshes.append({"primitives": [p]})
        n: Json = {"name": name, "mesh": len(self.meshes) - 1}
        if extras:
            n["extras"] = extras
        self.nodes.append(n)

    def pack(self) -> bytes:
        while len(self.bin) % 4:
            self.bin.append(0)
        j: Json = {
            "asset": {"version": "2.0"},
            "scene": 0,
            "scenes": [{"nodes": list(range(len(self.nodes)))}],
            "nodes": self.nodes,
            "meshes": self.meshes,
            "buffers": [{"byteLength": len(self.bin)}],
            "bufferViews": self.views,
            "accessors": self.accessors,
        }
        for key, items in (("images", self.images), ("textures", self.textures), ("materials", self.materials)):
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
    mat = g.material_png("box", png_bytes, factor)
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
    g.mesh(pos, nrm, uvs, idx, mat)
    return g.pack()


# ---- sprite ----


def sp2(frames: Sequence[tuple[int, int, int, int, str]]) -> bytes:
    """frames: [(width, height, origin_x, origin_y, image name)]"""
    out = struct.pack("<3i", 0x32534449, 2, len(frames))
    for w, h, ox, oy, name in frames:
        out += struct.pack("<4i", w, h, ox, oy) + name.encode().ljust(64, b"\0")
    return out
