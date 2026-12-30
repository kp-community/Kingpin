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
"""bsp_draw.py: a map drawn for one frame (kploader's "draw" loader), with its inline model in view, with
gl_ext_multitexture 1 and 0. The variable no longer changes this renderer, so each _no_multitexture case draws what
its twin draws; the pairs keep Kingpin 1.21's answers (each case's "was"), which differed. The model has a lit face and
a sky face, which has no lightmap: one a lightmap page could hold, one whose texture's T axis is out of the range the
renderer gives extents in, so that its lightmap would be no luxel high and as wide as a face's extents can be, and one
wider and one taller than 1.21's page. A lit face of 300 by 40 luxels, on a page of 512 by 128, is drawn too. A face
that ended the game in 1.21 comes last, so that the cases before it still run when one does. The collision loader is
not run on these maps (tests/README.md, "The loader tests")."""

from collections.abc import Iterator

from gen import bsp as gen_bsp
from loaders.cases import Case, Ok
from loaders.cases.bsp_header import base
from loaders.formats import bsp

# the widest lightmap a face's extents give in these cases: 16 * (2048 - 1) texels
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


def large_lit_map(s: int, t: int) -> bsp.Bsp:
    """base() with an inline model of two lit faces facing up at the origin: one of 3 by 3 luxels, and one of s by t"""
    b = base()
    small = bsp.add_quad(b, 3, 3)
    big = bsp.add_quad(b, s, t)
    bsp.pack_lighting(b, [0, small, big])
    b.models.append(bsp.Model([0.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 0.0, 0.0], 0, small, 2))
    return b


def sky_zigzag_map() -> bsp.Bsp:
    """base() with a second face in the world's node and leaf: a sky face on the floor below the view whose 24
    vertexes zigzag across y = 96, where the sky's clip plane (0, 1, 1) through the view meets the floor: a cut there
    gives a half of up to 1.5 times its vertexes"""
    b = base()
    sky = bsp.add_texinfo(b, "gen/sky", flags=bsp.SURF_SKY)
    face = bsp.add_polygon(b, [[8.0 * i, 76.0 if i % 2 == 0 else 116.0, 0.0] for i in range(24)], texinfo=sky)
    b.nodes[0].numfaces = b.models[0].numfaces = 2
    b.leaffaces.append(face)
    b.leafs[1].numleaffaces = 2
    return b


def polygon_cases() -> Iterator[Case]:
    """sky polygons the sky's clip cuts every frame: one that is not convex, and the 200-edge sky ceiling and warped
    floor of the generated map gen_polys"""
    yield Case(
        "bsp.draw.sky_zigzag",
        "BSP-DRAW-01",
        "a sky face whose vertexes zigzag across one of the sky's clip planes, drawn",
        sky_zigzag_map().build(),
        Ok(),
        "accept",
        loader="draw",
    )
    yield Case(
        "bsp.draw.polygon_room_200",
        "BSP-DRAW-01",
        "a room with a sky ceiling and a warped floor of 200 edges each, drawn",
        gen_bsp.polygon_room(200),
        Ok(),
        "drop",
        loader="draw",
    )


def large_cases() -> Iterator[Case]:
    """a lit face of 300 by 40 luxels, which 1.21 has no page for: the lightmap pages are 512 by 128. Drawn with
    gl_ext_multitexture 1 and 0, which this renderer no longer tells apart"""
    data = large_lit_map(300, 40).build()
    for label, value in (("multitexture", "1"), ("no_multitexture", "0")):
        yield Case(
            f"bsp.draw.lit_300x40_{label}",
            "BSP-DRAW-01",
            f"an inline model with a lit face of 300 by 40 luxels, drawn with gl_ext_multitexture {value}",
            data,
            Ok(),
            "fatal",
            loader="draw",
            cvars={"gl_ext_multitexture": value},
        )


def cases() -> Iterator[Case]:
    yield from polygon_cases()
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
    yield from large_cases()
