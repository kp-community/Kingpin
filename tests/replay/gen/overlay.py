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
"""overlay.py: map overlays (maps/NAME.overlay.glb) for the generated maps: glTF binaries whose pieces replace faces
of the map (extras.kingpin.hide_faces, the faces of gen/bsp.py's two rooms) or dress it, with the map's SHA-256 in
asset.extras.kingpin."""

import hashlib
import math
from collections.abc import Callable, Sequence

from gen import formats
from gen.formats import RGB, Glb, Json, Vec, from_game

# the faces of bsp.two_rooms() the overlays replace (world model faces, none of them sky, water or glass)
FACE_FLOOR_A = 12
FACE_NORTH_A = 16
FACE_WATER_B = 22  # the water's top face (a water piece may replace it)

# the corners of the faces the overlays replace, in game units
FLOOR_A: list[Vec] = [(0, 0, 0), (256, 0, 0), (256, 256, 0), (0, 256, 0)]
NORTH_A: list[Vec] = [(0, 256, 0), (256, 256, 0), (256, 256, 128), (0, 256, 128)]
WATER_B: list[Vec] = [(256, 0, 24), (512, 0, 24), (512, 256, 24), (256, 256, 24)]


def cross(a: Vec, b: Vec) -> Vec:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def sub(a: Vec, b: Vec) -> Vec:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def quad(
    g: Glb,
    name: str,
    corners: Sequence[Vec],
    normal: Vec,
    material: int,
    *,
    extras: Json | None = None,
    tile: float = 64.0,
    lightmap: bool = False,
) -> None:
    """a rectangle (four corners in game units, in order round the edge) facing `normal`, as two triangles, textured so
    that a texel is a unit (the texture repeats every `tile` units along the first two edges)"""
    c = list(corners)
    # counter-clockwise seen from the front: reverse the order when the corners wind the other way
    wind = cross(sub(c[1], c[0]), sub(c[2], c[0]))
    if sum(w * n for w, n in zip(wind, normal, strict=True)) < 0:
        c = [c[0], c[3], c[2], c[1]]
    e1, e2 = sub(c[1], c[0]), sub(c[3], c[0])
    l1 = sum(v * v for v in e1) ** 0.5
    l2 = sum(v * v for v in e2) ** 0.5
    uv = [(0.0, 0.0), (l1 / tile, 0.0), (l1 / tile, l2 / tile), (0.0, l2 / tile)]
    uv1 = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)] if lightmap else None  # the lightmap covers the rectangle
    g.mesh(
        [from_game(p) for p in c],
        [from_game(normal)] * 4,
        uv,
        [0, 1, 2, 0, 2, 3],
        material,
        name=name,
        extras=extras,
        uv1=uv1,
    )


def checker_png(a: RGB, b: RGB, *, cell: int = 8) -> bytes:
    return formats.png(64, 64, formats.checker(64, 64, a, b, cell=cell))


def pack(bsp_bytes: bytes, g: Glb, **asset: object) -> bytes:
    """the overlay file: g's pieces, the hash of the map it is made for and the asset keys given (fog, bloom)"""
    kp: Json = {"map_sha256": hashlib.sha256(bsp_bytes).hexdigest(), "units": "kingpin", **asset}
    return g.pack(asset_extras={"kingpin": kp})


def basic(bsp_bytes: bytes) -> tuple[bytes, dict[str, bytes]]:
    """gen_ovl: the floor and the north wall of room A replaced by textured pieces and a pillar that replaces nothing"""
    g = Glb()
    floor = g.material_png("ovl_floor", checker_png((200, 160, 90), (120, 90, 50)))
    wall = g.material_png("ovl_wall", checker_png((90, 150, 200), (40, 80, 130), cell=16))
    pillar = g.material_png("ovl_pillar", checker_png((200, 60, 60), (120, 30, 30), cell=4))
    quad(g, "floor", FLOOR_A, (0, 0, 1), floor, extras={"kingpin": {"hide_faces": [FACE_FLOOR_A]}})
    quad(g, "north", NORTH_A, (0, -1, 0), wall, extras={"kingpin": {"hide_faces": [FACE_NORTH_A]}})
    g.box((100, 100, 0), (140, 140, 96), pillar, name="pillar")
    return pack(bsp_bytes, g), {}


def effects(bsp_bytes: bytes) -> tuple[bytes, dict[str, bytes]]:
    """gen_ovl_fx: a flat-colour floor, a glowing bulb, two drip emitters, and the asset's fog and bloom"""
    g = Glb()
    floor = g.material_pbr("ovl_floor", factor=(0.10, 0.11, 0.14, 1.0))
    bulb = g.material_pbr("ovl_bulb", factor=(0.2, 0.2, 0.2, 1.0), emissive=(1.0, 0.8, 0.5), strength=4.0)
    pipe = g.material_pbr("ovl_pipe", factor=(0.18, 0.12, 0.09, 1.0))
    quad(g, "floor", FLOOR_A, (0, 0, 1), floor, extras={"kingpin": {"hide_faces": [FACE_FLOOR_A]}})
    g.box((150, 100, 100), (170, 120, 120), bulb, name="bulb")
    g.box((0, 60, 110), (256, 70, 120), pipe, name="pipe")
    drip = {"rate": 9, "jitter": 0.3, "size": 1.2, "streak": 8, "color": [0.6, 0.7, 0.8], "alpha": 0.8, "splash": 8}
    g.empty("leak_a", (90, 65, 108), {"kingpin": {"drip": drip}})
    g.empty("leak_b", (190, 65, 108), {"kingpin": {"drip": {**drip, "rate": 6, "lit": False}}})
    return pack(
        bsp_bytes,
        g,
        fog={"color": [0.25, 0.30, 0.40], "density": 0.004},
        bloom={"strength": 1.5, "threshold": 0.5, "radius": 6, "emissive": 2},
    ), {}


def hdr(w: int, h: int, value: Callable[[int, int], tuple[int, int, int]]) -> bytes:
    """a Radiance .hdr lightmap (run-length encoded scanlines): value(x, y) is the light in 1999 lightmap bytes (0 to
    255 per channel, exact: the exponent byte is 136, so a mantissa is its value)"""
    out = bytearray(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n" + f"-Y {h} +X {w}\n".encode())
    for y in range(h):
        px = [value(x, y) for x in range(w)]
        rgbe = [(r, g, b, 136 if (r or g or b) else 0) for r, g, b in px]
        out += bytes((2, 2, w >> 8, w & 255))
        for ch in range(4):
            data = bytes(p[ch] for p in rgbe)
            for k in range(0, w, 128):  # literal blocks of up to 128 bytes
                block = data[k : k + 128]
                out += bytes((len(block),)) + block
    return bytes(out)


def pool(
    cx: float, cy: float, radius: float, colour: tuple[int, int, int], base: int = 20
) -> Callable[[int, int], tuple[int, int, int]]:
    """a pool of light on a 0..1 square: the colour at its centre, falling to `base` grey at the radius"""

    def value(x: int, y: int) -> tuple[int, int, int]:
        d = ((x / 15 - cx) ** 2 + (y / 15 - cy) ** 2) ** 0.5
        k = max(0.0, 1.0 - d / radius)
        return tuple(min(255, int(base + (c - base) * k)) for c in colour)  # type: ignore[return-value]

    return value


def lit(bsp_bytes: bytes) -> tuple[bytes, dict[str, bytes]]:
    """gen_ovl_lm: the floor of room A with two lightmap styles (a warm pool, and a cool one that the style 1 switches)
    and the north wall with one lightmap; returns the overlay and its lightmap files (by game path)"""
    files = {
        "maps/gen_ovl_lm_floor0.hdr": hdr(16, 16, pool(0.5, 0.5, 0.8, (255, 200, 120))),
        "maps/gen_ovl_lm_floor1.hdr": hdr(16, 16, pool(0.2, 0.8, 0.6, (80, 140, 255), base=0)),
        "maps/gen_ovl_lm_wall.hdr": hdr(16, 16, pool(0.7, 0.5, 0.9, (240, 240, 200), base=40)),
    }
    g = Glb()
    floor = g.material_png("ovl_floor", checker_png((200, 160, 90), (120, 90, 50)))
    wall = g.material_png("ovl_wall", checker_png((90, 150, 200), (40, 80, 130), cell=16))
    styles = [{"style": 0, "path": "maps/gen_ovl_lm_floor0.hdr"}, {"style": 1, "path": "maps/gen_ovl_lm_floor1.hdr"}]
    quad(
        g,
        "floor",
        FLOOR_A,
        (0, 0, 1),
        floor,
        lightmap=True,
        extras={"kingpin": {"hide_faces": [FACE_FLOOR_A], "lightmap": styles[0]["path"], "lightmap_styles": styles}},
    )
    quad(
        g,
        "north",
        NORTH_A,
        (0, -1, 0),
        wall,
        lightmap=True,
        extras={"kingpin": {"hide_faces": [FACE_NORTH_A], "lightmap": "maps/gen_ovl_lm_wall.hdr"}},
    )
    return pack(bsp_bytes, g), files


def dressing(bsp_bytes: bytes, x: float, pages: int, name: str) -> tuple[bytes, dict[str, bytes]]:
    """an overlay of `pages` lightmapped quads side by side across the middle half of the view at distance x (the
    camera at the origin, looking along +x), each with a lightmap file of its own and so a lightmap page of its own, and
    hiding no face of the map; returns the overlay and its lightmap files (maps/NAME_lmK.hdr)"""
    g = Glb()
    material = g.material_png("ovl_dressing", checker_png((220, 200, 90), (90, 80, 30), cell=8))
    files: dict[str, bytes] = {}
    half = x / 2
    for k in range(pages):
        path = f"maps/{name}_lm{k}.hdr"
        files[path] = hdr(16, 16, pool(0.5, 0.5, 0.8, (255, 220, 120) if k % 2 == 0 else (120, 200, 255)))
        y1, y0 = half - k * x / pages, half - (k + 1) * x / pages
        corners = [(x, y0, -half), (x, y1, -half), (x, y1, half), (x, y0, half)]
        quad(g, f"dressing{k}", corners, (-1, 0, 0), material, lightmap=True, extras={"kingpin": {"lightmap": path}})
    return pack(bsp_bytes, g), files


def normal_png(size: int, height: Callable[[float, float], float], *, strength: float = 1.0) -> bytes:
    """a tangent-space normal map (OpenGL, +Y up, one tile) from a height function of (u, v) in 0..1 (periodic)"""
    px: list[tuple[int, int, int, int]] = []
    e = 1.0 / size
    for j in range(size):
        for i in range(size):
            u, v = i / size, j / size
            dx = (height((u + e) % 1.0, v) - height((u - e) % 1.0, v)) * strength * size / 2
            dy = (height(u, (v + e) % 1.0) - height(u, (v - e) % 1.0)) * strength * size / 2
            n = (-dx, dy, 1.0)
            ln = sum(c * c for c in n) ** 0.5
            px.append((*(int((c / ln * 0.5 + 0.5) * 255 + 0.5) for c in n), 255))  # type: ignore[arg-type]
    return formats.png(size, size, px)


def bricks(u: float, v: float) -> float:
    """a brick pattern's height: courses of bricks with mortar joints"""
    course = int(v * 4)
    uu = (u * 2 + (0.5 if course % 2 else 0.0)) % 1.0
    vv = (v * 4) % 1.0
    joint = 0.12
    edge = min(uu, 1 - uu, vv, 1 - vv)
    return 0.0 if edge < joint else 0.04 * math.sin(math.pi * min(1.0, (edge - joint) / 0.2)) + 0.04


def noise_png(size: int, seed: int, spread: int = 40) -> bytes:
    """a mid-grey tile of pseudo-random grain (the mean stays near 128, as a detail map must)"""
    state = seed
    px: list[tuple[int, int, int, int]] = []
    for _ in range(size * size):
        state = (state * 1103515245 + 12345) & 0x7FFFFFFF
        g = 128 + (state >> 16) % (2 * spread + 1) - spread
        px.append((g, g, g, 255))
    return formats.png(size, size, px)


def ripples(u: float, v: float) -> float:
    return 0.02 * math.sin(2 * math.pi * (3 * u + v)) + 0.015 * math.sin(2 * math.pi * (u - 4 * v))


def noise_height(u: float, v: float) -> float:
    return math.sin(2 * math.pi * 7 * u) * math.cos(2 * math.pi * 5 * v)


def relief(bsp_bytes: bytes) -> tuple[bytes, dict[str, bytes]]:
    """gen_ovl_rw: the north wall of room A in brick, with a normal map, relief, a detail map and a lightmap; the water
    of room B replaced by a water piece with ripples; two lamps"""
    files = {"maps/gen_ovl_rw_wall.hdr": hdr(16, 16, pool(0.5, 0.5, 0.9, (200, 190, 170), base=90))}
    g = Glb()
    brick = g.texture("brick", checker_png((170, 90, 70), (120, 60, 45), cell=8))
    brick_n = g.texture("brick_n", normal_png(64, bricks, strength=3.0))
    grain = g.texture("grain", noise_png(32, 7))
    grain_n = g.texture("grain_n", normal_png(32, lambda u, v: 0.01 * noise_height(u, v), strength=1.0))
    wall = g.material_pbr(
        "ovl_brick",
        base=brick,
        normal=brick_n,
        normal_scale=1.2,
        roughness=0.5,
        extras={
            "kingpin": {
                "relief": {"direct": 0.8, "specular": [2.0, 2.0, 2.0]},
                "detail": {
                    "texture": {"index": grain},
                    "normal": {"index": grain_n, "scale": 1.0},
                    "tiling": 3.0,
                    "strength": 1.0,
                    "fade": [300, 900],
                },
            }
        },
    )
    water_base = g.texture("water", checker_png((60, 110, 150), (40, 80, 120), cell=16))
    water_n = g.texture("water_n", normal_png(64, ripples, strength=2.0))
    water = g.material_pbr(
        "ovl_water",
        base=water_base,
        factor=(1.0, 1.0, 1.0, 0.55),
        normal=water_n,
        normal_scale=1.0,
        roughness=0.2,
        mode="BLEND",
        extras={
            "kingpin": {
                "water": {
                    "flow": 12,
                    "warp": True,
                    "specular": [8.0, 8.0, 8.0],
                    "ripple": {"tiling": [3.0, 5.0], "scroll": [[0.04, 0.02], [0.03, 0.05]]},
                }
            }
        },
    )
    quad(
        g,
        "north",
        NORTH_A,
        (0, -1, 0),
        wall,
        lightmap=True,
        extras={"kingpin": {"hide_faces": [FACE_NORTH_A], "lightmap": "maps/gen_ovl_rw_wall.hdr"}},
        tile=128.0,
    )
    quad(g, "water", WATER_B, (0, 0, 1), water, extras={"kingpin": {"hide_faces": [FACE_WATER_B]}}, tile=128.0)
    g.point_light("lamp_a", (128, 190, 90), intensity=6000, rng=350)
    g.point_light("lamp_b", (380, 128, 90), intensity=9000, rng=450)
    return pack(bsp_bytes, g), files
