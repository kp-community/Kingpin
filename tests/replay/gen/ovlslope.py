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
"""ovlslope.py: the overlay of gen_ovl_slope (bsp.overlay_slope_room) for world_overlay_sloped_water: two sloped water
sheets whose triangles the overlay loader gives slightly different planes, and a thin upper layer just over the first
sheet. It also holds the eye and slab positions of the scene's two views and checks them: it computes the triangles'
planes and sort keys in float32 as the renderer does, and refuses to make the content unless each view would show the
fault it tests for."""

import math
import struct
from collections.abc import Sequence

from gen import formats, overlay
from gen.formats import Vec

MAP = "gen_ovl_slope"
STEPS = 64  # the translucent order's steps per unit of distance (OVL_ALPHA_STEPS in ref_gl/gl_rovl.c)
SLAB_CENTRE_HEIGHT = 8  # the slab's centre above its origin (bsp.overlay_slope_room's *1 is 16 units high)
MARGIN = (
    0.1  # in steps: how far a view's unrounded keys must be from a rounding boundary, so no float difference moves them
)

Tri = tuple[Vec, Vec, Vec]
Plane = tuple[tuple[float, float, float], float]  # (normal, distance)

# sheet A, in the room's first half: four triangles rising 1 in 8 along y, B0-B2 on the low edge and T0-T2 on the high
# edge. T1 is 1/256 unit above the slope, far more than a float rounding, so the triangles' planes differ and their keys
# at EYE_A differ on every platform
B0, B1, B2 = (128, 128, 100), (256, 128, 100), (384, 128, 100)
T0, T1, T2 = (128, 384, 132), (256, 384, 132 + 1 / 256), (384, 384, 132)
SHEET_A: list[Tri] = [(B0, B1, T1), (B0, T1, T0), (B1, B2, T2), (B1, T2, T1)]
# the upper layer: 1/8 unit over sheet A near B2, away from the slab, and before the water in the file, so only its
# distance from the eye draws it over the water
UPPER_LAYER = [(320, 136, 101.125), (376, 136, 101.125), (376, 192, 108.125), (320, 192, 108.125)]
EYE_A = (8, 160, 170)
SLAB_A = (296, 288, 70)  # seen from EYE_A, its centre is under (B0, B1, T1) and its near part under (B0, T1, T0)

# sheet B, in the room's second half: 30 x 20 cells of 16 units falling 1 in 8 along x, two triangles a cell. The first
# triangle's corner at SHEET_B_CORNER is 1/512 unit above the slope, which makes that triangle the largest, so grouping
# starts from its plane. That plane is tilted: a few cells on it is more than 1/64 unit off the sheet, and without
# fitted planes a second group starts there
SHEET_B_CORNER, SHEET_B_CELLS, SHEET_B_CELL = (528, 96), (30, 20), 16
EYE_B = (856, 64, 170)
SLAB_B = (608, 176, 57)  # under the line where the first triangle's plane stops holding the sheet


def sheet_b_height(x: float) -> float:
    return 100 - (x - SHEET_B_CORNER[0]) / 8


def sheet_b() -> tuple[list[Vec], list[int]]:
    """sheet B's vertices, row by row along y, and its triangles' indices, counter-clockwise from above"""
    (x0, y0), (nx, ny), c = SHEET_B_CORNER, SHEET_B_CELLS, SHEET_B_CELL
    verts: list[Vec] = [
        (x0 + i * c, y0 + j * c, sheet_b_height(x0 + i * c)) for j in range(ny + 1) for i in range(nx + 1)
    ]
    verts[0] = (x0, y0, sheet_b_height(x0) + 1 / 512)
    idx: list[int] = []
    for j in range(ny):
        for i in range(nx):
            a, b, d = j * (nx + 1) + i, j * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i
            idx += [a, b, d, b, d + 1, d]
    return verts, idx


def _f32(x: float) -> float:
    """x rounded to a float32"""
    (rounded,) = struct.unpack("<f", struct.pack("<f", x))
    return float(rounded)


def _normal(tri: Tri) -> Vec:
    """(b - a) x (c - a) of the triangle (a, b, c), not normalised"""
    a, b, c = tri
    return overlay.cross(overlay.sub(b, a), overlay.sub(c, a))


def loader_plane(tri: Tri) -> Plane:
    """the plane the overlay loader gives a triangle, at the loader's precision: float32 corners, the normal and
    distance worked out in double and stored as float32; the normal faces the way the loader's does, up to sign"""
    a, b, c = ((_f32(p[0]), _f32(p[1]), _f32(p[2])) for p in tri)
    n = _normal((a, b, c))
    length = math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])
    n = (n[0] / length, n[1] / length, n[2] / length)
    return (_f32(n[0]), _f32(n[1]), _f32(n[2])), _f32(n[0] * a[0] + n[1] * a[1] + n[2] * a[2])


def sort_key(eye: Vec, plane: Plane) -> tuple[int, float]:
    """(key, unrounded key): the translucent order's key of a plane seen from the eye, computed in float32 as the
    renderer does (OVL_AlphaSorted)"""
    (nx, ny, nz), dist = plane
    dot = _f32(_f32(_f32(eye[0] * nx) + _f32(eye[1] * ny)) + _f32(eye[2] * nz))
    raw = _f32(abs(_f32(dot - dist)) * STEPS)
    return int(_f32(raw + 0.5)), raw


def _area(tri: Tri) -> float:
    n = _normal(tri)
    return 0.5 * math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])


def unfitted_groups(tris: Sequence[Tri]) -> tuple[list[int], list[Plane]]:
    """each triangle's group and each group's plane as the renderer's first grouping pass makes them, before it fits
    planes: largest triangle first, each joins the first group whose plane is within 1/STEPS unit of all its corners,
    or starts a group with its own plane"""
    group = [0] * len(tris)
    planes: list[Plane] = []
    for i in sorted(range(len(tris)), key=lambda i: (-_area(tris[i]), i)):
        for g, ((nx, ny, nz), dist) in enumerate(planes):
            if all(abs(nx * v[0] + ny * v[1] + nz * v[2] - dist) <= 1 / STEPS for v in tris[i]):
                group[i] = g
                break
        else:
            group[i] = len(planes)
            planes.append(loader_plane(tris[i]))
    return group, planes


def _crossed(eye: Vec, to: Vec, tris: Sequence[Tri]) -> int:
    """the index of the first triangle the line from the eye to a point passes through, or -1; the triangles must face
    up (the inside test is in x and y)"""
    for i, (a, b, c) in enumerate(tris):
        n = _normal((a, b, c))
        de, dt = (sum(n[k] * (p[k] - a[k]) for k in range(3)) for p in (eye, to))
        if de * dt >= 0:
            continue
        x, y = (eye[k] + de / (de - dt) * (to[k] - eye[k]) for k in range(2))
        sides = [(q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0]) for p, q in ((a, b), (b, c), (c, a))]
        if all(s >= 0 for s in sides):
            return i
    return -1


def _check_split(eye: Vec, centre: Plane, beside: Plane, what: str) -> None:
    """raises unless, from the eye, the plane over the slab's centre gets a smaller key (drawn later) than the plane
    beside it, with both unrounded keys at least MARGIN from a rounding boundary"""
    (kc, rc), (kb, rb) = sort_key(eye, centre), sort_key(eye, beside)
    margin = min(abs(r - (k + d)) for k, r in ((kc, rc), (kb, rb)) for d in (-0.5, 0.5))
    if kc >= kb or margin < MARGIN:
        msg = f"{MAP}: {what}: keys {kc} ({rc}) and {kb} ({rb}) do not sort the two planes apart over the slab"
        raise ValueError(msg)


def check_views() -> None:
    """raises unless each view would show its fault. At EYE_A: with each triangle sorted by its own plane, sheet A's
    two triangles over the slab get different keys. At EYE_B: without fitted planes, sheet B is more than one group
    and its two groups over the slab get different keys"""
    centre_a = (SLAB_A[0], SLAB_A[1], SLAB_A[2] + SLAB_CENTRE_HEIGHT)
    if _crossed(EYE_A, centre_a, SHEET_A) != 0:
        msg = f"{MAP}: the slab's centre is not under sheet A's first triangle from EYE_A"
        raise ValueError(msg)
    _check_split(EYE_A, loader_plane(SHEET_A[0]), loader_plane(SHEET_A[1]), "sheet A")
    verts, idx = sheet_b()
    tris: list[Tri] = [(verts[idx[k]], verts[idx[k + 1]], verts[idx[k + 2]]) for k in range(0, len(idx), 3)]
    group, planes = unfitted_groups(tris)
    hit = _crossed(EYE_B, (SLAB_B[0], SLAB_B[1], SLAB_B[2] + SLAB_CENTRE_HEIGHT), tris)
    if len(planes) == 1 or hit < 0:
        msg = f"{MAP}: sheet B is one group without fitted planes, or the slab is not under it from EYE_B"
        raise ValueError(msg)
    _check_split(EYE_B, planes[group[hit]], planes[1 if group[hit] == 0 else 0], "sheet B")


def _mesh(g: formats.Glb, name: str, verts: Sequence[Vec], idx: Sequence[int], *, normal: Vec, material: int) -> None:
    """a piece of the overlay, textured so that the texture repeats every 128 units of x and y"""
    uvs = [(v[0] / 128, v[1] / 128) for v in verts]
    g.mesh(
        [formats.from_game(v) for v in verts], [formats.from_game(normal)] * len(verts), uvs, idx, material, name=name
    )


def overlay_glb(bsp_bytes: bytes) -> bytes:
    """the overlay: the upper layer, then sheets A and B, all of water materials that do not flow"""
    check_views()
    g = formats.Glb()
    no_flow: dict[str, object] = {"kingpin": {"water": {"flow": 0}}}
    base = g.texture("upper", overlay.checker_png((150, 170, 60), (100, 120, 40), cell=16))
    upper = g.material_pbr("ovl_upper", base=base, factor=(1.0, 1.0, 1.0, 0.5), mode="BLEND", extras=no_flow)
    base = g.texture("water", overlay.checker_png((60, 110, 150), (40, 80, 120), cell=16))
    water = g.material_pbr("ovl_water", base=base, factor=(1.0, 1.0, 1.0, 0.5), mode="BLEND", extras=no_flow)
    normal_a, normal_b = (0, -1 / math.sqrt(65), 8 / math.sqrt(65)), (1 / math.sqrt(65), 0, 8 / math.sqrt(65))
    _mesh(g, "upper", UPPER_LAYER, [0, 1, 2, 0, 2, 3], normal=normal_a, material=upper)
    corners: list[Vec] = [B0, B1, B2, T0, T1, T2]
    _mesh(g, "sheet_a", corners, [corners.index(p) for tri in SHEET_A for p in tri], normal=normal_a, material=water)
    _mesh(g, "sheet_b", *sheet_b(), normal=normal_b, material=water)
    return overlay.pack(bsp_bytes, g)
