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
"""glassroom.py: gen_glass, the map of world_alpha_reflect and world_monolightmap_pages: a room in which the eye looks
along +x at a row of translucent and fence panes that reflect the sky, a row of opaque lit panels below them and a sky
window in the far wall; and two brush entities, a glass box with a translucent sky face and a plain lit box."""

from dataclasses import dataclass

from gen import formats
from gen.bsp import (
    CONTENTS_SOLID,
    FACE_LIGHT,
    NO_LIGHT,
    ONE_CLUSTER,
    SURF_ALPHA,
    SURF_REFLECT_STRONG,
    SURF_REFLECT_WEAK,
    SURF_SKY,
    SURF_TRANS33,
    SURF_TRANS66,
    Bsp,
    Wall,
    box_tree,
    four_styles,
    grid_wall,
    start_at,
    wall_chain,
)
from gen.formats import RGB, Point, Vec
from gen.scene import Light
from scenes import Rect

MAP = "gen_glass"
EYE: Vec = (0, 0, 240)  # the scenes' eye, looking along +x with 90 degrees across 640 pixels
DEPTH = 320  # the panels' plane, x = DEPTH: a unit is a pixel there
FRONT, BACK, SIDE, TOP = -64, 480, 400, 560  # the room: x from FRONT to BACK, y from -SIDE to SIDE, z from 0 to TOP
OVERLAP = 16  # each wall runs this far past the walls it meets, so their seams show a wall, never nothing
PANEL_SIZE = 64  # a panel's side, in pixels at DEPTH: 2 x 2 tiles
PANEL_STEP = 96  # from one pane's or panel's left edge to the next's, in pixels
SWITCHED_STYLE = 32  # the light style the panes and the switched panel take as their second style
# the opaque panels' baked light: coloured, so that a one-channel page shows it differently from a colour page
WARM: RGB = (220, 150, 70)
BLEND_TEX, CUTOFF_TEX = "glassroom/blend", "glassroom/fencecut"
SKY_WINDOW = (384, 288, 576, 384)  # the sky face in the far wall, as the eye sees it (x0, y0, x1, y1 in pixels)
BOX_HALF: Vec = (24, 32, 32)  # the brush entities' half sizes about their origin


@dataclass(frozen=True)
class Panel:
    """a pane or an opaque panel: its face's texture, flags, light styles and baked light"""

    texture: str
    flags: int = 0
    styles: tuple[int, ...] = (0,)
    light: RGB = FACE_LIGHT


PANES_TOP, PANES_LEFT = 64, 96  # the panes' row: its top and its first pane's left edge (pixels)
PANES: dict[str, Panel] = {
    "trans33": Panel("gen/glass", SURF_TRANS33 | SURF_REFLECT_STRONG, (0, SWITCHED_STYLE)),
    "trans66": Panel("gen/glass", SURF_TRANS66 | SURF_REFLECT_WEAK, (0, SWITCHED_STYLE)),
    "blended": Panel(BLEND_TEX, SURF_REFLECT_WEAK, (0, SWITCHED_STYLE)),
    "fence": Panel("gen/fenceb", SURF_ALPHA | SURF_REFLECT_STRONG, (0, SWITCHED_STYLE)),
    "fence_cutoff": Panel(CUTOFF_TEX, SURF_ALPHA | SURF_REFLECT_WEAK, (0, SWITCHED_STYLE)),
}
OPAQUE_TOP, OPAQUE_LEFT = 192, 32  # the opaque panels' row: its top and its first panel's left edge (pixels)
OPAQUE_PANELS: dict[str, Panel] = {
    "wall": Panel("gen/wall", light=WARM),
    "floor": Panel("gen/floor", light=WARM),
    "ceil": Panel("gen/ceil", light=WARM),
    "door": Panel("gen/door", light=WARM),
    "dynamic": Panel("gen/wall", light=WARM),
    "switched": Panel("gen/wall", styles=(0, SWITCHED_STYLE), light=WARM),
}


def point_at(px: float, py: float, depth: float = DEPTH) -> Point:
    """the point at that depth that the eye sees at screen pixel (px, py)"""
    scale = depth / 320
    return (EYE[0] + depth, EYE[1] + (320 - px) * scale, EYE[2] + (240 - py) * scale)


def screen_rect(name: str) -> Rect:
    """a pane's or panel's place on the screen (x0, y0, x1, y1 in pixels): 2 x 2 whole tiles"""
    if name in PANES:
        x, y = PANES_LEFT + PANEL_STEP * list(PANES).index(name), PANES_TOP
    else:
        x, y = OPAQUE_LEFT + PANEL_STEP * list(OPAQUE_PANELS).index(name), OPAQUE_TOP
    return x, y, x + PANEL_SIZE, y + PANEL_SIZE


def light_in_front(name: str, colour: Vec, radius: float) -> Light:
    """a dynamic light 24 units in front of a pane's or panel's middle"""
    x0, y0, x1, y1 = screen_rect(name)
    _, y, z = point_at((x0 + x1) / 2, (y0 + y1) / 2)
    return (DEPTH - 24, y, z), colour, radius


def _panel_face(b: Bsp, name: str, p: Panel) -> int:
    """a pane's or panel's face on the panels' plane, facing the eye"""
    x0, y0, x1, y1 = screen_rect(name)
    (_, ya, za), (_, yb, zb) = point_at(x0, y0), point_at(x1, y1)
    return b.face(0, DEPTH, 1, (yb, ya, zb, za), p.texture, flags=p.flags, styles=four_styles(p.styles), light=p.light)


def _room(b: Bsp) -> list[Wall]:
    """the room's walls, each on its own plane: the far wall in 3 x 3 pieces round the sky window, and one face for
    each other wall; returns them for the chain of nodes"""
    x0, x1, y0, y1, z0, z1 = FRONT - OVERLAP, BACK + OVERLAP, -SIDE - OVERLAP, SIDE + OVERLAP, -OVERLAP, TOP + OVERLAP
    (_, sy1, sz1), (_, sy0, sz0) = (
        point_at(SKY_WINDOW[0], SKY_WINDOW[1], BACK),
        point_at(SKY_WINDOW[2], SKY_WINDOW[3], BACK),
    )
    back = grid_wall(
        b, (0, BACK, 1), ((y0, sy0, sy1, y1), (z0, sz0, sz1, z1)), "gen/wall", ("gen/sky", SURF_SKY, NO_LIGHT)
    )
    return [
        (2, 0, True, [b.face(2, 0, 0, (x0, x1, y0, y1), "gen/floor")]),
        (2, TOP, False, [b.face(2, TOP, 1, (x0, x1, y0, y1), "gen/ceil")]),
        (0, FRONT, True, [b.face(0, FRONT, 0, (y0, y1, z0, z1), "gen/wall")]),
        (0, BACK, False, back),
        (1, -SIDE, True, [b.face(1, -SIDE, 0, (x0, x1, z0, z1), "gen/wall")]),
        (1, SIDE, False, [b.face(1, SIDE, 1, (x0, x1, z0, z1), "gen/wall")]),
    ]


def _box(b: Bsp, texture: str, flags: int, front_flags: int) -> tuple[Vec, Vec, int, int]:
    """an inline model: a box about its origin (BOX_HALF), its face towards -x with front_flags and the others with
    flags; returns its bounds, its first node and its first face"""
    d0: Vec = (-BOX_HALF[0], -BOX_HALF[1], -BOX_HALF[2])
    d1: Vec = BOX_HALF
    first = len(b.faces)
    faces = []
    for axis in range(3):
        a, c = [i for i in range(3) if i != axis]
        r = (d0[a], d1[a], d0[c], d1[c])
        sky = axis == 0 and bool(front_flags & SURF_SKY)
        faces.append(
            b.face(axis, d0[axis], 1, r, "gen/sky" if sky else texture, flags=front_flags if axis == 0 else flags)
        )
        faces.append(b.face(axis, d1[axis], 0, r, texture, flags=flags))
    return d0, d1, box_tree(b, d0, d1, faces), first


def glass_map(*, qbsp: bool = False) -> bytes:
    """gen_glass: the room, one cluster in two leaves either side of the node that holds the panels; inline model *1, a
    lit glass box (SURF_TRANS33) whose face towards -x is a translucent sky face; and *2, a plain lit box. qbsp: the
    QBSP map layout"""
    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (0, 0, 0), faces=[])
    walls = _room(b)
    panels = [_panel_face(b, n, p) for n, p in (PANES | OPAQUE_PANELS).items()]
    nworld = len(b.faces)
    every = list(range(nworld))
    mins, maxs = (FRONT, -SIDE, 0), (BACK, SIDE, TOP)
    near = b.leaf(0, 0, 1, mins, (DEPTH, SIDE, TOP), faces=every)
    far = b.leaf(0, 0, 1, (DEPTH, -SIDE, 0), maxs, faces=every)
    # the walls' chain first, so that its first node is node 0, the root; its last leads to the panels' node
    root = wall_chain(b, walls, len(b.nodes) + len(walls), (mins, maxs))
    panel_node = b.node(0, DEPTH, mins, maxs, panels)
    b.nodes[panel_node].children = [-(far + 1), -(near + 1)]
    b.leaf_brushes[0] = [b.brush((FRONT, -SIDE, -16), (BACK, SIDE, 0))]
    models: list[tuple[Vec, Vec, Vec, int, int, int]] = [(mins, maxs, (0, 0, 0), root, 0, nworld)]
    for texture, flags, front_flags in (("gen/glass", SURF_TRANS33, SURF_SKY | SURF_TRANS33), ("gen/door", 0, 0)):
        d0, d1, node, first = _box(b, texture, flags, front_flags)
        models.append((d0, d1, (0, 0, 0), node, first, len(b.faces) - first))
    b.models = models
    ents = '{\n"classname" "worldspawn"\n"sky" "gen"\n}\n'
    ents += '{\n"classname" "func_wall"\n"model" "*1"\n}\n{\n"classname" "func_wall"\n"model" "*2"\n}\n'
    ents += start_at((0, 0, 24))
    return b.pack(ents, ONE_CLUSTER, [(0, 0), (0, 0)], [], qbsp=qbsp)


def files() -> dict[str, bytes]:
    """the map's own textures, by their path under the game folder's main (the rest are the gen set's): a blended
    texture, and a fence with a transparent border whose .props makes its alpha test GL_GEQUAL 0.2"""
    blend = formats.tga(64, 64, formats.checker(64, 64, (200, 120, 160), (160, 90, 130), cell=16))
    return {
        f"textures/{BLEND_TEX}.tga": blend,
        f"textures/{BLEND_TEX}.tga.props": b"alpha = blend 0.5\n",
        f"textures/{CUTOFF_TEX}.tga": formats.fence(border=True, wire_colour=(230, 200, 60, 255)),
        f"textures/{CUTOFF_TEX}.tga.props": b"alpha = mask 0.2\n",
    }
