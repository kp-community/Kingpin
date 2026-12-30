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
"""kindwall.py: the files of the draw-path map's wall (drawpaths.py): the maps gen_kinds and gen_kinds_ovl, their
textures, .props, sky and overlay."""

import colorsys
import struct
from collections.abc import Sequence

from gen import drawpaths, formats, overlay
from gen.bsp import CONTENTS_SOLID, NO_LIGHT, Bsp, Styles, Wall, chain
from gen.drawpaths import BACKING, KINDS, Panel
from gen.formats import RGB, RGBA, Glb, Json

SKY = "kinds"  # the maps' sky (env/kinds*.tga) and its window reflection picture (env/kindswinrefl.tga)
ROOM_Y, ROOM_Z = 448, 640  # the room runs y -448..448 and z 0..640; x from one backing wall to the other
LIT_STYLES = {(0,): (0, 255, 255, 255), (0, 1): (0, 1, 255, 255), (): (255, 255, 255, 255)}
ONE_CLUSTER = struct.pack("<3i", 1, 12, 13) + bytes([1, 1])  # one cluster, which sees and hears itself


def texname(kind: str, step: int = 0) -> str:
    """a kind's texture: its own, so that only the animated kinds' faces animate; step 1 is an animation's second"""
    return f"kinds/{kind}" + ("_2" if step else "")


def colour(kind: str, step: int) -> RGB:
    """a colour of its own for each kind, and for the second picture of an animation the opposite hue"""
    k = list(KINDS).index(kind)
    hue = (k * 0.381966 + 0.5 * step) % 1.0
    r, g, b = colorsys.hsv_to_rgb(hue, 0.65, 0.9)
    return int(r * 255), int(g * 255), int(b * 255)


def texture(kind: str, step: int) -> bytes:
    """a kind's picture: a checker of its colour (a fence's wire in it; glass and water lighter), 64 x 64 TGA"""
    c = colour(kind, step)
    role = KINDS[kind].texture
    if role in ("fence", "fence_border"):
        return fence(border=role == "fence_border", wire=(*c, 255))
    light: RGB = (min(255, c[0] + 70), min(255, c[1] + 70), min(255, c[2] + 70))
    return formats.tga(64, 64, formats.checker(64, 64, c, light, cell=8 if role != "water" else 16))


def fence(*, border: bool, wire: RGBA) -> bytes:
    """a wire mesh on a transparent ground: a frame of opaque texels round the edge, or (border) the edge clear"""
    size, frame, width = 64, 2, 3
    px = []
    for y in range(size):
        for x in range(size):
            edge = min(x, y) < frame or max(x, y) >= size - frame
            on = (x + y) % 16 < width or (x - y) % 16 < width
            opaque = on and not edge if border else on or edge
            px.append(wire if opaque else (60, 60, 60, 0))
    return formats.tga(size, size, px)


def wall_map() -> bytes:
    """gen_kinds: a room whose wall at x = +BACKING (and at x = -BACKING) is a light checker, the world's panels on a
    plane in front of the first and the board's (inline model *1) in front of the second, and a floor patch with light
    styles 0 and 1 under the alias models; one cluster, all faces lit"""
    b = Bsp()
    b.leaf(CONTENTS_SOLID, -1, 0, (0, 0, 0), (0, 0, 0), faces=[])
    walls, world_panels = _world_faces(b)
    nworld = len(b.faces)
    board = [_panel(b, p) for p in drawpaths.panels() if p.surface == "board"]
    _animate(b)
    every = list(range(nworld))
    mins, maxs = (-BACKING, -ROOM_Y, 0), (BACKING, ROOM_Y, ROOM_Z)
    room = b.leaf(0, 0, 1, mins, (drawpaths.DEPTH, ROOM_Y, ROOM_Z), faces=every)
    slab = b.leaf(0, 0, 1, (drawpaths.DEPTH, -ROOM_Y, 0), maxs, faces=every)
    # the walls' chain first, so that its first node is node 0, the root; its last leads to the panels' node
    root = chain(b, walls, len(b.nodes) + len(walls), (mins, maxs))
    panel_node = b.node(0, drawpaths.DEPTH, mins, maxs, [f for k, f in world_panels.items() if k != "sky"])
    b.nodes[panel_node].children = [-(slab + 1), -(room + 1)]
    # the board: one node holding its faces, empty on both sides
    lo, hi = (-drawpaths.DEPTH - 1, -ROOM_Y, 0), (-drawpaths.DEPTH + 1, ROOM_Y, ROOM_Z)
    outside = b.leaf(0, -1, 0, lo, hi, faces=[])
    board_node = b.node(0, -drawpaths.DEPTH, lo, hi, board)
    b.nodes[board_node].children = [-(outside + 1), -(outside + 1)]
    b.leaf_brushes[0] = [b.brush((-BACKING, -ROOM_Y, -16), (BACKING, ROOM_Y, 0))]
    b.models = [(mins, maxs, (0, 0, 0), root, 0, nworld), (lo, hi, (0, 0, 0), board_node, nworld, len(board))]
    start = '{\n"classname" "info_player_start"\n"origin" "0 0 24"\n}\n'
    ents = f'{{\n"classname" "worldspawn"\n"sky" "{SKY}"\n}}\n{{\n"classname" "func_wall"\n"model" "*1"\n}}\n' + start
    return b.pack(ents, ONE_CLUSTER, [(0, 0), (0, 0)], [])


def _grid(
    b: Bsp,
    plane: tuple[int, float, int],
    cuts: tuple[Sequence[float], Sequence[float]],
    tex: str,
    middle: tuple[str, int, Styles],
) -> list[int]:
    """a wall made of the 3 x 3 rectangles between cuts (four values over each of the plane's two other axes), so that
    neighbours share whole edges (a T-junction leaves a crack of undrawn pixels); the middle one has its own texture,
    flags and styles. Returns the faces row by row, the middle one at index 4"""
    axis, dist, side = plane
    us, vs = cuts
    out = []
    for j in range(3):
        for i in range(3):
            rect = (us[i], us[i + 1], vs[j], vs[j + 1])
            name, flags, styles = middle if (i, j) == (1, 1) else (tex, 0, (0, 255, 255, 255))
            out.append(b.face(axis, dist, side, rect, name, flags=flags, styles=styles))
    return out


def _room(b: Bsp) -> tuple[list[Wall], int]:
    """the room's faces, each wall's on its own plane: the floor round the styled patch and the world's backing wall
    round its sky panel each in 3 x 3 pieces, the ceiling, the board's backing wall and the side walls; returns the
    walls for the chain of nodes, and the sky panel's face"""
    (px0, py0, _), (px1, py1, _) = drawpaths.STYLED_PATCH
    floor_cuts = ((-BACKING, px0, px1, BACKING), (-ROOM_Y, py0, py1, ROOM_Y))
    floor = _grid(b, (2, 0, 0), floor_cuts, "kinds/floor", ("kinds/floor", 0, (0, 1, 255, 255)))
    ceil = [b.face(2, ROOM_Z, 1, (-BACKING, BACKING, -ROOM_Y, ROOM_Y), "kinds/backing")]
    (y0, y1), (z0, z1) = _sky_window()
    back_cuts = ((-ROOM_Y, y0, y1, ROOM_Y), (0, z0, z1, ROOM_Z))
    back = _grid(b, (0, BACKING, 1), back_cuts, "kinds/backing", (texname("sky"), KINDS["sky"].flags, NO_LIGHT))
    front = [b.face(0, -BACKING, 0, (-ROOM_Y, ROOM_Y, 0, ROOM_Z), "kinds/backing")]
    left = [b.face(1, -ROOM_Y, 0, (-BACKING, BACKING, 0, ROOM_Z), "kinds/side")]
    right = [b.face(1, ROOM_Y, 1, (-BACKING, BACKING, 0, ROOM_Z), "kinds/side")]
    walls: list[Wall] = [
        (2, 0, True, floor),
        (2, ROOM_Z, False, ceil),
        (0, -BACKING, True, front),
        (0, BACKING, False, back),
        (1, -ROOM_Y, True, left),
        (1, ROOM_Y, False, right),
    ]
    return walls, back[4]


def _world_faces(b: Bsp) -> tuple[list[Wall], dict[str, int]]:
    """the world's faces: the room's walls (for the chain of nodes) and each kind's panel, by kind"""
    walls, sky = _room(b)
    panels = {p.kind: _panel(b, p) for p in drawpaths.panels() if p.surface == "wall" and p.kind != "sky"}
    return walls, panels | {"sky": sky}


def panel_face(kind: str) -> int:
    """the number of the world's face of a kind's panel, in the map's face lump (what r_hidefaces names)"""
    return _world_faces(Bsp())[1][kind]


def _sky_window() -> tuple[tuple[float, float], tuple[float, float]]:
    """the world's sky panel (y and z ranges): a face of the backing wall where the eye sees the sky's place on the
    grid, since the sky box is drawn behind every face and a face behind a sky panel would hide it"""
    x0, y0, x1, y1 = drawpaths.grid_rect(list(KINDS).index("sky"))
    view = drawpaths.VIEWS["world"]
    a = drawpaths.unproject(view, x0, y0, BACKING)
    c = drawpaths.unproject(view, x1, y1, BACKING)
    return (min(a[1], c[1]), max(a[1], c[1])), (min(a[2], c[2]), max(a[2], c[2]))


def _panel(b: Bsp, p: Panel) -> int:
    """a panel's face on its plane (x = DEPTH facing the world's eye, x = -DEPTH facing the board's)"""
    kind = KINDS[p.kind]
    xs = sorted({c[1] for c in p.corners})
    zs = sorted({c[2] for c in p.corners})
    side = 1 if p.surface == "wall" else 0
    styles = LIT_STYLES[kind.styles]
    return b.face(
        0, p.corners[0][0], side, (xs[0], xs[-1], zs[0], zs[-1]), texname(p.kind), flags=kind.flags, styles=styles
    )


def _animate(b: Bsp) -> None:
    """each animated kind's texture an animation of its two pictures"""
    for name, kind in KINDS.items():
        if kind.animated:
            b.animate([texname(name), texname(name, 1)])


def overlay_file(bsp_bytes: bytes) -> tuple[bytes, dict[str, bytes]]:
    """gen_kinds_ovl's overlay: one rectangle below the panels that replaces no face, in brick with a normal map and
    relief, lit by its own lightmap (a pool of light) and a lamp in front of it"""
    lightmap = f"maps/{drawpaths.MAP_OVERLAY}_relief.hdr"
    files = {lightmap: overlay.hdr(16, 16, overlay.pool(0.5, 0.5, 0.9, (200, 190, 170), base=90))}
    g = Glb()
    brick = g.texture("brick", overlay.checker_png((170, 90, 70), (120, 60, 45), cell=8))
    brick_n = g.texture("brick_n", overlay.normal_png(64, overlay.bricks, strength=3.0))
    wall = g.material_pbr(
        "kinds_brick",
        base=brick,
        normal=brick_n,
        normal_scale=1.2,
        roughness=0.5,
        extras={"kingpin": {"relief": {"direct": 0.8, "specular": [2.0, 2.0, 2.0]}}},
    )
    view = drawpaths.VIEWS["world"]
    x0, y0, x1, y1 = drawpaths.OVERLAY_RECT
    depth = drawpaths.OVERLAY_DEPTH
    corners = [drawpaths.unproject(view, x, y, depth) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))]
    extras: Json = {"kingpin": {"lightmap": lightmap}}
    overlay.quad(g, "relief", corners, (-1, 0, 0), wall, tile=64.0, lightmap=True, extras=extras)
    lamp = drawpaths.unproject(view, (x0 + x1) / 2, (y0 + y1) / 2, depth / 2)
    g.point_light("lamp", lamp, intensity=40000, rng=600)
    return overlay.pack(bsp_bytes, g), files


def files() -> dict[str, bytes]:
    """every file the wall needs, by its path under the game folder's main"""
    out: dict[str, bytes] = {}
    for name, kind in KINDS.items():
        out[f"textures/{texname(name)}.tga"] = texture(name, 0)
        if kind.animated:
            out[f"textures/{texname(name, 1)}.tga"] = texture(name, 1)
        if kind.props:
            out[f"textures/{texname(name)}.tga.props"] = kind.props.encode()
    out["textures/kinds/floor.tga"] = formats.tga(
        64, 64, formats.checker(64, 64, (120, 120, 110), (90, 90, 80), cell=16)
    )
    out["textures/kinds/backing.tga"] = formats.tga(64, 64, formats.checker(64, 64, (215, 215, 205), (185, 185, 175)))
    out["textures/kinds/side.tga"] = formats.tga(64, 64, formats.checker(64, 64, (150, 140, 130), (130, 120, 110)))
    for k, suf in enumerate(("rt", "bk", "lf", "ft", "up", "dn")):
        sky = formats.checker(64, 64, (60 + 25 * k, 120, 210 - 20 * k), (90 + 25 * k, 150, 235 - 20 * k), cell=16)
        out[f"env/{SKY}{suf}.tga"] = formats.tga(64, 64, sky)
    # the windows' reflection of the sky: a bright gradient, so a reflection shows on any face
    refl = [(200 - 2 * y, 210 - y, 255, 255) for y in range(64) for _ in range(64)]
    out[f"env/{SKY}winrefl.tga"] = formats.tga(64, 64, refl)
    m = wall_map()
    out[f"maps/{drawpaths.MAP}.bsp"] = m
    out[f"maps/{drawpaths.MAP_OVERLAY}.bsp"] = m
    glb, more = overlay_file(m)
    out[f"maps/{drawpaths.MAP_OVERLAY}.overlay.glb"] = glb
    out.update(more)
    return out
