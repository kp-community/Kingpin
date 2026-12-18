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
"""bsp_draw.py: a map drawn for one frame (kploader's "draw" loader), with its inline model in view, with and without
multitexture (gl_ext_multitexture, which the renderer reads when it starts). The model has a lit face and a sky face,
which has no lightmap: one a lightmap page could hold, one whose texture's T axis is out of the range the renderer gives
extents in, so that its lightmap would be no luxel high and as wide as a face's extents can be, and one wider and one
taller than a page. A face that ended the game in 1.21 comes last, so that the cases before it still run when one
does. The collision loader is not run on these maps (tests/README.md, "The loader tests")."""

from collections.abc import Iterator

from loaders.cases import Case, Ok
from loaders.cases.bsp_header import base
from loaders.formats import bsp

# the widest lightmap a face's extents (a short in the renderer) give: 16 * (2048 - 1) texels
WIDEST = 2048

# the sky faces: (name, what it is, s and t luxels, the T axis out of range, what 1.21 does without multitexture)
SKY_FACES = (
    ("sky_small", "a sky face of 3 by 3 luxels", 3, 3, False, "drop"),
    ("sky_no_height", f"a sky face {WIDEST} luxels wide, its T axis out of range", WIDEST, 3, True, "accept-unsafe"),
    ("sky_wide", f"a sky face of {bsp.BLOCK_WIDTH} by 3 luxels, wider than a page", bsp.BLOCK_WIDTH, 3, False, "fatal"),
    ("sky_tall", f"a sky face of 3 by {bsp.BLOCK_HEIGHT + 1} luxels", 3, bsp.BLOCK_HEIGHT + 1, False, "fatal"),
)


def model_map(s: int, t: int, *, t_out_of_range: bool) -> bsp.Bsp:
    """base() with an inline model of two faces facing up at the origin: a lit one of 3 by 3 luxels, and a sky face of
    s by t luxels (its T axis 2 * MAX_SURFACE_COORD everywhere when t_out_of_range)"""
    b = base()
    lit = bsp.add_quad(b, 3, 3)
    t_axis = [0.0, 0.0, 0.0, 2 * bsp.MAX_SURFACE_COORD] if t_out_of_range else [0.0, -1.0, 0.0, 0.0]
    sky = bsp.add_texinfo(b, "gen/sky", flags=bsp.SURF_SKY, vecs=[[1.0, 0.0, 0.0, 0.0], t_axis])
    bsp.add_quad(b, s, t, texinfo=sky)
    bsp.pack_lighting(b, [0, lit])
    b.models.append(bsp.Model([0.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 0.0, 0.0], 0, lit, 2))
    return b


def cases() -> Iterator[Case]:
    for name, doc, s, t, out_of_range, was_off in SKY_FACES:
        data = model_map(s, t, t_out_of_range=out_of_range).build()
        for label, value, was in (("multitexture", "1", "accept"), ("no_multitexture", "0", was_off)):
            yield Case(
                f"bsp.draw.{name}_{label}",
                "BSP-DRAW-01",
                f"an inline model with {doc}, drawn with gl_ext_multitexture {value}",
                data,
                Ok(),
                was,
                loader="draw",
                cvars={"gl_ext_multitexture": value},
            )
