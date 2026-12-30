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
"""drawpaths.py: the draw-path map: every surface kind the renderer draws differently, every drawer that draws it
(the world, a brush entity, alias models) and every setting that changes the path, laid out as panels on a wall the
scenes drawpaths_* look at; the shots each setting's scene takes, and which panels must change between two shots and
which must not. tests/README.md, "The draw-path map", says how to add to it."""

import math
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field, replace

from gen.bsp import SURF_ALPHA, SURF_BAKED_LIGHT, SURF_SKY, SURF_TRANS33, SURF_TRANS66, SURF_WARP
from gen.formats import Vec

MAP = "gen_kinds"  # the wall of panels, the board and the alias models' floor patch
MAP_OVERLAY = "gen_kinds_ovl"  # the same map with an overlay piece below the panels

SURF_FLOWING, SURF_SPECULAR = 0x40, 0x400
SURF_REFLECT_WEAK, SURF_REFLECT_STRONG, SURF_REFLECT_FAKE = 0x4000, 0x8000, 0x10000000
# the entity flags the drawers and the alias models are drawn with: name -> (bit, the entity field that holds it)
ENTITY_FLAGS: dict[str, tuple[int, str]] = {"RF_TRANSLUCENT": (32, "flags"), "RF2_SURF_ALPHA": (512, "renderfx2")}

WIDTH, HEIGHT, TILE = 640, 480, 32
CAPTION_BOTTOM = 12  # the caption's band covers the top 12 rows of the frame (scenes.common.caption)
MIN_TILES = 2  # a region holds at least this many whole tiles across and down
SHRINK = 4  # a region is its panel's rectangle on the screen less this many pixels each side
MARGIN = 8  # a panel's rectangle on the screen is its 2 x 2 tiles and this many pixels each side
COLS, ROWS = 6, 4  # the panel grid: each panel on 2 x 2 tiles, with a tile between panels
GRID_COL, GRID_ROW = 2, 1  # the tile column and row of the top left panel's first tile
DEPTH = 320  # the panels' distance from the eye: a unit is a pixel there (90 degrees across 640 pixels)
BACKING = 416  # the backing wall's distance from the eye, far enough that a panel's dynamic light does not reach it
EYE_Z = 320  # the eye's height for the wall and the board

Rect = tuple[int, int, int, int]


@dataclass(frozen=True)
class Kind:
    """a surface kind: its texinfo flags, its texture (kindwall.py makes it), its texture's .props, its light styles,
    whether its chain of pictures moves or keeps the first picture (a still kind has none), and what else changes its
    picture: a dynamic light (lit), the time (warp and flowing), light style 1 (styled)"""

    flags: int
    texture: str
    props: str = ""
    styles: tuple[int, ...] = (0,)
    chain: str = ""  # "" still; "moves": the face's pictures follow the frame; "first": it keeps its first picture
    lit: bool = True
    time: bool = False

    @property
    def animated(self) -> bool:
        return bool(self.chain)

    @property
    def styled(self) -> bool:
        return 1 in self.styles


GLASS, WATER = "glass", "water"
KINDS: dict[str, Kind] = {
    "lightmapped": Kind(0, "plain"),
    "styled": Kind(0, "plain", styles=(0, 1)),
    "fence": Kind(SURF_ALPHA, "fence"),
    "fence_border": Kind(SURF_ALPHA, "fence_border"),
    "trans33": Kind(SURF_TRANS33, GLASS),
    "trans66": Kind(SURF_TRANS66, GLASS),
    "trans33_baked": Kind(SURF_TRANS33 | SURF_BAKED_LIGHT, GLASS),
    "blended": Kind(0, "blend", props="alpha = blend 0.5\n"),
    "warp": Kind(SURF_WARP, WATER, styles=(), lit=False, time=True),
    "warp_trans33": Kind(SURF_WARP | SURF_TRANS33, WATER, styles=(), lit=False, time=True),
    "flowing": Kind(SURF_FLOWING, "plain", time=True),
    "flowing_trans33": Kind(SURF_FLOWING | SURF_TRANS33, GLASS, time=True),
    "sky": Kind(SURF_SKY, "sky", styles=(), lit=False),
    # with gl_specular on, a specular face takes no dynamic light
    "specular": Kind(SURF_SPECULAR, "plain", lit=False),
    "reflect_weak": Kind(SURF_REFLECT_WEAK, "plain"),
    "reflect_strong": Kind(SURF_REFLECT_STRONG, "plain"),
    "reflect_fake": Kind(SURF_REFLECT_FAKE, "plain"),
    # animated: two pictures of distinct colours; Quake II's translucent faces keep their first picture
    "lightmapped_anim": Kind(0, "plain", chain="moves"),
    "fence_anim": Kind(SURF_ALPHA, "fence", chain="moves"),
    "fence_border_anim": Kind(SURF_ALPHA, "fence_border", chain="moves"),
    "trans33_anim": Kind(SURF_TRANS33, GLASS, chain="first"),
    "trans66_anim": Kind(SURF_TRANS66, GLASS, chain="first"),
    "warp_anim": Kind(SURF_WARP, WATER, styles=(), chain="moves", lit=False, time=True),
    "flowing_anim": Kind(SURF_FLOWING, "plain", chain="moves", time=True),
}


@dataclass(frozen=True)
class View:
    org: Vec
    yaw: float
    surface: str  # what it looks at: "wall" (the world's panels), "board" (inline model *1) or "alias"


VIEWS: dict[str, View] = {
    "world": View((0, 0, EYE_Z), 0, "wall"),
    "board": View((0, 0, EYE_Z), 180, "board"),
    "alias": View((0, -192, 32), 90, "alias"),
}


@dataclass(frozen=True)
class Drawer:
    view: str
    flags: tuple[str, ...] = ()  # the board's entity flags (ENTITY_FLAGS); the alias models have their own


DRAWERS: dict[str, Drawer] = {
    "world": Drawer("world"),
    "entity": Drawer("board"),
    "entity_translucent": Drawer("board", ("RF_TRANSLUCENT",)),
    "entity_surf_alpha": Drawer("board", ("RF2_SURF_ALPHA",)),
    "alias": Drawer("alias"),
}


@dataclass(frozen=True)
class AliasModel:
    """an alias model of the alias drawer: its file, its entity's flags and alpha, its yaw, whether it lerps from
    frame 0 to frame 1 (its backlerp is the shot's), its place in the 2 x 2 grid (column, row from the top) and its
    face towards the eye in its own units (y of the face, x and z ranges over its frames)"""

    model: str
    flags: tuple[str, ...] = ()
    alpha: float = 0.0
    yaw: float = 0
    lerp: bool = False
    cell: tuple[int, int] = (0, 0)
    front: float = -12
    span: tuple[float, float, float, float] = (-12, 12, 0, 24)


ALIAS_MODELS: dict[str, AliasModel] = {
    "alias_translucent": AliasModel("models/gen/box.md2", ("RF_TRANSLUCENT",), 0.5, cell=(0, 0)),
    "alias_alpha": AliasModel("models/gen/alphapair.md2", yaw=90, cell=(0, 1), front=-20),
    "alias_opaque": AliasModel("models/gen/box.md2", cell=(1, 0)),
    "alias_lerp": AliasModel("models/gen/box.md2", lerp=True, cell=(1, 1), span=(-12, 12, 0, 27)),
}
ALIAS_FRONT = 64  # the models' faces towards the eye are this far from it
ALIAS_STEP = (40, 40)  # the grid's columns and rows, in units
ALIAS_FLOOR = 40  # the top row floats this high; R_LightPoint takes both rows' light from the patch under them
STYLED_PATCH = ((-48, -168, 0), (48, -80, 0))  # the floor patch under the models, light styles 0 and 1


def alias_origin(name: str) -> Vec:
    m, v = ALIAS_MODELS[name], VIEWS["alias"]
    x = (m.cell[0] - 0.5) * ALIAS_STEP[0]
    return (x, v.org[1] + ALIAS_FRONT - m.front, ALIAS_FLOOR * (1 - m.cell[1]))


# ---- the panels and where they are on the screen ----


@dataclass(frozen=True)
class Panel:
    kind: str
    surface: str  # "wall" or "board"
    corners: tuple[Vec, Vec, Vec, Vec]  # in game units, round the edge
    centre: Vec


def basis(v: View) -> tuple[Vec, Vec]:
    """the view's forward and left directions (it looks level)"""
    c, s = math.cos(math.radians(v.yaw)), math.sin(math.radians(v.yaw))
    return (round(c, 9), round(s, 9), 0), (round(-s, 9), round(c, 9), 0)


def project(v: View, p: Vec) -> tuple[float, float]:
    """a point's place on the 640 x 480 screen (pixels from the top left) seen from the view (90 degrees across)"""
    fwd, left = basis(v)
    d = [p[k] - v.org[k] for k in range(3)]
    depth = sum(d[k] * fwd[k] for k in range(3))
    lateral = sum(d[k] * left[k] for k in range(3))
    return WIDTH / 2 - WIDTH / 2 * lateral / depth, HEIGHT / 2 - WIDTH / 2 * d[2] / depth


def unproject(v: View, x: float, y: float, depth: float) -> Vec:
    """the point at that depth seen at screen pixel (x, y)"""
    fwd, left = basis(v)
    lateral, up = (WIDTH / 2 - x) * depth / (WIDTH / 2), (HEIGHT / 2 - y) * depth / (WIDTH / 2)
    rise = (0, 0, up)
    return tuple(round(v.org[k] + depth * fwd[k] + lateral * left[k] + rise[k], 3) for k in range(3))


def grid_rect(k: int) -> Rect:
    """the screen rectangle of the k-th panel, row by row: its 2 x 2 tiles and MARGIN pixels round them"""
    col, row = k % COLS, k // COLS
    x, y = (GRID_COL + 3 * col) * TILE, (GRID_ROW + 3 * row) * TILE
    return x - MARGIN, y - MARGIN, x + 2 * TILE + MARGIN, y + 2 * TILE + MARGIN


OVERLAY_RECT: Rect = (2 * TILE, 12 * TILE + MARGIN, 18 * TILE, HEIGHT - MARGIN)  # below the panels
OVERLAY_DEPTH = BACKING - 4  # the overlay piece is just in front of the backing wall, out of the panels' lights
OVERLAY_SURFACES = 2  # one rectangle, two triangles, each an overlay surface of its own


def panels() -> list[Panel]:
    """every kind on the wall (the world) and on the board (inline model *1), each at its grid place"""
    out = []
    for surface, view in (("wall", VIEWS["world"]), ("board", VIEWS["board"])):
        for k, name in enumerate(KINDS):
            x0, y0, x1, y1 = grid_rect(k)
            corners = tuple(unproject(view, x, y, DEPTH) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)))
            centre = unproject(view, (x0 + x1) / 2, (y0 + y1) / 2, DEPTH)
            out.append(Panel(name, surface, (corners[0], corners[1], corners[2], corners[3]), centre))
    return out


def whole_tiles(r: Rect) -> tuple[int, int]:
    """how many whole tiles the rectangle holds across and down"""
    x0, y0, x1, y1 = r
    return max(0, x1 // TILE - -(-x0 // TILE)), max(0, (y1 // TILE) - -(-y0 // TILE))


def shrink(r: Rect) -> Rect:
    """the region of a rectangle on the screen: SHRINK pixels in from each side, inside the frame"""
    x0, y0, x1, y1 = r
    return max(0, x0 + SHRINK), max(0, y0 + SHRINK), min(WIDTH, x1 - SHRINK), min(HEIGHT, y1 - SHRINK)


def layout(view: str) -> dict[str, Rect]:
    """the screen rectangle of each thing the view shows, by name (the kinds; the alias models; the overlay piece);
    ValueError when the panels outnumber the grid, when a region holds fewer than 2 x 2 whole tiles or meets the
    caption's band, or when the still and the animated panels are mirror images top to bottom"""
    v = VIEWS[view]
    if len(KINDS) > COLS * ROWS:
        msg = f"{len(KINDS)} kinds and {COLS * ROWS} places on the wall: a second view per drawer is needed"
        raise ValueError(msg)
    pattern = [[KINDS[n].animated for n in list(KINDS)[r * COLS : (r + 1) * COLS]] for r in range(ROWS)]
    if pattern == pattern[::-1]:
        msg = "the still and animated panels are the same upside down: a frame drawn upside down would pass"
        raise ValueError(msg)
    if v.surface == "alias":
        out = {}
        for name, m in ALIAS_MODELS.items():
            ox, oy, oz = alias_origin(name)
            front = oy + m.front
            a = project(v, (ox + m.span[0], front, oz + m.span[3]))
            b = project(v, (ox + m.span[1], front, oz + m.span[2]))
            out[name] = (round(a[0]), round(a[1]), round(b[0]), round(b[1]))
    else:
        out = {name: grid_rect(k) for k, name in enumerate(KINDS)}
        if v.surface == "wall":
            out["overlay"] = OVERLAY_RECT
    for name, r in out.items():
        region = shrink(r)
        if min(whole_tiles(region)) < MIN_TILES and name != "overlay":
            msg = f"{view}: {name}'s region {region} holds fewer than 2 x 2 whole tiles"
            raise ValueError(msg)
        if region[1] < CAPTION_BOTTOM:
            msg = f"{view}: {name}'s region {region} meets the caption's band"
            raise ValueError(msg)
    return out


def region(view: str, name: str) -> Rect:
    return shrink(layout(view)[name])


def dlights(view: str) -> list[tuple[Vec, Vec, float]]:
    """the shot's dynamic lights: one in front of each panel the view shows, too small to reach its neighbours or
    the backing wall behind it (origin, colour, intensity)"""
    v = VIEWS[view]
    if v.surface not in ("wall", "board"):
        return []
    fwd, _ = basis(v)
    return [
        (tuple(p.centre[k] - DLIGHT_FRONT * fwd[k] for k in range(3)), (1, 0.9, 0.7), DLIGHT_INTENSITY)
        for p in panels()
        if p.surface == v.surface
    ]


DLIGHT_FRONT, DLIGHT_INTENSITY = 24, 120.0


# ---- the settings and their shots ----


@dataclass(frozen=True)
class Toggle:
    """one more shot after a drawer's last: the same with a cvar at another value, which must differ from it in the
    named region (None: the whole frame)"""

    drawer: str
    cvar: str
    value: str
    region: str | None = None


@dataclass(frozen=True)
class Proof:
    """what shows that a setting acted in its scene: log lines, frame-trace counters on the first saved world frame,
    or the setting's toggle of that cvar"""

    logs: tuple[str, ...] = ()
    counts: tuple[tuple[str, int], ...] = ()
    toggle: str = ""


@dataclass(frozen=True)
class Setting:
    """one factor against the defaults: the cvars it sets (and the defaults of those and of its toggles, which the
    renderer must still have), whether they need a renderer restart, the fog it sends, the map, the drawers it is
    played with, its toggle shots and its proof"""

    scene: str
    cvars: Mapping[str, str] = field(default_factory=dict)
    defaults: Mapping[str, str] = field(default_factory=dict)
    restart: bool = False
    fog: str = ""  # SetEnvironmentMap's arguments, or "" for none
    map: str = MAP
    drawers: tuple[str, ...] = tuple(DRAWERS)
    toggles: tuple[Toggle, ...] = ()
    proof: Proof = Proof()


SETTINGS: dict[str, Setting] = {
    "defaults": Setting("drawpaths_defaults"),
    "fog": Setting(
        "drawpaths_fog",
        defaults={"gl_fog": "1"},
        fog="0.004 0.5,0.45,0.4 0 0,0,0",
        toggles=(Toggle("world", "gl_fog", "0"),),
        proof=Proof(toggle="gl_fog"),
    ),
    "nomt": Setting(
        "drawpaths_nomt",
        {"gl_ext_multitexture": "0"},
        {"gl_ext_multitexture": "1", "r_alphalightmaps": "1"},
        restart=True,
        drawers=("world", "entity", "entity_translucent"),
        # with one texture unit a translucent brush entity's lightmaps are blended only with r_alphalightmaps
        toggles=(Toggle("entity_translucent", "r_alphalightmaps", "0"),),
        proof=Proof(logs=("...ignoring GL_ARB_multitexture",)),
    ),
    "worldshader": Setting(
        "drawpaths_worldshader",
        {"r_worldshader": "1"},
        {"r_worldshader": "0"},
        drawers=("world", "entity"),
        proof=Proof(logs=("world lighting: shader path",)),
    ),
    "overlay": Setting(
        "drawpaths_overlay",
        defaults={"r_overlay_relief": "1"},
        map=MAP_OVERLAY,
        drawers=("world",),
        toggles=(Toggle("world", "r_overlay_relief", "0", "overlay"),),
        proof=Proof(counts=(("overlay", OVERLAY_SURFACES),), toggle="r_overlay_relief"),
    ),
    "bloom": Setting(
        "drawpaths_bloom",
        {"r_bloom": "1"},
        {"r_bloom": "0"},
        drawers=("world",),
        toggles=(Toggle("world", "r_bloom", "0"),),
        proof=Proof(toggle="r_bloom"),
    ),
}


@dataclass(frozen=True)
class ShotState:
    """one frame of a drawpaths scene: the drawer and its view, the time, the board's frame, light style 1's level,
    whether the dynamic lights are on, the alias lerp's backlerp, the cvars that differ from the defaults, a restart
    of the renderer before it, whether it is a warm-up (not saved), its caption, and for a toggle shot the cvar it
    sets, the region it must change and a known failure's issue"""

    drawer: str
    time: float
    frame: int = 0
    style: float = 1.0
    dlight: bool = False
    backlerp: float = 1.0
    cvars: tuple[tuple[str, str], ...] = ()
    restart: bool = False
    warm: bool = False
    caption: str = ""
    toggle: tuple[str, str, str | None, str] | None = None  # cvar, value, region name or None, issue or ""


def world_frame(time: float) -> int:
    """the frame the world's animated textures follow: twice the time in seconds"""
    return int(time * 2)


STYLE_DOWN = 0.3  # light style 1 when a shot changes it


def view_shots(drawer: str, start: float, cvars: tuple[tuple[str, str], ...]) -> list[ShotState]:
    """a drawer's shots from the time start: a warm-up (a map's first frame draws every face at once), then one change
    at a time: the animation's frame, the time, light style 1, the dynamic lights (the alias models: the lerp, then
    the style)"""
    b = ShotState(drawer, start, cvars=cvars)
    if drawer == "world":
        steps = [
            (b, "world frame even"),
            (replace(b, time=start + 0.5), "world frame odd: opaque chains move, translucent keep the first"),
            (replace(b, time=start + 0.5, style=STYLE_DOWN), "light style 1 down"),
            (replace(b, time=start + 0.5, style=STYLE_DOWN, dlight=True), "a dynamic light on each panel"),
        ]
    elif drawer == "entity":
        steps = [
            (b, "board frame 0"),
            (replace(b, frame=1), "board frame 1, time held: opaque chains move"),
            (replace(b, frame=1, time=start + 0.25), "time on: warp and flowing move"),
            (replace(b, frame=1, time=start + 0.25, style=STYLE_DOWN), "light style 1 down"),
            (replace(b, frame=1, time=start + 0.25, style=STYLE_DOWN, dlight=True), "a dynamic light on each panel"),
        ]
    elif drawer == "alias":
        steps = [
            (b, "models: the lerping one at frame 0"),
            (replace(b, time=start + 0.1, backlerp=0.0), "the lerping model at frame 1"),
            (replace(b, time=start + 0.1, backlerp=0.0, style=STYLE_DOWN), "light style 1 down under the models"),
        ]
    else:
        steps = [(b, f"{drawer}: frame 0"), (replace(b, frame=1), f"{drawer}: frame 1")]
    first = replace(steps[0][0], warm=True, caption="warm-up")
    return [first] + [replace(s, caption=f"{drawer}: {text}") for s, text in steps]


def plan(setting: str) -> list[ShotState]:
    """the shots of a setting's scene: each of its drawers in turn, each from a whole second on (the world's frame is
    even there), a drawer's toggles after its last shot"""
    st = SETTINGS[setting]
    cvars = tuple(sorted(st.cvars.items()))
    out: list[ShotState] = []
    for k, drawer in enumerate(st.drawers):
        shots = view_shots(drawer, 10.1 + 2 * k, cvars)
        if k == 0 and st.restart:
            shots[0] = replace(shots[0], restart=True)
        last = shots[-1]
        for t in st.toggles:
            if t.drawer == drawer:
                toggled = tuple(sorted({**st.cvars, t.cvar: t.value}.items()))
                caption = f"{last.caption}; {t.cvar} {t.value}"
                shots.append(replace(last, cvars=toggled, caption=caption, toggle=(t.cvar, t.value, t.region, "")))
        out += shots
    return out


def switch_plan(rows: Mapping[str, tuple[str, str, str | None, str]]) -> list[ShotState]:
    """the shots of drawpaths_switches: per drawer, a warm-up and a shot at the defaults with the dynamic lights on
    (some switches act only on a lit face), then one shot per cvar of rows (cvar -> (value, drawer, region name or
    None, issue)), each set alone and compared with that shot"""
    out: list[ShotState] = []
    drawers = sorted({d for _, d, _, _ in rows.values()}, key=list(DRAWERS).index)
    for k, drawer in enumerate(drawers):
        base = ShotState(drawer, 10.1 + 2 * k, dlight=drawer != "alias")
        out += [replace(base, warm=True, caption="warm-up"), replace(base, caption=f"{drawer}: the defaults")]
        for name, (value, d, where, issue) in rows.items():
            if d == drawer:
                toggle = (name, value, where, issue)
                out.append(replace(base, cvars=((name, value),), caption=f"{name} {value}", toggle=toggle))
    return out


# ---- what each pair of shots must show ----


@dataclass(frozen=True)
class Check:
    """one panel (or model, or the whole frame) of a pair of shots: what changed between them, whether the region must
    differ or stay the same, or why it is drawn only (no assertion)"""

    thing: str
    drawer: str
    change: str  # "chain", "time", "style", "dlight", "lerp" or the toggled cvar
    a: int
    b: int
    rect: Rect | None
    differ: bool
    issue: str = ""
    drawn: str = ""  # the reason the pair proves nothing about the thing (no assertion is made)


def changes(p: ShotState, q: ShotState) -> list[str]:
    """what differs between two shots of a drawer"""
    out = []
    if p.drawer == "world":
        chain_moved = world_frame(p.time) % 2 != world_frame(q.time) % 2
    else:
        chain_moved = p.frame % 2 != q.frame % 2
    if chain_moved:
        out.append("chain")
    if p.time != q.time:
        out.append("time")
    if p.style != q.style:
        out.append("style")
    if p.dlight != q.dlight:
        out.append("dlight")
    if p.backlerp != q.backlerp:
        out.append("lerp")
    return out


def kind_moves(kind: Kind, change: str) -> bool:
    """whether that change alters the kind's picture"""
    return {
        "chain": kind.chain == "moves",
        "time": kind.time,
        "style": kind.styled,
        "dlight": kind.lit,
    }.get(change, False)


def checks(shots: Sequence[ShotState]) -> list[Check]:
    """the checks of every pair of consecutive saved shots of a drawer: a toggle shot must differ from the drawer's last
    shot that is not one; otherwise each panel must differ when what changed alters it and stay the same when nothing
    that changed does. Shot numbers count every frame, warm-ups included"""
    out: list[Check] = []
    base = 0  # the number of the drawer's last saved shot that is not a toggle
    for n in range(1, len(shots)):
        p, q = shots[n - 1], shots[n]
        a, b = n, n + 1
        if q.warm or p.warm or p.drawer != q.drawer:
            continue
        view = DRAWERS[q.drawer].view
        if not p.toggle:
            base = a
        if q.toggle:
            name, _, where, issue = q.toggle
            rect = region(view, where) if where else None
            out.append(Check(where or "frame", q.drawer, name, base, b, rect, differ=True, issue=issue))
            continue
        what = changes(p, q)
        for thing in layout(view):
            if thing == "overlay":
                continue
            rect = region(view, thing)
            if thing in ALIAS_MODELS:
                m = ALIAS_MODELS[thing]
                moves = ("lerp" in what and m.lerp) or "style" in what
                out.append(Check(thing, q.drawer, "+".join(what), a, b, rect, differ=moves))
                continue
            kind = KINDS[thing]
            moving = [c for c in what if kind_moves(kind, c)]
            change = "+".join(what)
            if "chain" in what and kind.animated and kind.time and "time" in what:
                why = "the time moves the face whatever its chain does; the chain is asserted on the board"
                out.append(Check(thing, q.drawer, change, a, b, rect, differ=True, drawn=why))
            else:
                out.append(Check(thing, q.drawer, change, a, b, rect, differ=bool(moving)))
    return out


DifferPair = tuple[int, int] | tuple[int, int, Rect] | tuple[int, int, Rect | None, str]  # as scenes.DifferPair
SamePair = tuple[int, int] | tuple[int, int, Rect]  # as scenes.SamePair


def assertions(shots: Sequence[ShotState]) -> tuple[list[DifferPair], list[SamePair]]:
    """the scene's differ= and same= from its shots (the checks that are not drawn only)"""
    differ: list[DifferPair] = []
    same: list[SamePair] = []
    for c in checks(shots):
        pair: SamePair = (c.a, c.b) if c.rect is None else (c.a, c.b, c.rect)
        if c.drawn:
            continue
        if c.issue:
            differ.append((c.a, c.b, c.rect, c.issue))
        elif c.differ:
            differ.append(pair)
        else:
            same.append(pair)
    return differ, same


def proof(setting: str, shots: Sequence[ShotState]) -> tuple[dict[int, dict[str, int]], list[str]]:
    """the scene's counts= (on its first saved world frame) and logs= from the setting's proof"""
    pr = SETTINGS[setting].proof
    counts: dict[int, dict[str, int]] = {}
    if pr.counts:
        first = next(k for k, s in enumerate(shots) if not s.warm and s.drawer == "world")
        counts[first + 1] = dict(pr.counts)
    return counts, list(pr.logs)


# ---- the map's account of the renderer: flags read elsewhere, picture picks, cross-references ----

# surface flags the renderer reads that are not a kind's: what sets them, and the scene that draws them
FLAG_ROLES: dict[str, tuple[str, str, str]] = {
    "SURF_LIGHT": ("paint", "light paint skips the faces that give light", "state_lightpaint_floor"),
    "SURF_METAL": ("load", "gl_test_specular makes metal faces specular at load", "drawpaths_switches"),
    "SURF_PLANEBACK": ("internal", "the side of its plane a face is on", "drawpaths_defaults"),
    "SURF_DRAWSKY": ("internal", "a sky face (the sky kind)", "drawpaths_defaults"),
    "SURF_DRAWTURB": ("internal", "a warped face (the warp kinds)", "drawpaths_defaults"),
    "SURF_CLAMP_T": ("internal", "a fence fitted to one tile of its texture", "view_fences"),
    "SURF_RECACHE": ("internal", "a lightmap rebuilt once after light paint or an overlay", "state_lightpaint_floor"),
    "SURF_UNLIT": ("internal", "a translucent face without light data", "view_map_without_lighting"),
    "SURF_HIDDEN_DIAG": ("internal", "the r_hidefaces diagnostic", "drawpaths_switches"),
    "SURF_HIDDEN_OVL": ("internal", "a face the map overlay replaces", "overlay_basic"),
    "SURF_OVERLAY": ("internal", "a map overlay's triangle", "drawpaths_overlay"),
    "SURF_OVL_GPU": ("internal", "an overlay triangle too large for the CPU lightmap", "world_overlay_129"),
}

# entity flags the renderer reads that are not a drawer's: what they do, and the scene that draws them ("" none)
ENTITY_FLAG_ROLES: dict[str, tuple[str, str, str]] = {
    "RF_MINLIGHT": ("model", "a model never darker than a floor", "ent_translucent_fullbright_minlight"),
    "RF_FULLBRIGHT": ("model", "a model at full light", "ent_translucent_fullbright_minlight"),
    "RF_GLOW": ("model", "a model's light pulses", "ent_translucent_fullbright_minlight"),
    "RF_DIMLIGHT": ("model", "a model at a dim light", "ent_renderfx_alone"),
    "RF_WEAPONMODEL": ("model", "the view weapon", "ent_weapon_depthhack_gunfov"),
    "RF_DEPTHHACK": ("model", "the view weapon's depth range", "ent_weapon_depthhack_gunfov"),
    "RF_SHELL_RED": ("model", "a shell round a model", "ent_shells"),
    "RF_SHELL_GREEN": ("model", "a shell round a model", "ent_shells"),
    "RF_SHELL_BLUE": ("model", "a shell round a model", "ent_shells"),
    "RF_BEAM": ("beam", "a beam, not a model", "ent_beam"),
    "RF2_TRAIL_BEAM": ("beam", "a rail trail's beam", "ent_rail_trail"),
    "RF2_TRAIL_FLARE": ("beam", "a rail trail's flare", "ent_rail_trail"),
    "RF2_DIR_LIGHTS": ("model", "directional model lighting", "ent_model_dlights"),
    "RF2_MODULUS_FRAME": ("model", "frames past the last wrap", "ent_renderfx_alone"),
    "RF2_PASSALPHA": ("model", "the entity's alpha passed to the model", "ent_renderfx_alone"),
    "RF2_PASSLIGHT": ("model", "the entity's light level passed to the model", "ent_renderfx_alone"),
    "RF2_8": ("model", "a model drawn at its frame without the lerp", "ent_renderfx_alone"),
    "RF_REFL_MAP": ("internal", "set by the renderer on a model it draws with a reflection map", ""),
    "RF_FACING": ("sprite", "a sprite turned by the entity's angles: the effect paths' own scenes", ""),
    "RF_FACINGUP": ("sprite", "a sprite with the entity's up: the effect paths' own scenes", ""),
    "RF_FRAMELERP": ("model", "no extra lighting rules for the model", ""),
    "RF_VIEWERMODEL": ("model", "no extra lighting rules for the model (drawn only in mirrors)", ""),
    "RF2_NOSHADOW": ("model", "a model that casts no shadow", ""),
}

# every function of ref_gl that takes a face's picture straight from its texinfo, and why it need not animate
PICTURE_PICKS: dict[tuple[str, str], str] = {
    ("gl_rsurf.c", "R_TextureAnimation"): "the animation's own step function",
    ("gl_rsurf.c", "R_AlphaSurfaceImage"): "this pass never animates Quake II's translucent faces or blended ones; "
    "a fence goes through R_TextureAnimation",
    ("gl_rsurf.c", "R_SurfaceIsTranslucent"): "the pass is chosen by the first picture's transparent border, for the "
    "whole chain",
    ("gl_rsurf.c", "GL_BuildPolygonFromSurface"): "load time: texture coordinates from the picture's size",
    ("gl_model.c", "Mod_TexinfoImages"): "load time: finds the texinfo's pictures",
    ("gl_model.c", "Mod_FitFenceTile"): "load time: fits a fence to one tile of its picture",
    ("gl_rovl.c", "OVL_BuildSurfaces"): "load time: an overlay triangle shares a hidden face's lightmap",
    ("gl_rovl.c", "OVL_MatRef"): "load time: an overlay material takes the flags of a map texture of its picture",
    ("gl_rovl.c", "OVL_TriHost"): "load time: an overlay triangle's texture scale from its host face",
    ("gl_rovl.c", "OVL_ShotLine"): "diagnostic: names the picture in the r_shot log",
}

# (kind, drawer) cells that cannot be drawn, with the reason
NOT_APPLICABLE: dict[tuple[str, str], str] = {}

# what the map leaves to another scene: what -> (where, the scene's name)
ALSO: dict[str, tuple[str, str]] = {
    "EF_ANIM_ALL / EF_ANIM_ALLFAST: an entity's frame from the time": ("tests/host/clscenes.py", "entity_effects"),
    "an animated fence door of the original two rooms": ("tests/replay/scenes", "view_fences_animated"),
    "lit translucent faces of the original two rooms": ("tests/replay/scenes", "view_translucent_lit"),
}


@dataclass(frozen=True)
class Cell:
    thing: str
    drawer: str
    setting: str
    change: str
    status: str  # "asserted", "drawn" or "n/a"
    reason: str
    scene: str
    shots: tuple[int, int]


def cells() -> list[Cell]:
    """every (thing, drawer, setting, change) of the map with its status: asserted (a same or differ holds it), drawn
    (its hash holds it, with the reason) or n/a (with the reason)"""
    out: list[Cell] = []
    for name, st in SETTINGS.items():
        for c in checks(plan(name)):
            na = NOT_APPLICABLE.get((c.thing, c.drawer))
            status = "n/a" if na else "drawn" if c.drawn else "asserted"
            out.append(Cell(c.thing, c.drawer, name, c.change, status, na or c.drawn, st.scene, (c.a, c.b)))
    return out


def drawn_entity_flags() -> dict[str, list[str]]:
    """the entity flags the map draws with, and the drawers and alias models that have each"""
    out: dict[str, list[str]] = {}
    for name, flags in [(n, d.flags) for n, d in DRAWERS.items()] + [(n, m.flags) for n, m in ALIAS_MODELS.items()]:
        for flag in flags:
            out.setdefault(flag, []).append(name)
    return out
