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
"""worst.py: files at the loaders' limits. Each file sits on as many upper boundaries of the tables as fit at once, and
is checked as a normal case: its derived values (the test of each file, tests/README.md). They are made when their test
runs, in a folder of their own, and are not a group of the unit tests."""

import struct
from collections.abc import Callable, Iterator

from loaders.cases import ERR_FATAL, Case, Drop, Ok
from loaders.cases import bsp_collision as bc
from loaders.cases import pak as pakcases
from loaders.cases.entities import WORLD
from loaders.cases.wav import LOADAS8, SPEED, engine_fields
from loaders.formats import alias, bsp, tga, wav
from loaders.formats.alias import Alias, Bbox, Frame, Group, Sfxdef, Sfxentry, Triangle, Trivertx
from loaders.formats.common import pixel_hash

# ---- worst.tga_rle ----


HASHED_PIXELS = 8192  # the pictures up to this size are compared pixel for pixel


def rle_picture(w: int, h: int, packet: int) -> tuple[bytes, bytes]:
    """a type 10 file of w by h whose run packets are `packet` pixels long, so that they go on over the end of a row
    (rows bottom-up), and the pixels it must give (RGBA, top row first). The colour changes with each packet."""
    n = w * h
    pixels = bytearray()  # in file order (bottom row first), as RGBA
    data = bytearray()
    done = 0
    k = 0
    while done < n:
        count = min(packet, n - done)
        r, g, b, a = (k * 37) % 256, (k * 91 + 5) % 256, (k * 13 + 77) % 256, 255 - k % 7
        data += bytes((0x80 | (count - 1), b, g, r, a))
        pixels += bytes((r, g, b, a)) * count
        done += count
        k += 1
    rows = [bytes(pixels[i * w * 4 : (i + 1) * w * 4]) for i in range(h)]
    top_down = b"".join(reversed(rows))
    return bytes(tga.Tga(tga.header(w, h, tga.TYPE_RLE, 32), data=bytes(data)).build()), top_down


def tga_cases() -> Iterator[Case]:
    for w, h, packet in ((4096, 4096, 127), (8192, 1, 100), (1, 8192, 100)):
        file, pixels = rle_picture(w, h, packet)
        # the hash of 4096 x 4096 pixels is left out: the format's own FNV in Python takes minutes
        want = {"width": str(w), "height": str(h)}
        if w * h <= HASHED_PIXELS:
            want["pixels"] = pixel_hash(pixels)
        yield Case(
            f"worst.tga_rle.{w}x{h}",
            "TGA-03",
            f"a run-length picture of {w} by {h} with packets that go over the end of a row",
            file,
            Ok(want),
            "n/a",
            loader="tga",
            folder="pics",
            ext="tga",
        )


# ---- worst.mdx_frames and worst.mdx_verts ----


def triangle_fan_model(*, nverts: int, ntris: int, frames: int, skins: int, objects: int, effects: bool) -> Alias:
    """an MDX of nverts vertices and ntris triangles (one strip of three for each, the sub-objects in turn), frames
    frames, skins skins and some effects, in the container's own order of sections"""
    m = alias.minimal(mdx=True, frames=frames, nverts=nverts, objects=objects)
    m.skins = [alias.skin(f"models/gen/skin{i}.tga") for i in range(skins)]
    verts = [Trivertx([i % 256, (i * 7) % 256, (i * 13) % 256], i % 162) for i in range(nverts)]
    m.frames = [
        Frame((0.25, 0.25, 0.25), (-16.0, -16.0, -16.0), f"frame{i:04d}".encode(), list(verts)) for i in range(frames)
    ]
    m.tris = [Triangle([t % nverts, (t + 1) % nverts, (t + 2) % nverts], [0, 1, 2]) for t in range(ntris)]
    m.st = []
    groups = [
        Group(
            [(0.0, 0.0, t % nverts), (1.0, 0.0, (t + 1) % nverts), (0.0, 1.0, (t + 2) % nverts)],
            obj=t % objects,
        )
        for t in range(ntris)
    ]
    m.glcmds = alias.glcmd_words(groups, mdx=True)
    m.vertexinfo = [0] * nverts
    m.bboxes = [Bbox([-16.0, -16.0, -16.0], [47.75, -16.0, -16.0]) for _ in range(frames * objects)]
    if effects:
        m.sfxdefines = [Sfxdef(99 + i, 0, 0, 0, 0.0, 0, 1.0, 1, 1, 0, 1, 0, 1, 1, 1, 1, 0) for i in range(8)]
        m.sfxentries = [Sfxentry(i % nverts, i % 8, i % 2, bytes([0xFF]) * 128) for i in range(32)]
    return m


def model_cases(which: str) -> Iterator[Case]:
    if which == "mdx_frames":
        m = alias.minimal(mdx=True, frames=1024)
        name, doc = "worst.mdx_frames.frames_1024", "1024 frames of a small mesh"
    else:
        m = triangle_fan_model(nverts=2048, ntris=4096, frames=1, skins=64, objects=9, effects=True)
        # as many frames as fit under the largest file size (ofs_end 0x200000)
        frames = (0x200000 - len(m.build())) // (40 + 2048 * 4 + 24 * 9) - 1
        m = triangle_fan_model(nverts=2048, ntris=4096, frames=max(frames, 1), skins=64, objects=9, effects=True)
        name, doc = "worst.mdx_verts.verts_2048", "2048 vertices, 4096 triangles, 64 skins, 9 sub-objects, effects"
    yield Case(
        name, "ALIAS-WORST", doc, m.build(), Ok(), "n/a", model=m, loader="model", folder="models/gen", ext="mdx"
    )


# ---- worst.wav_long ----


def long_wav(seconds: int, rate: int, channels: int, bits: int) -> bytes:
    """seconds of the format's ramp (it repeats every 256 frames, so one period is made and repeated)"""
    frames = seconds * rate
    period = wav.pcm_data(256, channels, bits)
    samples = period * (frames // 256) + wav.pcm_data(frames % 256, channels, bits)
    return wav.wav([wav.fmt(wav.PCM, channels, rate, bits), wav.data(samples)])


def wav_cases() -> Iterator[Case]:
    for label, rate, channels in (("48000_stereo", 48000, 2), ("44100_mono", 44100, 1)):
        data = long_wav(60, rate, channels, 16)
        info = wav.check(data)
        assert not isinstance(info, str)  # noqa: S101
        # the hash of the samples as floats is left out: the format's own FNV in Python takes minutes
        want = {
            "format": str(info.format),
            "channels": str(info.channels),
            "rate": str(info.rate),
            "bits": str(info.bits),
            "frames": str(info.frames),
            "loopstart": str(info.loopstart),
            "dataofs": str(info.dataofs),
            "retail": str(info.retail),
        }
        yield Case(
            f"worst.wav_long.{label}",
            "WAV-WORST",
            f"60 seconds at {rate} Hz, {channels} channel(s), 16 bit",
            data,
            Ok(want),
            "n/a",
            engine=Ok(engine_fields(info, SPEED, loadas8=LOADAS8)),
            loader="wav",
            engine_loader="sound",
            folder="sound/gen",
            ext="wav",
        )


# ---- worst.map_collision ----


def map_cases() -> Iterator[Case]:
    b = bsp.minimal()
    for _lump, _limit, fits, grow in bc.LIMITS:
        grow(b, fits)
    b.entities = WORLD + b" " * (bsp.MAX_MAP_ENTSTRING - len(WORLD))
    yield Case(
        "worst.map_collision.every_count_at_most",
        "BSP-CM-01",
        "every count at the most Kingpin 1.21's collision map holds, the entity string at 0x40000",
        b.build(),
        Ok(),
        "n/a",
        engine=Ok(),
        bsp=b,
    )


# ---- worst.map_render ----

GRID = 256  # the vertexes are a GRID x GRID lattice of 16-unit squares, 65536 in all


def render_map() -> bsp.Bsp:
    """a lattice of quads on shared vertexes and edges until the edge lump is full, each with four light styles (one
    animated, one switchable, one high) and a texinfo from closed chains of 8, the lighting at four times the
    original limit, 1024 models, the visibility lump at its limit"""
    b = bsp.minimal()
    quads_in_a_row = GRID - 1
    b.vertexes = [bsp.Vertex([16.0 * x, 16.0 * y, 0.0]) for y in range(GRID) for x in range(GRID)]
    b.edges = [bsp.Edge([0, 0])]
    b.surfedges = []
    b.faces = []
    index: dict[tuple[int, int], int] = {}

    def surfedge(a: int, c: int) -> int:
        if (c, a) in index:
            return -index[(c, a)]
        if (a, c) not in index:
            index[(a, c)] = len(b.edges)
            b.edges.append(bsp.Edge([a, c]))
        return index[(a, c)]

    b.texinfo = []
    for t in range(bsp.MAX_MAP_TEXINFO):
        bsp.add_texinfo(b, chain=t - t % 8 + (t % 8 + 1) % 8)
    styles = [0, 5, 32, 200]
    q = 0
    while (
        q < bsp.MAX_MAP_FACES - 1
        and len(b.edges) + 4 < bsp.MAX_MAP_EDGES - 3
        and len(b.surfedges) + 4 + 3 <= bsp.MAX_MAP_SURFEDGES - 1
    ):
        x, y = q % quads_in_a_row, q // quads_in_a_row
        v = y * GRID + x
        ring = [v, v + GRID, v + GRID + 1, v + 1]
        first = len(b.surfedges)
        b.surfedges += [surfedge(ring[i], ring[(i + 1) % 4]) for i in range(4)]
        b.faces.append(bsp.Face(0, 0, first, 4, q % bsp.MAX_MAP_TEXINFO, list(styles), 0))
        q += 1
    first = len(b.surfedges)  # a last triangle
    b.surfedges += [surfedge(0, GRID), surfedge(GRID, GRID + 1), surfedge(GRID + 1, 0)]
    b.faces.append(bsp.Face(0, 0, first, 3, 0, list(styles), 0))
    while len(b.edges) < bsp.MAX_MAP_EDGES:
        b.edges.append(bsp.Edge([0, 0]))
    at = 0
    for i in range(len(b.faces)):
        b.faces[i].lightofs = at
        at += b.face_lightmap_bytes(i)
    b.lighting = bytes([128]) * max(at, 4 * bsp.MAX_MAP_LIGHTING)
    n = len(b.faces)
    # the loader reads a leaf face number as a signed short: the faces a leaf can name are the first 32768
    b.leaffaces = [i % 32768 for i in range(bsp.MAX_MAP_LEAFFACES)]
    b.leafs[1].firstleafface, b.leafs[1].numleaffaces = 0, 65535
    b.nodes[0].firstface, b.nodes[0].numfaces = 0, 0
    b.models = [bsp.Model([0.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 0.0, 0.0], 0, 0, n)] + [
        bsp.Model([0.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 0.0, 0.0], 0, i, 1) for i in range(bsp.MAX_MAP_MODELS - 1)
    ]
    b.visibility = struct.pack("<i", 0) + bytes(bsp.MAX_MAP_VISIBILITY - 4)
    return b


def render_cases() -> Iterator[Case]:
    b = render_map()
    yield Case(
        "worst.map_render.lattice",
        "BSP-WORST",
        "a lattice of faces with four light styles each, the lumps at their limits",
        b.build(),
        Ok(),
        "n/a",
        bsp=b,
    )


# ---- worst.map_hunk ----

HUNK_FACES = 7200  # faces of HUNK_CORNERS corners: about 51 MB of polygons, more than the renderer's hunk (24 MB of a
# 32-bit one, 48 MB of a 64-bit one: gl_model.c) holds
HUNK_CORNERS = 252
# the 32-bit renderer's hunk says so when it runs out; the 64-bit one's commit of the pages past its end fails first
# ("VirtualAlloc commit failed", over two lines, of which the loader reports the first word)
HUNK_MESSAGE = r"Hunk_Alloc overflow|VirtualAlloc"


def hunk_map() -> bsp.Bsp:
    """one polygon of 252 corners, evenly round the 64-unit square of bsp.minimal(), which HUNK_FACES faces share: the
    renderer builds each face's polygon in the hunk (28 bytes a corner) and the hunk runs out"""
    b = bsp.minimal()
    n = HUNK_CORNERS
    square = [(0.0, 0.0), (0.0, 64.0), (64.0, 64.0), (64.0, 0.0)]
    points = []
    for i in range(n):
        edge, along = divmod(i * 4, n)
        (x0, y0), (x1, y1) = square[edge], square[(edge + 1) % 4]
        points.append((x0 + (x1 - x0) * along / n, y0 + (y1 - y0) * along / n))
    b.vertexes = [bsp.Vertex([x, y, 0.0]) for x, y in points]
    b.edges = [bsp.Edge([0, 0]), *(bsp.Edge([i, (i + 1) % n]) for i in range(n))]
    b.surfedges = list(range(1, n + 1))
    b.faces = [bsp.Face(0, 0, 0, n, 0, [bsp.STYLE_NONE] * bsp.MAXLIGHTMAPS, -1) for _ in range(HUNK_FACES)]
    b.models[0].numfaces = HUNK_FACES
    return b


def hunk_cases() -> Iterator[Case]:
    b = hunk_map()
    yield Case(
        "worst.map_hunk.polygons",
        "BSP-WORST",
        f"{HUNK_FACES} faces of {HUNK_CORNERS} corners: the polygons are more than the hunk holds, and the game ends",
        b.build(),
        Drop(HUNK_MESSAGE, ERR_FATAL),
        "n/a",
        bsp=b,
    )


# ---- worst.pak_4096 ----


def pak_cases() -> Iterator[Case]:
    """a downloaded pak of 4096 files (the most): one file of each type FS_DownloadAllowed takes in each of its folders
    (maps, models, images, sounds, a pak in the root, the two player text files), the rest ordinary model names"""
    names = [f"{folder}/gen/x{ext}" for ext, folders in pakcases.TYPES for folder in folders]
    names += ["x.pak", "players/male_x/skinfolder.txt", "players/male_x/extras.txt"]
    names += [f"models/gen/n{i:04d}.md2" for i in range(4096 - len(names))]
    p = pakcases.entries(names, 16)
    c = pakcases.downloaded(
        "worst.pak_4096.downloaded",
        "a downloaded pak of 4096 files, every kind of download in it",
        p,
        p.names(),
        pakcases.ok(pakcases.kept(p)),
    )
    yield c


# the files: each makes only its own cases
FILES: dict[str, Callable[[], Iterator[Case]]] = {
    "map_render": render_cases,
    "map_collision": map_cases,
    "map_hunk": hunk_cases,
    "mdx_verts": lambda: model_cases("mdx_verts"),
    "mdx_frames": lambda: model_cases("mdx_frames"),
    "tga_rle": tga_cases,
    "wav_long": wav_cases,
    "pak_4096": pak_cases,
}


def cases() -> Iterator[Case]:
    for make in FILES.values():
        yield from make()
