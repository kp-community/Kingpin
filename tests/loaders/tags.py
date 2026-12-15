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
# ruff: noqa: C901, PLR0912, PLR0915, PLR2004, PLR0917, E501, FBT001
"""tags.py: the feature tags of a file (vocabulary 1): `family.feature` or `family.feature=value`, sorted and unique, with
every count that has an engine limit put in a bucket against that limit. The limits, the flag names and the version numbers
are read from the engine's headers (ref_gl/qfiles.h, ref_gl/q_shared.h), never typed here. A tag describes a file; it never
decides whether the file loads. Each file is read once through bounds-checked reads: a read that fails sets the file's
`err` and the tag `x.damaged`, and the file still gets its tags (so a damaged case is described too)."""

import contextlib
import math
import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

VOCABULARY = 1
MAX_TAGS = 768  # the most tags one file keeps
TAG_LEN = 96  # the longest tag, with its end
ROOT = Path(__file__).resolve().parents[2]
HEADERS = ("ref_gl/qfiles.h", "ref_gl/q_shared.h")

# ---- the engine's own numbers ----

_DEFINE = re.compile(r"^#define\s+(\w+)\s+(.+?)\s*(?://.*|/\*.*)?$")


def read_defines() -> dict[str, int]:
    """every `#define NAME <integer expression>` of the headers (an expression may use the names defined before it)"""
    out: dict[str, int] = {}
    for rel in HEADERS:
        for line in (ROOT / rel).read_text(encoding="latin-1").splitlines():
            m = _DEFINE.match(line.strip())
            if not m or "(" in m.group(1):
                continue
            expr = re.sub(r"\b(\d+)[uUlL]+\b", r"\1", m.group(2))
            expr = re.sub(r"'(.)'", lambda c: str(ord(c.group(1))), expr)  # a character constant
            expr = re.sub(r"(\w+)", lambda w: str(out[w.group(1)]) if w.group(1) in out else w.group(1), expr)
            if re.fullmatch(r"[0-9a-fA-Fx+\-*/()<>| &~]+", expr):
                with contextlib.suppress(SyntaxError, TypeError, ValueError, NameError):
                    out[m.group(1)] = int(eval(expr.replace("/", "//")))  # noqa: S307 (an integer expression of our own header)
    return out


D = read_defines()


SURF_NAMES = [
    "SURF_LIGHT", "SURF_SLICK", "SURF_SKY", "SURF_WARP", "SURF_TRANS33", "SURF_TRANS66", "SURF_FLOWING", "SURF_NODRAW",
    "SURF_BURNT", "SURF_SPECULAR", "SURF_DIFFUSE", "SURF_ALPHA", "SURF_REFLECT_WEAK", "SURF_REFLECT_STRONG", "SURF_WATER",
    "SURF_CONCRETE", "SURF_FABRIC", "SURF_GRAVEL", "SURF_METAL", "SURF_METAL_L", "SURF_SNOW", "SURF_TILE", "SURF_WOOD",
    "SURF_REFLECT_FAKE", "SURF_REFLECT_LIGHT",
]  # fmt: skip
CONT_NAMES = [
    "CONTENTS_SOLID", "CONTENTS_WINDOW", "CONTENTS_AUX", "CONTENTS_LAVA", "CONTENTS_SLIME", "CONTENTS_WATER", "CONTENTS_MIST",
    "CONTENTS_ALPHA", "CONTENTS_AREAPORTAL", "CONTENTS_PLAYERCLIP", "CONTENTS_MONSTERCLIP", "CONTENTS_CURRENT_0",
    "CONTENTS_CURRENT_90", "CONTENTS_CURRENT_180", "CONTENTS_CURRENT_270", "CONTENTS_CURRENT_UP", "CONTENTS_CURRENT_DOWN",
    "CONTENTS_ORIGIN", "CONTENTS_MONSTER", "CONTENTS_DEADMONSTER", "CONTENTS_DETAIL", "CONTENTS_TRANSLUCENT", "CONTENTS_LADDER",
]  # fmt: skip
SFX_NAMES = [
    "SFX_FLAG_GRAVITY", "SFX_FLAG_SURFACE_EFFECT", "SFX_FLAG_NO_FLIP", "SFX_FLAG_LIGHTFLARE", "SFX_FLAG_DEPTHHACK",
    "SFX_FLAG_UPRIGHT", "SFX_FLAG_VEL_IS_ANGLES", "SFX_FLAG_ADDITIVE_BLEND", "SFX_FLAG_ALPHA_IS_FRAME",
    "SFX_FLAG_VEL_IS_COLOR_MODULATION", "SFX_FLAG_CLOSE_CULL",
]  # fmt: skip

LUMP_NAMES = [
    "entities", "planes", "vertexes", "visibility", "nodes", "texinfo", "faces", "lighting", "leafs", "leaffaces",
    "leafbrushes", "edges", "surfedges", "models", "brushes", "brushsides", "pop", "areas", "areaportals",
]  # fmt: skip
# the size of one item of each lump (the byte lumps are 1); the engine's structures are fixed in qfiles.h by static asserts
LUMP_SIZE = [1, 20, 12, 1, 28, 76, 20, 1, 28, 2, 2, 4, 4, 48, 12, 4, 1, 8, 8]
HEADER_LUMPS = D["HEADER_LUMPS"]
HEADER_SIZE = 8 + 8 * HEADER_LUMPS
DMDL_SIZE, DMDX_SIZE, SFXDEF_SIZE, SFXENTRY_SIZE, BBOX_SIZE, SPRFRAME_SIZE, MIPTEX_SIZE = 68, 92, 68, 140, 24, 80, 100
(L_ENTITIES, L_PLANES, L_VERTEXES, L_VISIBILITY, L_NODES, L_TEXINFO, L_FACES, L_LIGHTING, L_LEAFS, L_LEAFFACES) = range(
    10
)
(L_LEAFBRUSHES, L_EDGES, L_SURFEDGES, L_MODELS, L_BRUSHES, L_BRUSHSIDES, L_POP, L_AREAS, L_AREAPORTALS) = range(10, 19)
LIGHT_BYTES = D["MAX_MAP_LIGHTING"]


@dataclass
class Tagger:
    """the line being built for one file"""

    data: bytes
    rel: str
    tags: dict[str, None] = field(default_factory=dict)  # in the order they were found
    err: str = ""

    def tag(self, text: str) -> None:
        """a tag is cut at TAG_LEN - 1 characters, and a file keeps its first MAX_TAGS tags (as the C census does)"""
        text = text[: TAG_LEN - 1]
        if text not in self.tags and len(self.tags) < MAX_TAGS:
            self.tags[text] = None

    def damaged(self, why: str) -> None:
        self.tag("x.damaged")
        self.err = self.err or why

    def bucket(self, family: str, n: int, limit: int) -> None:
        self.tag(
            f"{family}={'0' if n == 0 else 'over' if n > limit else 'near' if n * 4 > limit * 3 else 'mid' if n * 10 >= limit else 'low'}"
        )

    def at(self, ofs: int, n: int, what: str) -> bool:
        if ofs < 0 or n < 0 or ofs + n > len(self.data):
            self.damaged(f"{what} outside the file")
            return False
        return True

    def i32(self, ofs: int) -> int:
        return int(struct.unpack_from("<i", self.data, ofs)[0])

    def u32(self, ofs: int) -> int:
        return int(struct.unpack_from("<I", self.data, ofs)[0])

    def i16(self, ofs: int) -> int:
        return int(struct.unpack_from("<h", self.data, ofs)[0])

    def u16(self, ofs: int) -> int:
        return int(struct.unpack_from("<H", self.data, ofs)[0])

    def bits(self, family: str, v: int, names: list[str]) -> None:
        """one tag per bit of v that has a name; =unknown when bits remain"""
        known = 0
        for n in names:
            known |= D[n]
            if v & D[n]:
                self.tag(f"{family}={n}")
        if v & ~known & 0xFFFFFFFF:
            self.tag(f"{family}=unknown")


def has_upper(s: str) -> bool:
    return any("A" <= c <= "Z" for c in s)


def closed_name(s: str) -> str:
    """a name made of [a-z0-9_] up to 32 characters, else "other": the closed rule for keys and class names"""
    return s if s and len(s) <= 32 and re.fullmatch(r"[a-z0-9_]+", s) else "other"


def c_string(raw: bytes) -> str:
    """the bytes up to the first NUL, as the loaders read a fixed name field (latin-1: one character a byte)"""
    return raw.split(b"\0", 1)[0].decode("latin-1")


def is_pow2(v: int) -> bool:
    return v > 0 and not v & (v - 1)


# ---- maps ----


def map_layout(t: Tagger, lumps: list[tuple[int, int]]) -> tuple[list[bytes | None], list[int], list[int]]:
    """the lump table: emptiness, alignment, overlap, order. Returns each lump's bytes (None: empty or outside), its item count and its size"""
    flen = len(t.data)
    lp: list[bytes | None] = [None] * HEADER_LUMPS
    ln = [0] * HEADER_LUMPS
    lbytes = [0] * HEADER_LUMPS
    spans: list[tuple[int, int, int]] = []
    for i, (ofs, length) in enumerate(lumps):
        if length == 0:
            t.tag(f"bsp.lump.{LUMP_NAMES[i]}=empty")
            t.tag(f"bsp.lump.empty_ofs={'zero' if ofs == 0 else 'in_file' if 0 < ofs <= flen else 'past_end'}")
            continue
        if ofs < 0 or length < 0 or ofs + length > flen:
            t.tag("bsp.lump.outside")
            t.damaged(f"lump {LUMP_NAMES[i]} outside the file")
            continue
        if ofs & 3:
            t.tag("bsp.lump.unaligned")
        if length % LUMP_SIZE[i]:
            t.tag(f"bsp.lump.partial_item={LUMP_NAMES[i]}")
        lbytes[i] = length
        lp[i] = t.data[ofs : ofs + length]
        ln[i] = length // LUMP_SIZE[i]
        spans.append((ofs, length, i))
    spans.sort()
    inorder = True
    end = 0
    for k, (ofs, length, index) in enumerate(spans):
        if k and index < spans[k - 1][2]:
            inorder = False
        if k and ofs < spans[k - 1][0] + spans[k - 1][1]:
            t.tag("bsp.lump.overlap")
        end = max(end, ofs + length)
    t.tag(f"bsp.lump.order={'standard' if inorder else 'other'}")
    if spans and end < flen:
        t.tag("bsp.file.trailing")
    return lp, ln, lbytes


def map_sky(t: Tagger, tok: str) -> None:
    if not tok:
        t.tag("bsp.sky=none")
        return
    t.tag("bsp.sky=name")
    if "/" in tok or "\\" in tok:
        t.tag("bsp.sky=path")
    if "." in tok:
        t.tag("bsp.sky=ext")
    if has_upper(tok):
        t.tag("bsp.sky=upper")
    if " " in tok:
        t.tag("bsp.sky=space")


def map_entities(t: Tagger, p: bytes | None, n: int) -> None:
    """the entity string, read by a tokeniser of its own (quoted strings, braces, // comments): not the engine's parser"""
    if p is None:
        t.tag("bsp.ent.count=0")
        t.tag("bsp.sky=none")
        return
    t.bucket("bsp.ent.size", n, D["MAX_MAP_ENTSTRING"])
    if p[n - 1] != 0:
        t.tag("bsp.ent.no_nul")
    if b"\r" in p:
        t.tag("bsp.ent.crlf")
    if any(c > 127 for c in p):
        t.tag("bsp.ent.nonascii")
    depth = ents = bad = 0
    inworld = False
    first = True
    haskey = False
    sky = False
    key = ""
    i = 0
    space = b" \t\n\v\f\r"
    while i < n and not bad and p[i]:
        c = p[i]
        if c in space:
            i += 1
        elif c == 0x2F and i + 1 < n and p[i + 1] == 0x2F:  # a // comment
            while i < n and p[i] != 10 and p[i]:
                i += 1
        elif c == 0x7B:  # {
            bad |= depth != 0
            depth += 1
            ents += 1
            inworld = first
            first = False
            haskey = False
            i += 1
        elif c == 0x7D:  # }
            bad |= depth == 0
            depth -= 1
            haskey = False
            inworld = False
            i += 1
        elif c == 0x22:  # a quoted token
            i += 1
            start = i
            closed = False
            while i < n and p[i]:
                if p[i] == 0x22:
                    closed = True
                    break
                i += 1
            tok_bytes = p[start:i]
            if closed:
                i += 1
            tok = tok_bytes[:159].decode("latin-1")
            if not closed:
                t.tag("bsp.ent.parse=open_quote")
                bad = 2
                break
            if len(tok_bytes) >= 128:
                t.tag("bsp.ent.token_long")
            if not depth:
                bad = 1
            elif not haskey:
                key = tok
                haskey = True
            else:
                haskey = False
                if inworld:
                    t.tag(f"bsp.ent.worldkey={closed_name(key)}")
                    if key == "sky":
                        sky = True
                        map_sky(t, tok)
                    elif key == "skyrotate":
                        t.tag("bsp.sky.rotate")
                    elif key == "skyaxis":
                        t.tag("bsp.sky.axis")
                if key == "classname":
                    t.tag(f"bsp.ent.class={closed_name(tok)}")
        else:
            bad = 1
    if bad == 1 or (not bad and depth):
        t.tag("bsp.ent.parse=unbalanced")
    elif not bad:
        t.tag("bsp.ent.parse=ok")
    t.bucket("bsp.ent.count", ents, D["MAX_MAP_ENTITIES"])
    if not sky:
        t.tag("bsp.sky=none")


def map_faces(t: Tagger, faces: bytes, nface: int, nlight: int) -> None:
    maxstyles = maxedges = 0
    offs: list[int] = []
    for i in range(nface):
        _plane, side, _first, numedges, _texinfo = struct.unpack_from("<HhihH", faces, 20 * i)[:5]
        styles = faces[20 * i + 12 : 20 * i + 16]
        (lightofs,) = struct.unpack_from("<i", faces, 20 * i + 16)
        numedges = struct.unpack_from("<h", faces, 20 * i + 8)[0]
        ns = 0
        for s in styles:
            if s == 255:
                break
            ns += 1
            t.tag(f"bsp.face.style={'normal' if s == 0 else 'anim' if s < 32 else 'switch' if s < 63 else 'high'}")
        maxstyles = max(maxstyles, ns)
        st0 = styles[0]
        if st0 not in (255, 0):
            t.tag("bsp.face.style0_not_first")
        if lightofs == -1:
            t.tag("bsp.face.lightofs=none")
        elif st0 != 255:
            if nlight == 0 and lightofs >= 0:
                t.tag("bsp.face.lit_ofs_in_empty")
            elif lightofs < 0 or lightofs >= nlight:
                t.tag("bsp.face.lightofs_outside")
            else:
                offs.append(lightofs)
        if side:
            t.tag("bsp.face.side1")
        maxedges = max(maxedges, numedges)
    t.tag(f"bsp.face.styles={maxstyles}")
    t.tag(
        f"bsp.face.edges={'3' if maxedges <= 3 else '4' if maxedges == 4 else '5_16' if maxedges <= 16 else '17_64' if maxedges <= 64 else 'over64'}"
    )
    if len(offs) != len(set(offs)):
        t.tag("bsp.face.lightofs_shared")


def f32(v: float) -> float:
    """a value rounded to a C float, as the C census computes the extents"""
    try:
        return float(struct.unpack("<f", struct.pack("<f", v))[0])
    except OverflowError:
        return float("inf") if v > 0 else float("-inf")


def c_int(v: float) -> int:
    """a float converted to a C int on x86: out of range, infinite and not-a-number values give INT_MIN"""
    if v != v or not -2147483649.0 < v < 2147483648.0:  # noqa: PLR0124
        return -2147483648
    return int(v)


def wrap32(v: int) -> int:
    return (v + 2**31) % 2**32 - 2**31


def map_extents(
    t: Tagger, lp: list[bytes | None], ln: list[int], faces: bytes, nface: int, tex: bytes, ntex: int
) -> None:
    """the largest texture-unit extent of a face (the renderer's lightmap size rule)"""
    edges, se, verts = lp[L_EDGES], lp[L_SURFEDGES], lp[L_VERTEXES]
    if edges is None or se is None or verts is None:
        return
    skip = D["SURF_SKY"] | D["SURF_WARP"] | D["SURF_NODRAW"]
    extent = 0
    for i in range(nface):
        _plane, _side, firstedge, numedges, ti = struct.unpack_from("<HhihH", faces, 20 * i)[:5]
        numedges = struct.unpack_from("<h", faces, 20 * i + 8)[0]
        ti = struct.unpack_from("<h", faces, 20 * i + 10)[0]
        if ti < 0 or ti >= ntex or numedges < 3:
            continue
        flags = struct.unpack_from("<i", tex, 76 * ti + 32)[0]
        if flags & skip:
            continue
        if firstedge < 0 or firstedge + numedges > ln[L_SURFEDGES]:
            continue
        vecs = struct.unpack_from("<8f", tex, 76 * ti)
        mn = [1e9, 1e9]
        mx = [-1e9, -1e9]
        bad = False
        for j in range(numedges):
            s = struct.unpack_from("<i", se, 4 * (firstedge + j))[0]
            if s == 0 or abs(s) >= ln[L_EDGES]:
                bad = True
                break
            vi = struct.unpack_from("<HH", edges, 4 * abs(s))[1 if s < 0 else 0]
            if vi >= ln[L_VERTEXES]:
                bad = True
                break
            x, y, z = struct.unpack_from("<3f", verts, 12 * vi)
            for c in range(2):
                v = f32(f32(f32(x * vecs[4 * c]) + f32(y * vecs[4 * c + 1])) + f32(z * vecs[4 * c + 2]))
                v = f32(v + vecs[4 * c + 3])
                mn[c] = min(mn[c], v)
                mx[c] = max(mx[c], v)
        if bad:
            continue
        for j in range(2):
            ext = wrap32(wrap32(ceil16(mx[j]) - floor16(mn[j])) * 16)
            extent = max(extent, ext)
    t.tag(f"bsp.face.extent={'le256' if extent <= 256 else 'le2048' if extent <= 2048 else 'over2048'}")


def ceil16(v: float) -> int:
    return c_int(math.ceil(f32(v / 16))) if math.isfinite(v) else c_int(v)


def floor16(v: float) -> int:
    return c_int(math.floor(f32(v / 16))) if math.isfinite(v) else c_int(v)


def map_texinfo(t: Tagger, tex: bytes, ntex: int) -> None:
    nexts = [struct.unpack_from("<i", tex, 76 * i + 72)[0] for i in range(ntex)]
    for i in range(ntex):
        flags, value = struct.unpack_from("<ii", tex, 76 * i + 32)
        t.bits("bsp.texinfo.flag", flags & 0xFFFFFFFF, SURF_NAMES)
        if value:
            t.tag(f"bsp.texinfo.value={'light' if flags & D['SURF_LIGHT'] else 'other'}")
        raw = tex[76 * i + 40 : 76 * i + 72]
        nm = c_string(raw)
        if len(nm) == 32 and b"\0" not in raw:
            t.tag("bsp.tex.full32")
        if not nm:
            t.tag("bsp.tex.empty")
        else:
            if has_upper(nm):
                t.tag("bsp.tex.upper")
            if "\\" in nm:
                t.tag("bsp.tex.backslash")
            if " " in nm:
                t.tag("bsp.tex.space")
            slashes = nm.count("/")
            t.tag(f"bsp.tex.depth={'1' if slashes <= 1 else '2' if slashes == 2 else '3plus'}")
        if nexts[i] != -1:
            cur, steps, closed = i, 0, False
            t.tag("bsp.texinfo.chain")
            while steps < 10000:
                nx = nexts[cur]
                if nx < 0 or nx >= ntex:
                    break
                steps += 1
                cur = nx
                if cur == i:
                    closed = True
                    break
            t.tag(f"bsp.texinfo.chain_loop={'closed' if closed else 'open'}")
            t.tag(f"bsp.texinfo.chain_len={'2' if steps <= 2 else '3_8' if steps <= 8 else 'over8'}")


def map_visibility(t: Tagger, lp: list[bytes | None], ln: list[int], lbytes: list[int]) -> None:
    leafs, brushes, vis = lp[L_LEAFS], lp[L_BRUSHES], lp[L_VISIBILITY]
    n = lbytes[L_VISIBILITY]
    if brushes is not None:
        for i in range(ln[L_BRUSHES]):
            contents = struct.unpack_from("<i", brushes, 12 * i + 8)[0]
            t.bits("bsp.contents", contents & 0xFFFFFFFF, CONT_NAMES)
            if not contents:
                t.tag("bsp.brush.contents0")
    if leafs is not None:
        for i in range(ln[L_LEAFS]):
            t.bits("bsp.contents", struct.unpack_from("<i", leafs, 28 * i)[0] & 0xFFFFFFFF, CONT_NAMES)
    vis_clusters = -1
    if vis is not None and n >= 4:
        t.tag("bsp.vis=present")
        vis_clusters = struct.unpack_from("<i", vis, 0)[0]
        if vis_clusters < 0 or vis_clusters > D["MAX_MAP_LEAFS"] or 4 + 8 * vis_clusters > n:
            t.tag("bsp.vis.ofs_outside")
        else:
            for i in range(vis_clusters):
                if struct.unpack_from("<i", vis, 4 + 8 * i)[0] >= n or struct.unpack_from("<i", vis, 8 + 8 * i)[0] >= n:
                    t.tag("bsp.vis.ofs_outside")
                    break
        t.bucket("bsp.vis.clusters", max(vis_clusters, 0), D["MAX_MAP_LEAFS"])
    else:
        t.tag("bsp.vis=empty")
        t.tag("bsp.vis.clusters=0")
        if vis is not None:
            t.damaged("visibility lump shorter than its header")
    if leafs is not None:
        for i in range(ln[L_LEAFS]):
            cluster = struct.unpack_from("<h", leafs, 28 * i + 4)[0]
            if cluster == -1:
                t.tag("bsp.leaf.cluster_none")
            elif cluster >= max(vis_clusters, 0):
                t.tag("bsp.leaf.cluster_over")


def map_tags(t: Tagger) -> None:
    data = t.data
    if len(data) < HEADER_SIZE:
        t.damaged("short header")
        return
    t.tag(f"bsp.ident={'ibsp' if t.i32(0) == D['IDBSPHEADER'] else 'other'}")
    t.tag(f"bsp.version={'38' if t.i32(4) == D['BSPVERSION'] else 'other'}")
    t.tag(f"bsp.lumps={HEADER_LUMPS}")
    lumps = [struct.unpack_from("<ii", data, 8 + 8 * i) for i in range(HEADER_LUMPS)]
    lp, ln, lbytes = map_layout(t, lumps)
    nface, ntex, nlight = ln[L_FACES], ln[L_TEXINFO], lbytes[L_LIGHTING]
    faces, tex = lp[L_FACES], lp[L_TEXINFO]
    for fam, lump, macro in (
        ("faces", L_FACES, "MAX_MAP_FACES"), ("models", L_MODELS, "MAX_MAP_MODELS"), ("brushes", L_BRUSHES, "MAX_MAP_BRUSHES"),
        ("brushsides", L_BRUSHSIDES, "MAX_MAP_BRUSHSIDES"), ("leafs", L_LEAFS, "MAX_MAP_LEAFS"), ("nodes", L_NODES, "MAX_MAP_NODES"),
        ("planes", L_PLANES, "MAX_MAP_PLANES"), ("vertexes", L_VERTEXES, "MAX_MAP_VERTS"), ("edges", L_EDGES, "MAX_MAP_EDGES"),
        ("surfedges", L_SURFEDGES, "MAX_MAP_SURFEDGES"), ("leaffaces", L_LEAFFACES, "MAX_MAP_LEAFFACES"),
        ("leafbrushes", L_LEAFBRUSHES, "MAX_MAP_LEAFBRUSHES"), ("texinfo", L_TEXINFO, "MAX_MAP_TEXINFO"),
    ):  # fmt: skip
        t.bucket(f"bsp.{fam}.count", ln[lump], D[macro])
        if fam == "faces":
            lim = D["MAX_MAP_FACES"]
            t.tag(
                f"bsp.faces.abs={'lt1k' if nface < 1000 else '1k_10k' if nface < 10000 else '10k_near' if nface * 4 <= lim * 3 else 'near'}"
            )
    i = ln[L_MODELS]
    t.tag(f"bsp.models={'1' if i <= 1 else '2_64' if i <= 64 else '65_200' if i <= 200 else 'over200'}")
    t.tag(f"bsp.lighting={'present' if nlight else 'empty'}")
    if nlight:
        t.tag(
            "bsp.lighting.size="
            + (
                "over"
                if nlight > 4 * LIGHT_BYTES
                else "over_q2"
                if nlight > LIGHT_BYTES
                else "near"
                if nlight * 4 > LIGHT_BYTES * 3
                else "mid"
                if nlight * 10 >= LIGHT_BYTES
                else "low"
            )
        )
        if nlight % 3:
            t.tag("bsp.lighting.not_rgb")
    if faces is not None:
        map_faces(t, faces, nface, nlight)
    if (
        faces is not None
        and tex is not None
        and lp[L_EDGES] is not None
        and lp[L_SURFEDGES] is not None
        and lp[L_VERTEXES] is not None
    ):
        map_extents(t, lp, ln, faces, nface, tex, ntex)
    if tex is not None:
        map_texinfo(t, tex, ntex)
    map_visibility(t, lp, ln, lbytes)
    na, np_ = ln[L_AREAS], ln[L_AREAPORTALS]
    t.tag(f"bsp.areas={'0' if na == 0 else '1' if na == 1 else '2_8' if na <= 8 else 'over8'}")
    t.bucket("bsp.areas.count", na, D["MAX_MAP_AREAS"])
    t.tag(f"bsp.areaportals={'some' if np_ else '0'}")
    t.bucket("bsp.areaportals.count", np_, D["MAX_MAP_AREAPORTALS"])
    ap = lp[L_AREAPORTALS]
    if ap is not None:
        for k in range(np_):
            other = struct.unpack_from("<i", ap, 8 * k + 4)[0]
            if other < 0 or other >= na:
                t.tag("bsp.areaportal.bad_area")
    map_entities(t, lp[L_ENTITIES], lbytes[L_ENTITIES])


# ---- models ----


def name_forms(t: Tagger, family: str, raw: bytes) -> None:
    """the form of a skin or frame image name: one tag per form seen"""
    cap = len(raw)
    n = raw.find(b"\0")
    n = cap if n < 0 else n
    if n == 0:
        t.tag(f"{family}=empty")
        return
    if n == cap:
        t.tag(f"{family}=full{cap}")
    nm = raw[: min(n, 71)].decode("latin-1")
    if nm[0] in "/\\":
        t.tag(f"{family}=leading_slash")
    if "\\" in nm:
        t.tag(f"{family}=backslash")
    if " " in nm:
        t.tag(f"{family}=space")
    if has_upper(nm):
        t.tag(f"{family}=upper")
    low = nm.lower()
    t.tag(
        f"{family}={'models' if low.startswith('models/') else 'players' if low.startswith('players/') else 'other_dir'}"
    )
    slash, dot = nm.rfind("/"), nm.rfind(".")
    if dot < 0 or (slash >= 0 and dot < slash):
        t.tag(f"{family}=no_ext")
    elif low[dot:] == ".pcx":
        t.tag(f"{family}=pcx")
    elif low[dot:] == ".tga":
        t.tag(f"{family}=tga")


def alias_tags(t: Tagger, pfx: str, mdx: bool) -> None:
    data = t.data
    flen = len(data)
    hdr = DMDX_SIZE if mdx else DMDL_SIZE
    if flen < hdr:
        t.damaged("short header")
        return
    i32 = t.i32
    ver, skw, skh, fsz, nskin, nxyz = (i32(4 + 4 * k) for k in range(6))
    nst = osd = ose = ovi = obb = odist = ost = 0
    nsub = nsd = nse = 0
    if mdx:
        ntri, nglc, nfr, nsd, nse, nsub = (i32(28 + 4 * k) for k in range(6))
        oskin, otri, ofr, oglc, ovi, osd, ose, obb, odist, oend = (i32(52 + 4 * k) for k in range(10))
    else:
        nst, ntri, nglc, nfr = (i32(28 + 4 * k) for k in range(4))
        oskin, ost, otri, ofr, oglc, oend = (i32(44 + 4 * k) for k in range(6))
    want = D["MDX_VERSION"] if mdx else D["ALIAS_VERSION"]
    t.tag(f"{pfx}.version={('4' if mdx else '8') if ver == want else 'other'}")
    maxskins = D["MAX_MD2SKINS"]
    t.tag(
        f"{pfx}.skins={'0' if nskin <= 0 else '1' if nskin == 1 else '2_8' if nskin <= 8 else '9_32' if nskin <= 32 else '33_64' if nskin <= maxskins else 'over'}"
    )
    t.tag(
        f"{pfx}.frames={'1' if nfr <= 1 else '2_64' if nfr <= 64 else '65_256' if nfr <= 256 else '257_512' if nfr <= D['MAX_FRAMES'] else 'over'}"
    )
    t.bucket(f"{pfx}.verts", max(nxyz, 0), D["MAX_VERTS"])
    t.bucket(f"{pfx}.tris", max(ntri, 0), D["MAX_TRIANGLES"])
    t.tag(f"{pfx}.glcmds={'present' if nglc > 0 else 'empty'}")
    t.tag(
        f"{pfx}.skinsize={'zero' if skw <= 0 or skh <= 0 else 'large' if skw > 1024 or skh > 1024 else 'pot' if is_pow2(skw) and is_pow2(skh) else 'npot'}"
    )
    if fsz != 40 + 4 * nxyz:
        t.tag(f"{pfx}.framesize=mismatch")
    if (oskin | ost | otri | ofr | oglc | oend) & 3:
        t.tag(f"{pfx}.ofs.unaligned")
    t.tag(f"{pfx}.end={'exact' if oend == flen else 'trailing' if oend < flen else 'short'}")
    skin_name = D["MAX_SKINNAME"]
    if 0 < nskin <= maxskins and t.at(oskin, nskin * skin_name, "skins"):
        for k in range(nskin):
            name_forms(t, f"{pfx}.skin.form", data[oskin + k * skin_name : oskin + (k + 1) * skin_name])
    if nglc > 0 and t.at(oglc, nglc * 4, "glcmds"):
        p = 0
        bad = False
        while p < nglc and not bad:
            c = i32(oglc + 4 * p)
            if c == 0:
                break
            if c < 0:
                t.tag(f"{pfx}.glcmds.fan")
                c = -c
            p += 1 + 3 * c
            if c > 100000:
                bad = True
    if 0 < ntri <= 100000 and t.at(otri, ntri * 12, "triangles"):
        for k in range(ntri):
            for j in range(3):
                if t.u16(otri + 12 * k + 2 * j) >= max(nxyz, 0):
                    t.tag(f"{pfx}.tri.index_outside")
                if not mdx and t.u16(otri + 12 * k + 6 + 2 * j) >= max(nst, 0):
                    t.tag(f"{pfx}.tri.index_outside")
    if not mdx and 0 < nst <= 100000 and t.at(ost, nst * 4, "st"):
        for k in range(nst):
            s, tt = t.i16(ost + 4 * k), t.i16(ost + 4 * k + 2)
            if s < 0 or s > skw or tt < 0 or tt > skh:
                t.tag("md2.st.outside")
                break
    if not mdx:
        return
    t.tag(f"mdx.subobjects={'1' if nsub <= 1 else '2_8' if nsub <= 8 else 'over8'}")
    t.tag(f"mdx.sfxdefines={'0' if nsd <= 0 else '1_4' if nsd <= 4 else 'over4'}")
    t.tag(f"mdx.sfxentries={'0' if nse <= 0 else '1_8' if nse <= 8 else 'over8'}")
    t.tag(f"mdx.bbox={'present' if nsub > 0 and obb > 0 else 'absent'}")
    if odist > 0:
        t.tag("mdx.dist=present")
    if nsd * SFXDEF_SIZE > oend or nse * SFXENTRY_SIZE > oend or nsub * nfr * BBOX_SIZE > oend:
        t.tag("mdx.table_outside")
    if 0 < nxyz <= D["MAX_VERTS"] and ovi > 0 and t.at(ovi, nxyz * 4, "vertexinfo"):
        for k in range(nxyz):
            if t.u32(ovi + 4 * k) >= (nsub if nsub > 0 else 1):
                t.tag("mdx.vertexinfo.outside")
                break
    if 0 < nsd <= 4096 and t.at(osd, nsd * SFXDEF_SIZE, "sfxdefines"):
        for k in range(nsd):
            base = osd + k * SFXDEF_SIZE
            t.tag(f"mdx.sfx.type={'muzzle' if 99 <= i32(base) <= 109 else 'other'}")
            t.bits("mdx.sfx.flag", t.u32(base + 4), SFX_NAMES)
    if 0 < nse <= 4096 and t.at(ose, nse * SFXENTRY_SIZE, "sfxentries"):
        for k in range(nse):
            base = ose + k * SFXENTRY_SIZE
            vtx, define, kind = i32(base), i32(base + 4), i32(base + 8)
            t.tag(f"mdx.sfx.kind={'vertex' if kind == 0 else 'triangle' if kind == 1 else 'other'}")
            if define < 0 or define >= nsd:
                t.tag("mdx.sfx.define_outside")
            if vtx < 0 or vtx >= (ntri if kind == 1 else nxyz):
                t.tag("mdx.sfx.target_outside")
            for f in range(max(nfr, 0), 1024):
                if data[base + 12 + (f >> 3)] & (0x80 >> (f & 7)):
                    t.tag("mdx.sfx.mask_beyond_frames")
                    break


def sprite_tags(t: Tagger) -> None:
    flen = len(t.data)
    if flen < 12:
        t.damaged("short header")
        return
    t.tag(f"sp2.version={'2' if t.i32(4) == D['SPRITE_VERSION'] else 'other'}")
    n = t.i32(8)
    t.tag(f"sp2.frames={'1' if n <= 1 else '2_8' if n <= 8 else 'over8'}")
    if n <= 0 or n > 4096 or not t.at(12, n * SPRFRAME_SIZE, "frames"):
        return
    for i in range(n):
        base = 12 + i * SPRFRAME_SIZE
        w, h, ox, oy = struct.unpack_from("<4i", t.data, base)
        name_forms(t, "sp2.name.form", t.data[base + 16 : base + 16 + D["MAX_SKINNAME"]])
        if not is_pow2(w) or not is_pow2(h):
            t.tag("sp2.size=npot")
        if w > 512 or h > 512:
            t.tag("sp2.size=large")
        if ox < 0 or oy < 0 or ox > w or oy > h:
            t.tag("sp2.origin_outside")


def md3_tags(t: Tagger) -> None:
    if len(t.data) < 108:
        t.damaged("short header")
        return
    t.tag(f"md3.version={'15' if t.i32(4) == 15 else 'other'}")
    nfr, ntag, nsurf = t.i32(76), t.i32(80), t.i32(84)
    t.tag(f"md3.surfaces={'1' if nsurf <= 1 else '2_8' if nsurf <= 8 else '9_32' if nsurf <= 32 else 'over32'}")
    t.tag(f"md3.frames={'1' if nfr <= 1 else '2_64' if nfr <= 64 else '65_512' if nfr <= 512 else 'over512'}")
    t.tag(f"md3.tags={'0' if ntag <= 0 else '1_16' if ntag <= 16 else 'over16'}")
    ofs = t.i32(100)
    nsh = 0
    for _ in range(min(max(nsurf, 0), 256)):
        if not t.at(ofs, 108, "surface"):
            return
        nsh += t.i32(ofs + 76)
        if t.i32(ofs + 76) > 0:
            so = t.i32(ofs + 92)
            if t.at(ofs + so, 64, "shader"):
                name_forms(t, "md3.shader.form", t.data[ofs : ofs + 64])
        size = t.i32(ofs + 104)
        if size < 108:
            t.damaged(f"surface size {size}")
            return
        ofs += size
    t.tag(f"md3.shaders={'0' if nsh <= 0 else '1_8' if nsh <= 8 else 'over8'}")


def gltf_tags(t: Tagger) -> None:
    """the JSON chunk of a .glb, by substring (the loader gives the verdict): extensions, skin, animation, morph targets, image URIs"""
    data = t.data
    if len(data) < 20 or data[:4] != b"glTF":
        if data[:1] == b"{":
            js = data
        else:
            t.damaged("not a glb")
            return
    else:
        clen = t.i32(12)
        if clen < 0 or 20 + clen > len(data):
            t.damaged("JSON chunk outside the file")
            return
        js = data[20 : 20 + clen]
    js = js.split(b"\0", 1)[0]  # a C string
    text = js.decode("latin-1")
    p = text.find('"extensionsUsed"')
    if p >= 0:
        q = text.find("[", p)
        if q >= 0:
            q += 1
            while q < len(text) and text[q] != "]":
                if text[q] == '"':
                    q += 1
                    name = ""
                    while q < len(text) and text[q] != '"' and len(name) < 40:
                        name += text[q]
                        q += 1
                    while q < len(text) and text[q] != '"':
                        q += 1
                    q += 1
                    t.tag(f"gltf.ext={name}")
                else:
                    q += 1
    for needle, tag in (
        ('"skins"', "gltf.skin"),
        ('"animations"', "gltf.anim"),
        ('"targets"', "gltf.morph"),
        ('"uri":"data:', "gltf.uri=data"),
    ):
        if needle in text:
            t.tag(tag)
    q = 0
    while (q := text.find('"uri"', q)) >= 0:
        if not text.startswith(':"data:', q + 5):
            t.tag("gltf.uri=external")
            break
        q += 5


# ---- images, sounds and sidecars ----

KNOWN_TOPS = ("textures", "pics", "env", "models", "players", "sprites", "hires", "sound", "music")


def image_common(t: Tagger, w: int, h: int) -> None:
    """size, shape and folder, common to every image kind"""
    if w <= 0 or h <= 0:
        t.tag("img.dim0")
        return
    big = max(w, h)
    t.tag(
        f"img.size={'tiny' if big <= 8 else 'small' if big <= 64 else 'mid' if big <= 256 else 'large' if big <= 1024 else 'huge' if big <= 4096 else 'over4096'}"
    )
    if not is_pow2(w) or not is_pow2(h):
        t.tag("img.npot")
    if w != h:
        t.tag("img.nonsquare")
    top = t.rel[: t.rel.index("/")][:23] if "/" in t.rel else ""
    found = [k for k in KNOWN_TOPS if top.lower() == k]
    for k in found:
        t.tag(f"img.top={k}")
    if not found:
        t.tag("img.top=other")
    if has_upper(t.rel):
        t.tag("img.name.upper")


def tga_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 18:
        t.tag("tga.short")
        t.damaged("short header")
        return
    idlen, cmaptype, typ = d[0], d[1], d[2]
    cmapn, cmapbits = d[5] | d[6] << 8, d[7]
    w, h, bits, desc = d[12] | d[13] << 8, d[14] | d[15] << 8, d[16], d[17]
    alpha = desc & 15
    t.tag(f"tga.type={typ if typ in (1, 2, 3, 9, 10, 11) else 'other'}")
    t.tag(f"tga.bits={bits if bits in (8, 15, 16, 24, 32) else 'other'}")
    if cmaptype:
        t.tag("tga.cmap")
    if idlen:
        t.tag("tga.idlen")
    t.tag(f"tga.origin={'top' if desc & 0x20 else 'bottom'}")
    if desc & 0x10:
        t.tag("tga.right_to_left")
    t.tag(f"tga.alpha_bits={alpha if alpha in (0, 1, 8) else 'other'}")
    image_common(t, w, h)
    pos = 18 + idlen + (cmapn * ((cmapbits + 7) // 8) if cmaptype else 0)
    pixels = (bits + 7) // 8
    total = w * h
    if pos > flen:
        t.tag("tga.short")
        return
    if typ in (9, 10, 11):
        done = col = 0
        while done < total and pos < flen:
            c = d[pos]
            pos += 1
            n = (c & 127) + 1
            size = pixels if c & 128 else n * pixels
            if w > 0 and col + n > w:
                t.tag("tga.rle.crosses_rows")
            if pos + size > flen:
                t.tag("tga.rle.past_end")
                pos = flen
                break
            pos += size
            done += n
            col = (col + n) % w if w > 0 else 0
        if done < total and pos >= flen and not (done == 0 and total == 0):
            t.tag("tga.rle.past_end")
        if done > total:
            t.tag("tga.rle.crosses_rows")
    elif typ in (1, 2, 3):
        if pos + total * pixels > flen:
            t.tag("tga.short")
            pos = flen
        else:
            pos += total * pixels
    if flen >= 26 and d[flen - 18 : flen - 1] == b"TRUEVISION-XFILE.":
        t.tag("tga.footer")
        if pos < flen - 26:
            t.tag("tga.trailing")
    elif pos < flen:
        t.tag("tga.trailing")


def pcx_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 128:
        t.damaged("short header")
        return
    ver, enc, bpp = d[1], d[2], d[3]
    w = (d[8] | d[9] << 8) - (d[4] | d[5] << 8) + 1
    h = (d[10] | d[11] << 8) - (d[6] | d[7] << 8) + 1
    planes, bpl = d[65], d[66] | d[67] << 8
    t.tag(f"pcx.version={ver if ver in (0, 2, 3, 5) else 'other'}")
    t.tag(f"pcx.encoding={'1' if enc == 1 else 'other'}")
    t.tag(f"pcx.bpp={'8' if bpp == 8 else 'other'}")
    t.tag(f"pcx.planes={planes if planes in (1, 3) else 'other'}")
    palette = flen >= 769 and d[flen - 769] == 12
    t.tag(f"pcx.palette={'present' if palette else 'missing'}")
    exact = (w * bpp + 7) // 8
    t.tag(f"pcx.bpl={'exact' if bpl == exact else 'odd' if bpl & 1 else 'padded'}")
    image_common(t, w, h)
    if enc != 1 or w < 1 or h < 1 or h > 16384 or bpl < 1:
        return
    rowbytes = bpl * (planes if planes > 0 else 1)
    pos = 128
    col = y = 0
    while y < h:
        if pos >= flen:
            t.tag("pcx.rle.past_end")
            return
        c = d[pos]
        pos += 1
        n = 1
        if c & 0xC0 == 0xC0:
            n = c & 0x3F
            if pos >= flen:
                t.tag("pcx.rle.past_end")
                return
            pos += 1
        if col + n > rowbytes:
            t.tag("pcx.rle.crosses_rows")
        col += n
        while col >= rowbytes and y < h:
            col -= rowbytes
            y += 1
    if pos < flen - (769 if palette else 0):
        t.tag("pcx.trailing")


def wal_tags(t: Tagger) -> None:
    d = t.data
    if len(d) < MIPTEX_SIZE:
        t.damaged("short header")
        return
    w, h = t.i32(32), t.i32(36)
    image_common(t, w, h)
    outside = any(t.u32(40 + 4 * i) + ((w * h) >> (2 * i)) > len(d) for i in range(D["MIPLEVELS"]))
    t.tag(f"wal.mips={'outside' if outside else 'ok'}")
    if d[56]:
        t.tag("wal.animname")
    t.bits("wal.flag", t.u32(88), SURF_NAMES)
    t.bits("wal.contents", t.u32(92), CONT_NAMES)
    if t.i32(96):
        t.tag("wal.value")


def png_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 33 or d[:8] != b"\x89PNG\r\n\x1a\n":
        t.damaged("not a PNG")
        return
    colors = {0: "gray", 2: "rgb", 3: "pal", 4: "graya", 6: "rgba"}
    pos = 8
    w = h = 0
    while pos + 8 <= flen:
        n = struct.unpack_from(">I", d, pos)[0]
        kind = d[pos + 4 : pos + 8]
        c = pos + 8
        if kind == b"IHDR" and pos + 8 + 13 <= flen:
            w, h = struct.unpack_from(">ii", d, c)
            t.tag(f"png.color={colors.get(d[c + 9], 'other')}")
            t.tag(f"png.depth={d[c + 8]}")
            if d[c + 12]:
                t.tag("png.interlace")
        elif kind == b"tRNS":
            t.tag("png.trns")
        elif kind == b"gAMA":
            t.tag("png.gamma")
        elif kind == b"IEND":
            break
        pos += 12 + n
    image_common(t, w, h)


def jpg_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 4 or d[0] != 0xFF or d[1] != 0xD8:
        t.damaged("not a JPEG")
        return
    pos = 2
    w = h = 0
    while pos + 4 <= flen:
        if d[pos] != 0xFF:
            pos += 1
            continue
        m = d[pos + 1]
        if m in (0xFF, 0) or 0xD0 <= m <= 0xD8 or m == 0x01:
            pos += 1 if m == 0xFF else 2
            continue
        if m in (0xDA, 0xD9):
            break
        n = d[pos + 2] << 8 | d[pos + 3]
        if m in (0xC0, 0xC1, 0xC2) and pos + 10 <= flen:
            h = d[pos + 5] << 8 | d[pos + 6]
            w = d[pos + 7] << 8 | d[pos + 8]
            t.tag(f"jpg.comps={d[pos + 9] if d[pos + 9] in (1, 3, 4) else 'other'}")
            if m == 0xC2:
                t.tag("jpg.progressive")
        elif m == 0xDD:
            t.tag("jpg.restart")
        elif m == 0xE1 and pos + 10 <= flen and d[pos + 4 : pos + 8] == b"Exif":
            t.tag("jpg.exif")
        pos += 2 + n
    image_common(t, w, h)


def length_tag(t: Tagger, family: str, sec: float) -> None:
    t.tag(f"{family}.length={'lt0.1s' if sec < 0.1 else 'lt2s' if sec < 2 else 'lt30s' if sec < 30 else 'long'}")


def wav_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 12 or d[:4] != b"RIFF" or d[8:12] != b"WAVE":
        t.damaged("not a WAV")
        return
    t.tag(f"wav.riff_size={'exact' if t.i32(4) == flen - 8 else 'other'}")
    pos = 12
    rate = ch = bits = 0
    fmt = -1
    datalen = -1
    while pos + 8 <= flen:
        n = t.i32(pos + 4)
        tag = d[pos : pos + 4]
        if tag == b"fmt " and pos + 24 <= flen:
            fmt, ch, rate, bits = t.i16(pos + 8), t.i16(pos + 10), t.i32(pos + 12), t.i16(pos + 22)
        elif tag == b"data":
            datalen = n
            if n & 1:
                t.tag("wav.data.odd")
            if pos + 8 + n > flen:
                t.tag("wav.data.past_end")
        elif tag == b"cue ":
            t.tag("wav.cue")
        elif tag == b"LIST":
            t.tag("wav.list_mark")
            t.tag("wav.chunk.other")
        else:
            t.tag("wav.chunk.other")
        if n < 0:
            break
        pos += 8 + n + (n & 1)
    t.tag(f"wav.format={'pcm' if fmt == 1 else 'other'}")
    t.tag(f"wav.ch={ch if ch in (1, 2) else 'other'}")
    t.tag(f"wav.bits={bits if bits in (8, 16) else 'other'}")
    t.tag(f"wav.rate={rate if rate in (11025, 22050, 44100, 48000) else 'other'}")
    if rate > 0 and ch > 0 and bits > 0 and datalen >= 0:
        length_tag(t, "wav", datalen / (rate * ch * ((bits // 8) or 1)))


def ogg_tags(t: Tagger) -> None:
    d = t.data
    flen = len(d)
    if flen < 64 or d[:4] != b"OggS":
        t.damaged("not an Ogg file")
        return
    ch = rate = 0
    i = 27
    while i + 30 < flen and i < 400:
        if d[i : i + 7] == b"\x01vorbis":
            ch = d[i + 11]
            rate = t.u32(i + 12)
            break
        i += 1
    if not rate:
        t.tag("ogg.decode=fail")
        return
    t.tag(f"ogg.ch={ch if ch in (1, 2) else 'other'}")
    t.tag(f"ogg.rate={rate if rate in (22050, 44100, 48000) else 'other'}")
    i = flen - 14
    while i > 0 and i > flen - 70000:
        if d[i : i + 4] == b"OggS":
            g = t.u32(i + 6) | t.u32(i + 10) << 32
            if g > 0:
                length_tag(t, "ogg", g / rate)
            break
        i -= 1


def sidecar_tags(t: Tagger, family: str) -> None:
    """a line tokeniser (`key = value`, `#` and `//` comments): one tag per first word"""
    d = t.data
    p, end = 0, len(d)
    while p < end:
        while p < end and d[p] in b" \t\r\n":
            p += 1
        if p >= end:
            break
        if d[p] == 0x23 or (d[p] == 0x2F and p + 1 < end and d[p + 1] == 0x2F):  # # or //
            while p < end and d[p] != 10:
                p += 1
            continue
        key = bytearray()
        while p < end and d[p] not in b" \t=\r\n" and len(key) < 47:
            key.append(d[p])
            p += 1
        name = bytes(key).decode("latin-1").lower() if all(c < 128 for c in key) else bytes(key).decode("latin-1")
        t.tag(f"{family}.key={closed_name(name)}")
        while p < end and d[p] != 10:
            p += 1


# ---- paks and configuration text ----

PACK_HEADER = 12
PACK_ENTRY = 64  # sizeof (dpackfile_t): a name of 56 bytes, a position and a length
PACK_NAME = 56
PACK_BUCKETS = ((0, "0"), (10, "1_10"), (100, "11_100"), (1000, "101_1000"))
LONG_LINE = 1024  # a configuration line this long (or longer) is long
LONG_TOKEN = 128  # a quoted word this long (or longer)


def pack_name_tags(t: Tagger, raw: bytes) -> None:
    """what the name field of a directory entry looks like (the field is PACK_NAME bytes)"""
    s = c_string(raw)
    if any(c.isupper() for c in s):
        t.tag("pak.name.upper")
    if "\\" in s:
        t.tag("pak.name.backslash")
    if ".." in s.replace("\\", "/").split("/"):
        t.tag("pak.name.dotdot")
    if s.startswith(("/", "\\")) or re.match(r"[A-Za-z]:", s):
        t.tag("pak.name.absolute")
    if b"\0" not in raw:
        t.tag("pak.name.full56")
    if any(ord(c) < 32 for c in s) or ":" in s:
        t.tag("pak.name.control")


def pack_entry_kind(raw: bytes) -> str:
    """the extension and the first folder of an entry's name, each as a closed name"""
    s = c_string(raw).replace("\\", "/").lower()
    last = s.rsplit("/", 1)[-1]
    ext = s.rsplit(".", 1)[-1] if "." in last else "none"
    top = s.split("/")[0] if "/" in s else "root"
    return closed_name(ext) + "@" + closed_name(re.sub(r"[^a-z0-9_]", "_", top))


def pak_tags(t: Tagger) -> None:
    d = t.data
    if len(d) < PACK_HEADER or d[:4] != b"PACK":
        t.damaged("not a pak")
        return
    ofs, length = struct.unpack_from("<ii", d, 4)
    if ofs < 0 or length < 0 or ofs + length > len(d):
        t.damaged("directory outside the file")
        t.tag("pak.entry_outside")
        return
    if length % PACK_ENTRY:
        t.tag("pak.dir_unaligned")
    n = length // PACK_ENTRY
    t.tag("pak.entries=" + next((name for limit, name in PACK_BUCKETS if n <= limit), "over1000"))
    seen: set[bytes] = set()
    for i in range(n):
        at = ofs + i * PACK_ENTRY
        raw = d[at : at + PACK_NAME]
        pos, size = struct.unpack_from("<ii", d, at + PACK_NAME)
        if pos < 0 or size < 0 or pos + size > len(d):
            t.tag("pak.entry_outside")
        key = raw.split(b"\0")[0].lower()
        if key in seen:
            t.tag("pak.dup")
        seen.add(key)
        pack_name_tags(t, raw)
        t.tag("pak.entry.kind=" + pack_entry_kind(raw))


def cfg_tags(t: Tagger, *, commands: bool) -> None:
    """a text of console commands (a .cfg; a .lst has no commands): its line ends, bytes, long lines and words, and the
    first word of each line that is not a comment"""
    d = t.data
    if b"\r" in d:
        t.tag("cfg.crlf")
    if any(b > 127 for b in d):
        t.tag("cfg.nonascii")
    for raw in d.split(b"\n"):
        if len(raw) >= LONG_LINE:
            t.tag("cfg.line_long")
        line = raw.decode("latin-1").strip()
        if line.count('"') % 2:
            t.tag("cfg.open_quote")
        if any(len(word) >= LONG_TOKEN for word in re.findall(r'"([^"]*)"', line)):
            t.tag("cfg.token_long")
        if line and not line.startswith("//") and commands:
            t.tag("cfg.cmd=" + closed_name(line.split()[0].lower()))


# ---- the entry point ----

KINDS = {
    ".bsp": "bsp", ".md2": "md2", ".mdx": "mdx", ".sp2": "sp2", ".md3": "md3", ".glb": "glb", ".gltf": "glb", ".tga": "tga",
    ".pcx": "pcx", ".wal": "wal", ".png": "png", ".jpg": "jpg", ".jpeg": "jpg", ".wav": "wav", ".ogg": "ogg", ".props": "props",
    ".frames": "frames", ".eject": "eject", ".pak": "pak", ".cfg": "cfg", ".lst": "lst",
}  # fmt: skip


def kind_of(rel: str) -> str:
    low = rel.lower()
    for ext, kind in KINDS.items():
        if low.endswith(ext):
            return kind
    return "other"


TOPS = ("models", "textures", "sprites", "pics", "hires", "env", "players", "maps", "music", "sound")


def game_name_start(rel: str) -> int:
    """where the game-relative name starts in a path: at the first folder that is one of the game's, or -1"""
    low = rel.lower()
    return next(
        (
            i
            for i in range(len(low))
            if (i == 0 or low[i - 1] == "/") and any(low.startswith(top + "/", i) for top in TOPS)
        ),
        -1,
    )


def describe(rel: str, data: bytes) -> tuple[str, list[str], str]:
    """(kind, the sorted tags, err) of the file whose game name is rel"""
    kind = kind_of(rel)
    if kind in ("pak", "cfg", "lst"):  # described wherever they are, not only under a game folder
        t = Tagger(data, rel)
        if kind == "pak":
            pak_tags(t)
        else:
            cfg_tags(t, commands=kind == "cfg")
        return kind, sorted(t.tags), t.err
    if kind != "other":
        start = game_name_start(rel)
        if start < 0:  # kpvalidate does not describe it: the file is listed with its extension as its kind
            return rel.rsplit(".", 1)[-1].lower(), ["x.no_game_name"], ""
        rel = rel[start:]
    t = Tagger(data, rel)
    if kind == "bsp":
        map_tags(t)
    elif kind in ("md2", "mdx"):
        alias_tags(t, kind, kind == "mdx")
    elif kind == "sp2":
        sprite_tags(t)
    elif kind == "md3":
        md3_tags(t)
    elif kind == "glb":
        gltf_tags(t)
    elif kind in ("tga", "pcx", "wal", "png", "jpg", "wav", "ogg"):
        {
            "tga": tga_tags,
            "pcx": pcx_tags,
            "wal": wal_tags,
            "png": png_tags,
            "jpg": jpg_tags,
            "wav": wav_tags,
            "ogg": ogg_tags,
        }[kind](t)
    elif kind in ("props", "frames", "eject"):
        sidecar_tags(t, "sndset" if kind == "props" and rel.lower().startswith("sound/") else kind)
    else:
        ext = rel.rsplit(".", 1)[1] if "." in rel.rsplit("/", 1)[-1] else ""
        t.tag(f"other.ext={closed_name(ext.lower()) if ext else 'none'}")
    return kind, sorted(t.tags), t.err
