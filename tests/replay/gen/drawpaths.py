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

import functools
import math
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field, replace
from typing import Literal

from gen.bsp import (
    SURF_ALPHA,
    SURF_BAKED_LIGHT,
    SURF_FLOWING,
    SURF_REFLECT_FAKE,
    SURF_REFLECT_STRONG,
    SURF_REFLECT_WEAK,
    SURF_SKY,
    SURF_SPECULAR,
    SURF_TRANS33,
    SURF_TRANS66,
    SURF_WARP,
)
from gen.formats import Vec
from scenes import TILE, DifferPair, Rect, SamePair
from scenes.common import BELOW_CAPTION, CAPTION_HEIGHT, NO_FOG, RF2_DIR_LIGHTS, RF2_SURF_ALPHA, RF_GLOW, RF_TRANSLUCENT

MAP = "gen_kinds"  # the wall of panels, the board and the alias models' floor patch
MAP_OVERLAY = "gen_kinds_ovl"  # the same map with an overlay piece below the panels

# the entity flags the map draws with: name -> (bit, the entity field that holds it)
ENTITY_FLAGS: dict[str, tuple[int, str]] = {
    "RF_TRANSLUCENT": (RF_TRANSLUCENT, "flags"),
    "RF_GLOW": (RF_GLOW, "flags"),
    "RF2_SURF_ALPHA": (RF2_SURF_ALPHA, "renderfx2"),
    "RF2_DIR_LIGHTS": (RF2_DIR_LIGHTS, "renderfx2"),
}

WIDTH, HEIGHT = 640, 480
MIN_TILES = 2  # a region holds at least this many whole tiles across and down
SHRINK = 4  # a region is its panel's rectangle on the screen less this many pixels each side
MARGIN = 8  # a panel's rectangle on the screen is its 2 x 2 tiles and this many pixels each side
COLS, ROWS = 6, 4  # the panel grid: each panel on 2 x 2 tiles, with a tile between panels
GRID_COL, GRID_ROW = 2, 1  # the tile column and row of the top left panel's first tile
DEPTH = 320  # the panels' distance from the eye: a unit is a pixel there (90 degrees across 640 pixels)
BACKING = 416  # the backing wall's distance from the eye, far enough that a panel's dynamic light does not reach it
EYE_Z = 320  # the eye's height for the wall and the board
DLIGHT_FRONT, DLIGHT_RADIUS = 24, 120.0  # a panel's dynamic light: its distance in front of the panel, its radius


@dataclass(frozen=True)
class Kind:
    """a surface kind of the wall"""

    flags: int  # its texinfo flags
    texture: str  # what kindwall.py draws its texture as
    props: str = ""  # its texture's .props text
    styles: tuple[int, ...] = (0,)  # its lightmap's styles
    # "": one picture; "moves": its two pictures follow the frame; "first": two pictures, and it keeps the first
    chain: Literal["", "moves", "first"] = ""
    takes_dlight: bool = True  # a dynamic light changes it (with two texture units)
    moves_with_time: bool = False  # the time changes it (warped faces)

    @property
    def animated(self) -> bool:
        return bool(self.chain)

    @property
    def styled(self) -> bool:
        return 1 in self.styles

    @property
    def see_through(self) -> bool:
        """with one texture unit it is drawn in the translucent pass (fences too), where it takes no dynamic light"""
        return bool(self.flags & (SURF_ALPHA | SURF_TRANS33 | SURF_TRANS66)) or "blend" in self.props


# the map's texinfo flags that ref_gl/gl_model.h defines rather than game/q_shared.h; the renderer's own face flags
# there share q_shared.h's values, so the check matches flags by name
RENDERER_TEXINFO_FLAGS = ("SURF_BAKED_LIGHT",)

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
    "warp": Kind(SURF_WARP, WATER, styles=(), takes_dlight=False, moves_with_time=True),
    "warp_trans33": Kind(SURF_WARP | SURF_TRANS33, WATER, styles=(), takes_dlight=False, moves_with_time=True),
    # SURF_FLOWING scrolls warped faces only: a lightmapped face with it is drawn still (issue #651)
    "flowing": Kind(SURF_FLOWING, "plain"),
    "warp_flowing": Kind(SURF_WARP | SURF_FLOWING, WATER, styles=(), takes_dlight=False, moves_with_time=True),
    "sky": Kind(SURF_SKY, "sky", styles=(), takes_dlight=False),
    # with gl_specular on, a specular face takes no dynamic light
    "specular": Kind(SURF_SPECULAR, "plain", takes_dlight=False),
    "reflect_weak": Kind(SURF_REFLECT_WEAK, "plain"),
    "reflect_strong": Kind(SURF_REFLECT_STRONG, "plain"),
    "reflect_fake": Kind(SURF_REFLECT_FAKE, "plain"),
    # animated: two pictures of distinct colours; Quake II's translucent faces keep their first picture
    "lightmapped_anim": Kind(0, "plain", chain="moves"),
    "fence_anim": Kind(SURF_ALPHA, "fence", chain="moves"),
    "fence_border_anim": Kind(SURF_ALPHA, "fence_border", chain="moves"),
    "trans33_anim": Kind(SURF_TRANS33, GLASS, chain="first"),
    "trans66_anim": Kind(SURF_TRANS66, GLASS, chain="first"),
    "warp_anim": Kind(SURF_WARP, WATER, styles=(), chain="moves", takes_dlight=False, moves_with_time=True),
    "flowing_anim": Kind(SURF_FLOWING, "plain", chain="moves"),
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
    """one alias model of the alias drawer"""

    model: str
    flags: tuple[str, ...] = ()  # its entity flags (ENTITY_FLAGS)
    alpha: float = 0.0
    yaw: float = 0
    lerp: bool = False  # goes from frame 0 to frame 1 with the shot's backlerp
    cell: tuple[int, int] = (0, 0)  # column, row from the top of the 2 x 2 grid
    front: float = -12  # y of its face towards the eye, in its own units
    span: tuple[float, float, float, float] = (-12, 12, 0, 24)  # that face's x0, x1, z0, z1 over its frames


ALIAS_MODELS: dict[str, AliasModel] = {
    "alias_translucent": AliasModel("models/gen/box.md2", ("RF_TRANSLUCENT",), 0.5, cell=(0, 0)),
    "alias_alpha": AliasModel("models/gen/alphapair.md2", yaw=90, cell=(0, 1), front=-20),
    "alias_opaque": AliasModel("models/gen/box.md2", cell=(1, 0)),
    "alias_lerp": AliasModel("models/gen/box.md2", lerp=True, cell=(1, 1), span=(-12, 12, 0, 27)),
}
ALIAS_FRONT = 64  # the models' faces towards the eye are this far from it
ALIAS_COLUMN_STEP = 40  # the distance between the grid's two columns, in units
ALIAS_TOP_ROW_Z = 40  # the top row floats this high; R_LightPoint takes both rows' light from the patch under them
STYLED_PATCH = ((-48, -168, 0), (48, -80, 0))  # the floor patch under the models, light styles 0 and 1


def alias_origin(name: str) -> Vec:
    m, v = ALIAS_MODELS[name], VIEWS["alias"]
    x = (m.cell[0] - 0.5) * ALIAS_COLUMN_STEP
    return (x, v.org[1] + ALIAS_FRONT - m.front, ALIAS_TOP_ROW_Z * (1 - m.cell[1]))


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


OVERLAY_RECT: Rect = (2 * TILE, 12 * TILE + MARGIN, 18 * TILE, HEIGHT + 2 * TILE)  # below the panels, past the bottom
OVERLAY_DEPTH = BACKING - 4  # the overlay piece is just in front of the backing wall
OVERLAY_SURFACES = 2  # one rectangle, two triangles, each an overlay surface of its own


# the kinds whose picture on the board is not defined, so the board has no panel of them; why, as the table shows it
BOARD_UNDEFINED = {
    "sky": "undefined: a sky face on a brush entity is drawn with whatever is left on the dynamic lightmap page "
    "(issue #658)",
}


def panels() -> list[Panel]:
    """every kind on the wall (the world) and on the board (inline model *1, but BOARD_UNDEFINED), each at its grid
    place"""
    out = []
    for surface, view in (("wall", VIEWS["world"]), ("board", VIEWS["board"])):
        for k, name in enumerate(KINDS):
            if surface == "board" and name in BOARD_UNDEFINED:
                continue
            x0, y0, x1, y1 = grid_rect(k)
            corners = tuple(unproject(view, x, y, DEPTH) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)))
            centre = unproject(view, (x0 + x1) / 2, (y0 + y1) / 2, DEPTH)
            out.append(Panel(name, surface, (corners[0], corners[1], corners[2], corners[3]), centre))
    return out


def tile_counts(r: Rect) -> tuple[int, int]:
    """how many whole tiles the rectangle holds across and down"""
    x0, y0, x1, y1 = r
    return max(0, x1 // TILE - -(-x0 // TILE)), max(0, (y1 // TILE) - -(-y0 // TILE))


def shrink(r: Rect) -> Rect:
    """the region of a rectangle on the screen: SHRINK pixels in from each side, inside the frame"""
    x0, y0, x1, y1 = r
    return max(0, x0 + SHRINK), max(0, y0 + SHRINK), min(WIDTH, x1 - SHRINK), min(HEIGHT, y1 - SHRINK)


@functools.cache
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
        msg = "the rows of still and animated panels read the same from the bottom: a tile row order mistake would pass"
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
        if min(tile_counts(region)) < MIN_TILES:
            msg = f"{view}: {name}'s region {region} holds fewer than 2 x 2 whole tiles"
            raise ValueError(msg)
        if region[1] < CAPTION_HEIGHT:
            msg = f"{view}: {name}'s region {region} meets the caption's band"
            raise ValueError(msg)
    return out


def region(view: str, name: str) -> Rect:
    return shrink(layout(view)[name])


def dlights(view: str) -> list[tuple[Vec, Vec, float]]:
    """the shot's dynamic lights (origin, colour, radius): one in front of each panel of the view, lighting that panel
    only; for the alias view one in front of the models"""
    v = VIEWS[view]
    fwd, _ = basis(v)
    if v.surface == "alias":
        # at the opaque model's origin, where the renderer takes a light as the model's own (a weapon's flash);
        # bright enough to take the model's light past 1
        return [(alias_origin("alias_opaque"), (1, 0.6, 0.3), 300.0)]
    return [
        (tuple(p.centre[k] - DLIGHT_FRONT * fwd[k] for k in range(3)), (1, 0.9, 0.7), DLIGHT_RADIUS)
        for p in panels()
        if p.surface == v.surface
    ]


# ---- the settings and their shots ----


@dataclass(frozen=True)
class Toggle:
    """one more shot after a drawer's last: the same with a cvar at another value, which must differ from it"""

    drawer: str
    cvar: str
    value: str
    region: str | None = None  # where it must differ (a name of the view's layout); None: below the caption
    issue: str = ""  # a known failure's public issue: the shot is known to equal the one before


@dataclass(frozen=True)
class SwitchShot:
    """a picture cvar's shot in drawpaths_switches: the cvar's value, the base it is played on (SWITCH_BASES), the
    region it must change (a name of the base's view's layout; None: below the caption), a known failure's issue"""

    value: str
    base: str
    region: str | None = None
    issue: str = ""


@dataclass(frozen=True)
class FlagRole:
    """why a flag the renderer reads needs no panel or drawer"""

    role: str
    effect: str  # what the flag does
    scene: str  # the scene that draws it, or "" when none does


@dataclass(frozen=True)
class SettingProof:
    """what shows that a setting acted in its scene"""

    logs: tuple[str, ...] = ()  # lines its log must hold
    counts: tuple[tuple[str, int], ...] = ()  # frame-trace counters of its first saved world frame
    toggle: str = ""  # the cvar of one of its toggles


@dataclass(frozen=True)
class Setting:
    """one factor changed against the defaults, and its scene"""

    scene: str
    cvars: Mapping[str, str] = field(default_factory=dict)  # what the scene sets (gen/drawcvars.py has the defaults)
    restart: bool = False  # the cvars need a renderer restart
    fog: str = NO_FOG  # SetEnvironmentMap's arguments
    map: str = MAP
    drawers: tuple[str, ...] = tuple(DRAWERS)  # the drawers it is played with
    toggles: tuple[Toggle, ...] = ()
    proof: SettingProof = SettingProof()
    no_dlights: str = ""  # why its shots leave out the dynamic lights ("" when they do not)
    left_out: str = ""  # why it is not played with the drawers it leaves out


SETTINGS: dict[str, Setting] = {
    "defaults": Setting(
        "drawpaths_defaults",
        # gl_lightmap draws every brush entity with its lightmaps alone, as it draws the world
        toggles=(
            Toggle("entity", "gl_lightmap", "1", "lightmapped"),
            Toggle("entity_translucent", "gl_lightmap", "1", "lightmapped"),
            Toggle("entity_surf_alpha", "gl_lightmap", "1", "lightmapped"),
        ),
    ),
    "fog": Setting(
        "drawpaths_fog",
        fog="0.004 0.5,0.45,0.4 0 0,0,0",
        toggles=(Toggle("world", "gl_fog", "0"),),
        proof=SettingProof(toggle="gl_fog"),
    ),
    "nomt": Setting(
        "drawpaths_nomt",
        {"gl_ext_multitexture": "0"},
        restart=True,
        drawers=("world", "entity", "entity_translucent"),
        left_out="an RF2_SURF_ALPHA board takes the plain and translucent boards' single-texture branch; alias models "
        "do not draw through the texture units the setting changes",
        # the cvars that act through the separate lightmap pass, or only in R_RenderBrushPoly: with one texture unit
        # they change the frame (with two, gl_reflections and gl_showtris do not: issues #648 and #649)
        toggles=(
            Toggle("world", "r_fullbright", "1"),
            Toggle("world", "gl_saturatelighting", "1"),
            Toggle("world", "gl_showtris", "1"),
            Toggle("world", "gl_reflections", "0", "reflect_fake"),
            Toggle("entity_translucent", "r_alphalightmaps", "0"),
            # gl_lightmap draws a brush entity with its lightmaps alone, as it does with two units
            Toggle("entity", "gl_lightmap", "1", "lightmapped"),
            Toggle("entity_translucent", "gl_lightmap", "1", "lightmapped"),
        ),
        proof=SettingProof(logs=("...ignoring GL_ARB_multitexture",)),
    ),
    "worldshader": Setting(
        "drawpaths_worldshader",
        {"r_worldshader": "1"},
        drawers=("world", "entity"),
        left_out="the world shader takes no translucent or RF2_SURF_ALPHA brush entity, and no alias model",
        proof=SettingProof(logs=("world lighting: shader path",)),
    ),
    "overlay": Setting(
        "drawpaths_overlay",
        map=MAP_OVERLAY,
        drawers=("world",),
        toggles=(Toggle("world", "r_overlay_relief", "0", "overlay"),),
        proof=SettingProof(counts=(("overlay", OVERLAY_SURFACES),), toggle="r_overlay_relief"),
        left_out="the overlay is the world's: the board and the models are drawn as at the defaults",
    ),
    "bloom": Setting(
        "drawpaths_bloom",
        # r_post 1: post-processing when an effect needs it (0, the default, never); r_bloom 2: on every map (1 only
        # where the map's overlay asks for it)
        {"r_post": "1", "r_bloom": "2"},
        drawers=("world",),
        toggles=(Toggle("world", "r_bloom", "0"),),
        proof=SettingProof(toggle="r_bloom"),
        no_dlights="a lit panel's glow spreads over its unlit neighbours",
        left_out="bloom acts on the finished frame, whatever drew it: the world's frame shows it",
    ),
}

# what more a frame can draw, for drawpaths_switches (kindwall_scene.py draws it): "glow", the alias models with
# RF_GLOW and RF2_DIR_LIGHTS; "screen", the view's blend over the frame and a picture drawn over it
Extra = Literal["glow", "screen"]


@dataclass(frozen=True)
class ShotState:
    """one frame of a drawpaths scene"""

    drawer: str
    time: float
    frame: int = 0  # the board's
    style: float = 1.0  # light style 1's level
    dlight: bool = False  # the dynamic lights (dlights()) are on
    backlerp: float = 1.0  # the lerping alias model's
    cvars: tuple[tuple[str, str], ...] = ()  # those that differ from the defaults
    restart: bool = False  # the renderer restarts before it, with its cvars
    warm: bool = False  # a warm-up: not saved
    extras: tuple[Extra, ...] = ()  # what more it draws
    setting: str = ""  # the setting whose scene it is in (KNOWN names settings)
    caption: str = ""
    toggle: Toggle | None = None  # the toggle this shot is
    control: bool = False  # the shot before the toggles, played again after them; it must equal that shot


def world_frame(time: float) -> int:
    """the frame the world's animated textures follow: twice the time in seconds"""
    return int(time * 2)


STYLE_DOWN = 0.3  # light style 1 when a shot changes it
FIRST_TIME, DRAWER_GAP = 10.1, 2  # the first drawer's time (the world's frame is even there), and the next ones' gap


def drawer_shots(
    drawer: str, start: float, cvars: tuple[tuple[str, str], ...], *, with_dlights: bool
) -> list[ShotState]:
    """a drawer's shots from the time start: a warm-up (a map's first frame draws every face at once), then one change
    at a time: the animation's frame, the time, light style 1, the dynamic lights (the alias models: the lerp, then
    the style)"""
    b = ShotState(drawer, start, cvars=cvars)
    later, held = round(start + 0.5, 3), round(start + 0.25, 3)
    if drawer == "world":
        steps = [
            (b, "world frame even"),
            (replace(b, time=later), "world frame odd: opaque chains move, translucent keep the first"),
            (replace(b, time=later, style=STYLE_DOWN), "light style 1 down"),
            (replace(b, time=later, style=STYLE_DOWN, dlight=True), "a dynamic light on each panel"),
        ]
    elif drawer == "entity":
        steps = [
            (b, "board frame 0"),
            (replace(b, frame=1), "board frame 1, time held: opaque chains move"),
            (replace(b, frame=1, time=held), "time on: warp moves"),
            (replace(b, frame=1, time=held, style=STYLE_DOWN), "light style 1 down"),
            (replace(b, frame=1, time=held, style=STYLE_DOWN, dlight=True), "a dynamic light on each panel"),
        ]
    elif drawer == "alias":
        later = round(start + 0.1, 3)
        steps = [
            (b, "models: the lerping one at frame 0"),
            (replace(b, time=later, backlerp=0.0), "the lerping model at frame 1"),
            (replace(b, time=later, backlerp=0.0, style=STYLE_DOWN), "light style 1 down under the models"),
        ]
    else:
        steps = [(b, "frame 0"), (replace(b, frame=1), "frame 1")]
    if not with_dlights:
        steps = [(s, text) for s, text in steps if not s.dlight]
    first = replace(steps[0][0], warm=True, caption="warm-up")
    return [first] + [replace(s, caption=f"{drawer}: {text}") for s, text in steps]


def plan(setting: str) -> list[ShotState]:
    """the shots of a setting's scene: its drawers in turn, from FIRST_TIME DRAWER_GAP seconds apart, each drawer's
    toggles after its last shot"""
    st = SETTINGS[setting]
    cvars = tuple(sorted(st.cvars.items()))
    out: list[ShotState] = []
    for k, drawer in enumerate(st.drawers):
        shots = [
            replace(s, setting=setting)
            for s in drawer_shots(drawer, FIRST_TIME + DRAWER_GAP * k, cvars, with_dlights=not st.no_dlights)
        ]
        if k == 0 and st.restart:
            shots[0] = replace(shots[0], restart=True)
        last = shots[-1]
        for t in st.toggles:
            if t.drawer == drawer:
                toggled = tuple(sorted({**st.cvars, t.cvar: t.value}.items()))
                caption = f"{last.caption}; {t.cvar} {t.value}"
                shots.append(replace(last, cvars=toggled, caption=caption, toggle=t))
        out += shots
    return out


@dataclass(frozen=True)
class SwitchBase:
    """a shot that drawpaths_switches compares some of its switches' shots with"""

    drawer: str
    cvars: tuple[tuple[str, str], ...] = ()  # set for it and its switches (the bloom parameters need bloom on)
    dlight: bool = True  # the dynamic lights on (some switches act only on a lit face)
    extras: tuple[Extra, ...] = ()  # what more it draws


SWITCH_BASES: dict[str, SwitchBase] = {
    "world": SwitchBase("world"),
    # a switch that leaves pixels undrawn shows the clear colour; the 2D picture keeps the frame from being one colour
    "world_clear": SwitchBase("world", (("gl_clear", "1"),), extras=("screen",)),
    "world_bloom": SwitchBase("world", (("r_bloom", "2"), ("r_post", "1")), dlight=False),
    "alias": SwitchBase("alias", dlight=False),
    "alias_lit": SwitchBase("alias", extras=("glow",)),
    "screen": SwitchBase("world", dlight=False, extras=("screen",)),
}


def switch_plan(rows: Mapping[str, SwitchShot]) -> list[ShotState]:
    """the shots of drawpaths_switches: per base of SWITCH_BASES that rows (cvar -> its shot) use, a warm-up and the
    base's shot, one shot per cvar of that base, each set alone and compared with the base's shot, and the base's shot
    again, which must equal it (the base is steady and no switch stays on)"""
    out: list[ShotState] = []
    used = [name for name in SWITCH_BASES if any(r.base == name for r in rows.values())]
    for k, name in enumerate(used):
        sb = SWITCH_BASES[name]
        base = ShotState(sb.drawer, FIRST_TIME + DRAWER_GAP * k, dlight=sb.dlight, cvars=sb.cvars, extras=sb.extras)
        out += [replace(base, warm=True, caption="warm-up"), replace(base, caption=f"{name}: the base")]
        for cvar, shot in rows.items():
            if shot.base == name:
                cvars = tuple(sorted({**dict(sb.cvars), cvar: shot.value}.items()))
                toggle = Toggle(sb.drawer, cvar, shot.value, shot.region, shot.issue)
                out.append(replace(base, cvars=cvars, caption=f"{name}: {cvar} {shot.value}", toggle=toggle))
        out.append(replace(base, caption=f"{name}: the base", control=True))
    return out


# ---- what each pair of shots must show ----

UNFILED = "#?"  # an issue mark not filed yet: the draw-path check fails on it


@dataclass(frozen=True)
class Known:
    """a failure with an open issue: the checks it names must still fail (their pair stays equal) until it is fixed"""

    issue: str
    subjects: tuple[str, ...]
    changes: tuple[str, ...]  # what changed between the pair ("chain", "time", ...)
    drawers: tuple[str, ...] = tuple(DRAWERS)
    settings: tuple[str, ...] = tuple(SETTINGS)


KNOWN: tuple[Known, ...] = ()


def known_issue(q: ShotState, subject: str, what: Sequence[str]) -> str:
    """the issue of the known failure that names this check of shot q ("" when none does)"""
    for k in KNOWN:
        if q.setting in k.settings and q.drawer in k.drawers and subject in k.subjects and set(what) & set(k.changes):
            return k.issue
    return ""


@dataclass(frozen=True)
class Check:
    """one panel, model or region of a pair of shots: what changed between them, and whether it must differ, or why
    the pair proves nothing about it (no assertion)"""

    subject: str
    drawer: str
    change: str  # "chain", "time", "style", "dlight", "lerp" or the toggled cvar
    a: int
    b: int
    rect: Rect
    differ: bool  # meaningless when drawn is set
    issue: str = ""  # a known failure's public issue: the pair is still equal
    drawn: str = ""  # why the pair proves nothing about it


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


def kind_changes(kind: Kind, change: str, cvars: tuple[tuple[str, str], ...]) -> bool:
    """whether that change alters the kind's picture with those cvars set"""
    if change == "dlight":
        one_unit = ("gl_ext_multitexture", "0") in cvars
        return kind.takes_dlight and not (one_unit and kind.see_through)
    return {"chain": kind.chain == "moves", "time": kind.moves_with_time, "style": kind.styled}.get(change, False)


def pair_checks(p: ShotState, q: ShotState, a: int, b: int) -> list[Check]:
    """the checks of two consecutive shots of a drawer: each panel or model must differ when what changed alters it
    and stay the same when nothing that changed does"""
    out: list[Check] = []
    what = changes(p, q)
    change = "+".join(what)
    view = DRAWERS[q.drawer].view
    for subject in layout(view):
        if subject == "overlay" or (VIEWS[view].surface == "board" and subject in BOARD_UNDEFINED):
            continue
        rect = region(view, subject)
        if subject in ALIAS_MODELS:
            moves = ("lerp" in what and ALIAS_MODELS[subject].lerp) or "style" in what
            out.append(Check(subject, q.drawer, change, a, b, rect, differ=moves))
            continue
        kind = KINDS[subject]
        if "chain" in what and "time" in what and kind.animated and kind.moves_with_time:
            why = "the time moves the face whatever its chain does; the chain is asserted on the board"
            out.append(Check(subject, q.drawer, change, a, b, rect, differ=True, drawn=why))
        else:
            moving = any(kind_changes(kind, c, q.cvars) for c in what)
            issue = known_issue(q, subject, what) if moving else ""
            out.append(Check(subject, q.drawer, change, a, b, rect, differ=moving, issue=issue))
    return out


def checks(shots: Sequence[ShotState]) -> list[Check]:
    """the checks of every pair of consecutive saved shots of a drawer; a toggle shot is compared with the drawer's
    last shot that is not one, and must differ, and a control shot must equal it. Shot numbers count every frame,
    warm-ups included"""
    out: list[Check] = []
    base = 0  # the number of the drawer's last saved shot that is not a toggle
    for n in range(1, len(shots)):
        p, q = shots[n - 1], shots[n]
        a, b = n, n + 1
        if q.warm or p.warm or p.drawer != q.drawer:
            continue
        if not (p.toggle or p.control):
            base = a
        if q.toggle:
            t = q.toggle
            rect = region(DRAWERS[q.drawer].view, t.region) if t.region else BELOW_CAPTION
            out.append(Check(t.region or "frame", q.drawer, t.cvar, base, b, rect, differ=True, issue=t.issue))
        elif q.control:
            out.append(Check("frame", q.drawer, "control", base, b, BELOW_CAPTION, differ=False))
        else:
            out += pair_checks(p, q, a, b)
    return out


def assertions(shots: Sequence[ShotState]) -> tuple[list[DifferPair], list[SamePair]]:
    """the scene's differ= and same= from its shots; a check marked drawn gives neither"""
    differ: list[DifferPair] = []
    same: list[SamePair] = []
    for c in checks(shots):
        if c.drawn:
            continue
        if c.issue:
            differ.append((c.a, c.b, c.rect, c.issue))
        elif c.differ:
            differ.append((c.a, c.b, c.rect))
        else:
            same.append((c.a, c.b, c.rect))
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

# surface flags the renderer reads that are not a kind's: (role, what they do, the scene that draws them or "")
FLAG_ROLES: dict[str, FlagRole] = {
    "SURF_LIGHT": FlagRole("paint", "light paint skips the faces that give light", "state_lightpaint_floor"),
    "SURF_METAL": FlagRole(
        "load", "gl_test_specular makes metal faces specular when a map loads; no scene loads a map with it set", ""
    ),
    "SURF_PLANEBACK": FlagRole("internal", "the side of its plane a face is on", "drawpaths_defaults"),
    "SURF_DRAWSKY": FlagRole("internal", "a sky face (the sky kind)", "drawpaths_defaults"),
    "SURF_DRAWTURB": FlagRole("internal", "a warped face (the warp kinds)", "drawpaths_defaults"),
    "SURF_CLAMP_T": FlagRole("internal", "a fence fitted to one tile of its texture", "view_fences"),
    "SURF_RECACHE": FlagRole(
        "internal", "a lightmap rebuilt once after light paint or an overlay", "state_lightpaint_floor"
    ),
    "SURF_UNLIT": FlagRole("internal", "a translucent face without light data", "view_map_without_lighting"),
    "SURF_HIDDEN_DIAG": FlagRole("internal", "the r_hidefaces diagnostic", "drawpaths_switches"),
    "SURF_HIDDEN_OVL": FlagRole("internal", "a face the map overlay replaces", "overlay_basic"),
    "SURF_OVERLAY": FlagRole("internal", "a map overlay's triangle", "drawpaths_overlay"),
    "SURF_OVL_GPU": FlagRole("internal", "an overlay triangle too large for the CPU lightmap", "world_overlay_129"),
}

# entity flags the renderer reads that are not a drawer's: (role, what they do, the scene that draws them or "")
ENTITY_FLAG_ROLES: dict[str, FlagRole] = {
    "RF_MINLIGHT": FlagRole(
        "model", "a model never darker than a minimum light", "ent_translucent_fullbright_minlight"
    ),
    "RF_FULLBRIGHT": FlagRole("model", "a model at full light", "ent_translucent_fullbright_minlight"),
    "RF_GLOW": FlagRole("model", "a model's light pulses", "ent_translucent_fullbright_minlight"),
    "RF_DIMLIGHT": FlagRole("model", "a model at a dim light", "ent_renderfx_alone"),
    "RF_WEAPONMODEL": FlagRole("model", "the view weapon", "ent_weapon_depthhack_gunfov"),
    "RF_DEPTHHACK": FlagRole("model", "the view weapon's depth range", "ent_weapon_depthhack_gunfov"),
    "RF_SHELL_RED": FlagRole("model", "a shell round a model", "ent_shells"),
    "RF_SHELL_GREEN": FlagRole("model", "a shell round a model", "ent_shells"),
    "RF_SHELL_BLUE": FlagRole("model", "a shell round a model", "ent_shells"),
    "RF_BEAM": FlagRole("beam", "a beam, not a model", "ent_beam"),
    "RF2_TRAIL_BEAM": FlagRole("beam", "a rail trail's beam", "ent_rail_trail"),
    "RF2_TRAIL_FLARE": FlagRole("beam", "a rail trail's flare", "ent_rail_trail"),
    "RF2_DIR_LIGHTS": FlagRole("model", "directional model lighting", "ent_model_dlights"),
    "RF2_MODULUS_FRAME": FlagRole("model", "frames past the last wrap", "ent_renderfx_alone"),
    "RF2_PASSALPHA": FlagRole("model", "the entity's alpha passed to the model", "ent_renderfx_alone"),
    "RF2_PASSLIGHT": FlagRole("model", "the entity's light level passed to the model", "ent_renderfx_alone"),
    "RF2_8": FlagRole("model", "a model drawn at its frame without the lerp", "ent_renderfx_alone"),
    "RF_REFL_MAP": FlagRole("internal", "set by the renderer on a model it draws with a reflection map", ""),
    "RF_FACING": FlagRole("sprite", "a sprite turned by the entity's angles; no scene draws it", ""),
    "RF_FACINGUP": FlagRole("sprite", "a sprite with the entity's up; no scene draws it", ""),
    "RF_FRAMELERP": FlagRole("model", "no extra lighting rules for the model; no scene draws it", ""),
    "RF_VIEWERMODEL": FlagRole(
        "model", "no extra lighting rules for the model (drawn only in mirrors); no scene draws it", ""
    ),
    "RF2_NOSHADOW": FlagRole("model", "a model that casts no shadow; no scene draws it", ""),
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
    ("gl_model.c", "R_RegisterModel"): "registration: keeps the model's pictures, every one of each chain",
    ("gl_rovl.c", "OVL_BuildSurfaces"): "load time: an overlay triangle shares a hidden face's lightmap",
    ("gl_rovl.c", "OVL_MatRef"): "load time: an overlay material takes the flags of a map texture of its picture",
    ("gl_rovl.c", "OVL_TriHost"): "load time: an overlay triangle's texture scale from its host face",
    ("gl_rovl.c", "OVL_ShotLine"): "diagnostic: names the picture in the r_shot log",
}

# what the map leaves to another scene: what -> (where, the scene's name)
OTHER_SCENES: dict[str, tuple[str, str]] = {
    "EF_ANIM_ALL / EF_ANIM_ALLFAST: an entity's frame from the time": ("tests/host/clscenes.py", "entity_effects"),
    "an animated fence door of the original two rooms": ("tests/replay/scenes", "view_fences_animated"),
    "lit translucent faces of the original two rooms": ("tests/replay/scenes", "view_translucent_lit"),
}


@dataclass(frozen=True)
class Cell:
    subject: str
    drawer: str
    setting: str
    change: str
    status: str  # "asserted", "known" (a failure with an open issue), "drawn" or "n/a"
    reason: str  # why it is drawn only or n/a, or the known failure's issue
    scene: str
    shots: tuple[int, int]


def cells() -> list[Cell]:
    """every (subject, drawer, setting, change) of the map with its status"""
    out: list[Cell] = []
    for name, st in SETTINGS.items():
        for c in checks(plan(name)):
            status = "known" if c.issue else "drawn" if c.drawn else "asserted"
            out.append(Cell(c.subject, c.drawer, name, c.change, status, c.issue or c.drawn, st.scene, (c.a, c.b)))
    for name, st in SETTINGS.items():
        out += [Cell("*", d, name, "*", "n/a", st.left_out, st.scene, (0, 0)) for d in DRAWERS if d not in st.drawers]
        boards = [d for d in st.drawers if VIEWS[DRAWERS[d].view].surface == "board"]
        out += [
            Cell(k, d, name, "*", "n/a", why, st.scene, (0, 0)) for d in boards for k, why in BOARD_UNDEFINED.items()
        ]
        if st.no_dlights:
            out += [Cell("*", d, name, "dlight", "n/a", st.no_dlights, st.scene, (0, 0)) for d in st.drawers]
    return out


def drawn_entity_flags() -> set[str]:
    """the entity flags the map's drawers and alias models draw with"""
    return {f for d in DRAWERS.values() for f in d.flags} | {f for m in ALIAS_MODELS.values() for f in m.flags}
