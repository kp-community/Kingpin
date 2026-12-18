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
"""cmgeom.py: the rotation of the collision tests' transformed traces, in double precision, for the real-number
answers a case states with a tolerance (a model is rotated by Quake's pitch, yaw and roll, in degrees)."""

import math
from collections.abc import Sequence

Vec3 = tuple[float, float, float]
Matrix = tuple[Vec3, Vec3, Vec3]


def matrix(pitch: float, yaw: float, roll: float) -> Matrix:
    """the rows that take a world vector to the model's frame: its dot products with forward, minus right, and up of the
    angles (the order of the engine's AngleVectors: yaw about z, then pitch, then roll)"""
    sy, cy = math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
    sp, cp = math.sin(math.radians(pitch)), math.cos(math.radians(pitch))
    sr, cr = math.sin(math.radians(roll)), math.cos(math.radians(roll))
    forward = (cp * cy, cp * sy, -sp)
    right = (-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp)
    up = (cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp)
    return forward, (-right[0], -right[1], -right[2]), up


def apply(m: Matrix, v: Sequence[float]) -> Vec3:
    """the vector in the model's frame"""
    return (
        sum(a * b for a, b in zip(m[0], v, strict=True)),
        sum(a * b for a, b in zip(m[1], v, strict=True)),
        sum(a * b for a, b in zip(m[2], v, strict=True)),
    )


def unapply(m: Matrix, v: Sequence[float]) -> Vec3:
    """the world vector of a vector in the model's frame (the rows are an orthonormal basis, so the inverse is the
    transpose)"""
    return (
        sum(m[i][0] * v[i] for i in range(3)),
        sum(m[i][1] * v[i] for i in range(3)),
        sum(m[i][2] * v[i] for i in range(3)),
    )
