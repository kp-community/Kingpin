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
"""limits.py: the maps of the world-limit scenes (scenes/world), built from the tiles of gen/tiles.py, and the numbers
the scenes share with them: each map's grid and its tiles."""

from collections.abc import Sequence

from gen import bsp, overlay, visgrid
from gen.bsp import STYLE_NONE, Styles
from gen.tiles import LIGHTS, NO_STYLES, SWITCHED, T2, T15H, T30, Kind, Tile, TileMap


def all_cells(
    kind: Kind, cols: int, rows: int, *, tiles: int = 0, styles: Styles = NO_STYLES, novis: bool = False
) -> bytes:
    """a map that is one wall of tiles of one kind and one texture, each of its own light colour, in cell order: one for
    every cell of the cols x rows grid, or `tiles` of them (past the last cell they share the first cells). Its
    lightmaps fill ceil(tiles / per page) pages, in that order"""
    m = TileMap(kind, cols, rows)
    n = tiles or cols * rows
    m.wall(0, [Tile(i % (cols * rows), 0, i % LIGHTS, styles) for i in range(n)])
    return m.pack(visibility=not novis)


SMOKE = (8, 8)  # world_smoke: 64 tiles of 30 x 16, two pages
PAGES = (72, 56)  # 4,032 tiles of 30 x 16: 126 pages of 32, the most a map holds
EDGES = (4, 4)  # 2 tiles of the page's extreme sizes and 14 of 30 x 16


def edges() -> bytes:
    """a map with a lightmap of 127 x 6 luxels (the widest a page takes, at the left of page 1) and one of 1 x 128 (the
    tallest, which has no place beside it: the first column of page 2), then 14 tiles of 30 x 16 on page 2"""
    cols, rows = EDGES
    m = TileMap(T30, cols, rows)
    wide, tall = Kind(127, 6), Kind(1, 128)
    tiles = [Tile(0, 0, 0, SWITCHED, wide), Tile(1, 0, 1, SWITCHED, tall)]
    m.wall(0, tiles + [Tile(i, 0, i % LIGHTS, SWITCHED) for i in range(2, cols * rows)])
    return m.pack()


def large() -> bytes:
    """a map with a lightmap of 200 x 40 luxels and one of 40 x 200 (each of more than 867 luxels, and wider or taller
    than 1.21's page: the pages are 256 x 256), of four colours each, then 14 tiles of 30 x 16"""
    cols, rows = EDGES
    m = TileMap(T30, cols, rows)
    wide, tall = Kind(200, 40, quadrants=True), Kind(40, 200, quadrants=True)
    tiles = [Tile(0, 0, 0, SWITCHED, wide), Tile(1, 0, 1, SWITCHED, tall)]
    m.wall(0, tiles + [Tile(i, 0, i % LIGHTS, SWITCHED) for i in range(2, cols * rows)])
    return m.pack()


PAGES125 = (40, 100)  # 4,000 tiles of 30 x 16: 125 pages of 32 (a tall grid: the picture shows its middle)
OVERLAYS = {  # map name: (the grid of its tiles, the tiles, the overlay's lightmap pages)
    "gen_t3_ovl128": (PAGES, 4032, 1),  # 126 + 1 = 128 lightmap pages in all, the most there are
    "gen_t3_ovl125_2": (PAGES125, 4000, 2),  # 125 + 2 = 128
    "gen_t3_ovl129": (PAGES, 4032, 2),  # 126 + 2 = 129
}


def overlay_files(name: str, bsp: bytes, cols: int, pages: int) -> dict[str, bytes]:
    """the map's overlay (maps/NAME.overlay.glb) and its lightmap files, by game path: the quads are at half the
    distance of the first wall"""
    glb, files = overlay.dressing(bsp, cols * 4, pages, name)
    return {f"maps/{name}.overlay.glb": glb, **files}


def with_overlay() -> dict[str, bytes]:
    """the maps of OVERLAYS and every overlay file they have, by game path"""
    out: dict[str, bytes] = {}
    for name, ((cols, rows), tiles, pages) in OVERLAYS.items():
        bsp = all_cells(T30, cols, rows, tiles=tiles, styles=SWITCHED)
        out[f"maps/{name}.bsp"] = bsp
        out.update(overlay_files(name, bsp, cols, pages))
    return out


MAX_MODELS = 1024  # the inline models a map has at most (the world is the first)
BUCKETS = (32, 64)  # 2,048 cells
BUCKETS_WIDE = (64, 128)  # 8,192 cells
PROPS_DIR = "gen_t3p"  # textures whose .props change the lighting colour
PROPS = b"lighting rgb = 255, 230, 200\n"


def pair_tiles(n: int, textures: int, cells: int) -> list[Tile]:
    """n tiles, in cell order (past the last cell the first cells again), tile j with texture j % textures: on a
    lightmap page of `textures` tiles that is each texture once, so every tile has a (texture, page) pair of its own"""
    return [Tile(j % cells, j % textures, j % LIGHTS, SWITCHED) for j in range(n)]


def bucket_map(kind: Kind, grid: tuple[int, int], n: int, textures: int, *, texdir: str = "gen_t3") -> bytes:
    """a map of n tiles with n (texture, page) pairs of their own"""
    m = TileMap(kind, *grid, texdir=texdir)
    m.wall(0, pair_tiles(n, textures, grid[0] * grid[1]))
    return m.pack()


SENTINEL_CELL = 32 * 32 + 16  # in the middle of the picture, of BUCKETS' grid
SENTINEL_D, SENTINEL_E = 30, 31  # the textures of the two quads that fill it


def sentinel() -> bytes:
    """2,049 (texture, page) pairs, the 2,049th (the trigger) the last tile of the second wall, and a cell in the middle
    of the picture left to two coplanar quads D and E of the third wall, the first two faces of the lump, so on page 1.
    Page 1 holds D, E, then F (texture E) and X (texture D) first of the first wall, which makes the pairs (E, 1) and
    (D, 1) the first two buckets; the other 2,047 tiles of the first wall and the second wall's two (the second the
    trigger) have pairs of their own. When the 2,049th pair empties the table, D and E make their buckets again,
    E the later one: the picture there shows E (the same triangles, so the depths are the same, and a later draw
    shows); without the emptying, D is drawn after E and shows"""
    cells = BUCKETS[0] * BUCKETS[1]
    tex = [SENTINEL_D, SENTINEL_E, SENTINEL_E, SENTINEL_D, *range(28)]  # the first lump positions, page 1
    tiles = [Tile(SENTINEL_CELL, tex[j] if j < len(tex) else j % 32, j % LIGHTS, SWITCHED) for j in range(2051)]
    m = TileMap(T30, *BUCKETS)
    m.wall(2, tiles[:2])
    cell = [c for c in range(cells) if c != SENTINEL_CELL]
    first = [Tile(cell[j - 2], t.tex, t.light, t.styles) for j, t in enumerate(tiles[2:2049], 2)]
    m.wall(0, first)
    m.wall(1, [Tile(k, t.tex, t.light, t.styles) for k, t in enumerate(tiles[2049:])])
    return m.pack()


def inline_buckets() -> bytes:
    """a backdrop (one face on the last wall, with a lightmap of one luxel) for the world, and inline model *1: 2,049
    tiles with pairs of their own, on the second wall"""
    m = TileMap(T30, *BUCKETS)
    m.wall(2, [Tile(0, 0, 0, SWITCHED, Kind(1, 1), (BUCKETS[0], BUCKETS[1]))])
    m.wall(1, pair_tiles(2049, 32, BUCKETS[0] * BUCKETS[1]), inline=True)
    return m.pack()


# the triangles of 4 MB and of 8 MB of indices (349,525 and 699,050): the groups the renderer once wrote its per-frame
# index stream in, and the whole of that stream
IBO_HALF = 4 * 1024 * 1024 // 12
IBO_LIMIT = 8 * 1024 * 1024 // 12
# the first large bucket of world_ibo_groups: with the backdrop's seven quads and A (16 triangles) it makes IBO_HALF
# triangles exactly
IBO_GROUP = IBO_HALF - 16
QUAD = 2  # the triangles of a quad
IBO_TRIANGLES = 250  # a polygon of 252 corners
IBO_ROW = 32  # the row of the picture (of 64, the middle) that the tiles of the index maps are in


def outline_tiles(tex: int, triangles: int, cell: int) -> list[Tile]:
    """tiles that share one polygon of 252 points round the edge of a cell (250 triangles, the fan from one corner:
    those whose points are on the two edges at that corner have no area) and, for the rest, a polygon of its own:
    together `triangles` triangles in one bucket (one texture, and one page, which holds all of them)"""
    whole, rest = divmod(triangles, IBO_TRIANGLES)
    tile = Tile(cell, tex, tex % LIGHTS, SWITCHED, T2, outline=IBO_TRIANGLES + 2)
    tiles = [tile] * whole
    if rest:
        tiles.append(Tile(cell, tex, tex % LIGHTS, SWITCHED, T2, outline=rest + 2))
    return tiles


def band_map(huge: Sequence[int]) -> bytes:
    """a map of very large buckets: a tile A, then one cell of `huge` triangles for each number given, then a tile C,
    side by side in the middle row of the picture, one cell (a tile of 20 pixels) each, which keeps the many overlapping
    triangles of a block cheap to fill; the rest of the picture is in flat backdrop faces of a bucket each, before
    them in the face lump, so that their buckets are the first. The blocks' faces are in buckets of their own, in that
    order: the small buckets are drawn first, then each large one"""
    cols, rows = BUCKETS
    cells = [IBO_ROW * cols + 16 + 4 * k - 2 * len(huge) for k in range(len(huge) + 2)]  # centred, four cells apart
    one = Kind(1, 1)
    back = [
        Tile(0, 1, 1, SWITCHED, one, (cols, IBO_ROW)),
        Tile((IBO_ROW + 1) * cols, 2, 2, SWITCHED, one, (cols, rows - IBO_ROW - 1)),
    ]
    cursor = IBO_ROW * cols
    for cell in [*cells, (IBO_ROW + 1) * cols]:
        if cell > cursor:
            k = len(back) + 1
            back.append(Tile(cursor, k, k, SWITCHED, one, (cell - cursor, 1)))
        cursor = cell + 1
    first = 1 + len(back)  # the texture of the first block
    tiles = list(back)
    for k, (cell, n) in enumerate(zip(cells, [QUAD, *huge, QUAD], strict=True)):
        if n == QUAD:
            tiles.append(Tile(cell, first + k, (first + k) % LIGHTS, SWITCHED, T2))
        else:
            tiles += outline_tiles(first + k, n, cell)
    m = TileMap(T2, *BUCKETS)
    m.wall(0, tiles)
    return m.pack()


VIS_CLUSTERS = 65536  # the clusters a map declares at most: rows of 8,192 bytes
VIS_ROW = VIS_CLUSTERS // 8  # a row's bytes
# the leaves that list the bars Z, A, B, C, D: clusters 0, 1000, 20000, 32,767 (the highest a leaf has) and 30000
VIS_BARS = [0, 2000, 40000, 65534, 60000]
VIS_CAMERAS = {
    (60, 100): (50, 51),
    (60, 101): (52, -1),
    (60, 105): (50, 52),
}  # a camera cell: the clusters of its upper and lower leaf
VIS_CELLS = {(60, 102): 53, (60, 103): 54, (60, 104): -1}  # cells that are one leaf, with these clusters
FEW_CLUSTERS = 9  # clusters declared by gen_t3_vis_few: rows of 2 bytes, for leaves that have 3 of them
FEW_CAMERAS = {(60, 100): (0, 1), (60, 101): (2, 2), (60, 102): (1, 1)}


def vis65536() -> bytes:
    """a map of 65,536 leaves and 65,536 clusters. Leaf i has cluster i // 2 (the highest, 32,767: all a leaf can
    have, as its cluster is a 16-bit signed number), except the cells of the cameras, whose rows are the ones below:
    the first camera's upper leaf sees (clusters) 0 (bar Z), 50 and 1000 (bar A), its probe's leaf 0, 51, 20000 (bar
    B), 32,767 (bar C) and 65,535 (no leaf has it); the second camera's upper leaf 0 and 1000, its probe's leaf has
    no cluster (-1, which sees everything); the third camera has the first one's cluster and a probe in the
    second one's upper cluster's leaf; one cell's row is 0 and 1000 and then zeros for more than the 8,192
    bytes of the row; one's, the last in the file, is 0 and 1000 and the file ends; one has no cluster. Bar D is
    seen by none of the rows"""
    g = visgrid.Grid(lambda i: i // 2, VIS_CELLS, VIS_CAMERAS, VIS_BARS)
    rows = {
        "default": visgrid.compress([0], VIS_ROW),
        "camera1": visgrid.compress([0, 50, 1000], VIS_ROW),
        "probe1": visgrid.compress([0, 51, 20000, 32767, 65535], VIS_ROW),
        "camera2": visgrid.compress([0, 1000], VIS_ROW),
        "overrun": visgrid.compress([0, 1000], 126) + bytes((0, 255)) * 40,  # 10,200 zeros in a row of 8,192 bytes
        "cut": visgrid.compress([0, 1000], 126),
    }
    named = {50: "camera1", 51: "probe1", 52: "camera2", 53: "overrun", 54: "cut"}
    pack = g.pack(visgrid.vis_lump(VIS_CLUSTERS, rows, lambda c: named.get(c, "default")))
    for k, leaf in enumerate(VIS_BARS):
        if g.bsp.leafs[leaf][1] != leaf // 2:
            msg = f"bar {k}: leaf {leaf} is one of the special cells"
            raise ValueError(msg)
    return pack


def vis_few() -> bytes:
    """a map of 65,536 leaves with 3 clusters (leaf i has cluster i % 3) and a visibility lump of 9: rows of 2 bytes,
    which the renderer copies and merges 8,192 bytes of, one for each leaf. Cluster 0 sees 0 and 1, cluster 1 sees 2,
    cluster 2 sees 0 (its row, the last in the file, has a zero byte that the file ends on)"""
    g = visgrid.Grid(lambda i: i % 3, {}, FEW_CAMERAS, [0, 1, 2])
    rows = {
        "c0": visgrid.compress([0, 1], 2),
        "c1": visgrid.compress([2], 2),
        "c2": bytes((1, 0)),
    }
    named = {1: "c1", 2: "c2"}
    return g.pack(visgrid.vis_lump(FEW_CLUSTERS, rows, lambda c: named.get(c, "c0")))


COLLIDE = 377  # texture numbers this far apart hash a page 125 away to nearly the same bucket (see collide)
K30X28 = Kind(30, 28)  # 840 luxels (the most a lightmap has is 867): 16 to a page


def collide() -> bytes:
    """a map in which buckets of different textures collide in the hash table. A bucket's slot is
    (texnum * 2654435761 + page * 40503) >> 20 (12 bits): textures 377 apart (texture 377 is the 377th image after
    texture 0) have, 125 pages apart, slots 35,196 apart in 2^20: nearly the same. The map has 126 pages of 16 tiles,
    each page with a tile of texture 0, one of texture 377 and 14 of textures 1 to 14, so the runs of buckets that
    textures 0 and 377 make (a texture's 126 pages are 5 slots, and linear probing makes a run of 126 of them) overlap,
    and a bucket is often met where a bucket of the other texture is"""
    cols, rows = 42, 48
    m = TileMap(K30X28, cols, rows)
    m.register(COLLIDE + 1)
    textures = [0, COLLIDE, *range(1, 15)]
    m.wall(0, [Tile(j, textures[j % 16], j % LIGHTS, SWITCHED) for j in range(cols * rows)])
    return m.pack()


def items() -> bytes:
    """4,200 tiles of 2 x 2 luxels and one texture on two pages (4,032 and 168 tiles): two buckets with more than 4,096
    surfaces in a set, so that the set's list of surfaces (4,096 to start with) doubles"""
    return all_cells(T2, 70, 60, styles=SWITCHED)


OVERLAP = (16, 12)  # world_dynamic_page_overlap's grid: every cell in the picture, a tile 40 pixels square
NARROW = Kind(4, 16)  # a lightmap 4 luxels wide


def page_overlap() -> bytes:
    """the first two rows of 30 x 16 tiles fill page 1 and the next two page 2, so each tile of rows 2 and 3 has its
    lightmap where the tile two rows above it has its own; rows 4 and 5 are tiles of 4 x 16 luxels, side by side on
    the wall: the first 8 stacked in page 2's columns 120 to 123, past its 30 x 16 tiles, the rest side by side along
    page 3's bottom edge; two faces of 2 x 2 luxels fill the rows below"""
    cols, rows = OVERLAP
    m = TileMap(T30, cols, rows)
    tiles = [Tile(i, i % 8, i % LIGHTS) for i in range(4 * cols)]
    tiles += [Tile(i, 8 + i % 4, i % LIGHTS, kind=NARROW) for i in range(4 * cols, 6 * cols)]
    half = cols // 2
    tiles += [Tile(6 * cols + k * half, 12 + k, 5 + k, kind=T2, span=(half, rows - 6)) for k in range(2)]
    m.wall(0, tiles)
    return m.pack()


STYLES_GRID = (16, 12)  # world_styles_switched_many's grid: every cell in the picture
# the styles of the four columns that repeat across it: plain, switched twice, animated
STYLE_COLUMNS: tuple[Styles, ...] = (
    NO_STYLES,
    (0, 32, STYLE_NONE, STYLE_NONE),
    (0, 32, STYLE_NONE, STYLE_NONE),
    (0, 1, STYLE_NONE, STYLE_NONE),
)


STYLES_PAINTED = (5, 9)  # the row and column of the tile with a lightmap of its own, for light paint


def styles_many() -> bytes:
    """tiles of 15 x 8 luxels: the first 8 rows (128 tiles) fill page 1, the last 4 rows page 2; across each row the
    columns repeat plain, switched (style 32), switched (style 32), animated (style 1). The tiles of a light colour
    share its lightmap, but the one at STYLES_PAINTED has its own, so paint on it stays on it"""
    cols, rows = STYLES_GRID
    painted = STYLES_PAINTED[0] * cols + STYLES_PAINTED[1]
    m = TileMap(T15H, cols, rows)
    m.wall(
        0, [Tile(i, i % 6, LIGHTS if i == painted else i % LIGHTS, STYLE_COLUMNS[i % 4]) for i in range(cols * rows)]
    )
    return m.pack()


def maps() -> dict[str, bytes]:
    """every map by name (maps/NAME.bsp)"""
    return {
        "gen_t3_smoke": all_cells(T30, *SMOKE),
        "gen_t3_pages126": all_cells(T30, *PAGES, styles=SWITCHED),
        "gen_t3_pages127": all_cells(T30, *PAGES, tiles=4033, styles=SWITCHED),
        "gen_t3_pages130": all_cells(T30, *PAGES, tiles=4129, styles=SWITCHED),
        "gen_t3_pages300": all_cells(T30, 100, 96, styles=SWITCHED),
        "gen_t3_edges": edges(),
        "gen_t3_large": large(),
        "gen_t3_vis65536": vis65536(),
        "gen_t3_vis_few": vis_few(),
        "gen_t3_inline1024": bsp.two_rooms("gen", padding=MAX_MODELS - 2),
        "gen_t3_bk2047": bucket_map(T30, BUCKETS, 2047, 32),
        "gen_t3_bk2048": bucket_map(T30, BUCKETS, 2048, 32),
        "gen_t3_bk2049": bucket_map(T30, BUCKETS, 2049, 32),
        "gen_t3_bk2049s": sentinel(),
        "gen_t3_bk8193": bucket_map(T15H, BUCKETS_WIDE, 8193, 128),
        "gen_t3_bkcombo": bucket_map(T30, PAGES, 4032, 32),
        "gen_t3_bkprops": bucket_map(T30, BUCKETS, 2049, 32, texdir=PROPS_DIR),
        "gen_t3_bkcollide": collide(),
        "gen_t3_bkitems": items(),
        "gen_t3_novis": all_cells(T30, *SMOKE, novis=True),
        "gen_t3_bkent": inline_buckets(),
        "gen_t3_ibo_groups": band_map([IBO_GROUP, IBO_GROUP + 17]),
        "gen_t3_ibo_8mb": band_map([IBO_LIMIT]),
        "gen_t3_ibo_cut": band_map([IBO_LIMIT + 1]),
        "gen_t3_overlap": page_overlap(),
        "gen_t3_styles": styles_many(),
    }
