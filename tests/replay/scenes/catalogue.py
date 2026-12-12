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
"""catalogue.py: the synthetic scenes. Each scene is one function: what it sends, what it expects, and why.

Expectations:
  picture            the saved frames (SHOTS, world frame numbers) are compared with the scene's hash file
  survive            the scene plays to the end with exit 0; the picture is not compared
  refuse TEXT        TEXT appears in the renderer's console output (a documented refusal) and the scene goes on
  drop TEXT          the renderer stops a call with ERR_DROP whose text holds TEXT (recorded, so the host follows it)

The maps, models and pictures are the generated ones (gen/content.py).
"""

import hashlib
import math
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from typing import Literal

from gen.scene import RDF_UNDERWATER, AnimRequest, Entity, Scene, View

RF_MINLIGHT, RF_WEAPONMODEL, RF_FULLBRIGHT, RF_DEPTHHACK, RF_TRANSLUCENT, RF_BEAM, RF_GLOW = 1, 4, 8, 16, 32, 128, 512
RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE = 1024, 2048, 4096
RF2_DIR_LIGHTS = 1024

EYE: View = {"org": (40, 128, 56), "ang": (10, 0, 0)}  # room A, looking at the shared wall (doorway, window, room B)

Expect = str | tuple[str, str]
Shots = Sequence[int] | Literal["marked"]
Build = Callable[[Scene], None]


@dataclass(frozen=True)
class SceneSpec:
    name: str
    group: str
    expect: Expect
    shots: Shots
    caps: int
    build: Build
    doc: str


SCENES: list[SceneSpec] = []


def scene(group: str, expect: Expect, shots: Shots = (), caps: int = 1) -> Callable[[Build], Build]:
    """shots: world frame numbers (counted from 1 after each BeginRegistration), or "marked": the frames
    the scene marks (shot=True), counted over every EndFrame (kpreplay --count-all)"""

    def wrap(fn: Build) -> Build:
        marked = shots if isinstance(shots, str) else list(shots)
        SCENES.append(SceneSpec(fn.__name__, group, expect, marked, caps, fn, (fn.__doc__ or "").strip()))
        return fn

    return wrap


def room(
    s: Scene, mapname: str = "gen_rooms", models: Sequence[str] = (), pics: Sequence[str] = (), sky: str = "gen"
) -> tuple[list[str], list[str]]:
    s.begin(mapname)
    h = [s.model(m) for m in models]
    p = [s.pic(n) for n in pics]
    s.sky(sky)
    s.end()
    return h, p


def grid(
    model: str, n: int, *, x0: int = 120, y0: int = 24, step: int = 14, cols: int = 16, z: int = 0, scale: float = 0.0
) -> list[Entity]:
    return [
        {
            "model": model,
            "origin": (x0 + (k // cols) * step, y0 + (k % cols) * step, z),
            "angles": (0, (k * 23) % 360, 0),
            "frame": k % 4,
            "scale": scale,
        }
        for k in range(n)
    ]


# ---- limits ----


@scene("limits", "picture", [2])
def limits_entities_256(s: Scene) -> None:
    """256 entities (the engine's MAX_ENTITIES) in one frame: every one drawn, the list at its cap"""
    (box,), _ = room(s, models=["models/gen/box.md2"])
    for _ in range(2):
        s.frame(EYE, grid(box, 256, step=8, cols=24, scale=0.3))


@scene("limits", "survive")
def limits_entities_over_cap(s: Scene) -> None:
    """300 entities: more than the engine ever sends (MAX_ENTITIES 256); the renderer loops num_entities, so it
    must cope"""
    (box,), _ = room(s, models=["models/gen/box.md2"])
    for _ in range(2):
        s.frame(EYE, grid(box, 300, step=8, cols=24, scale=0.3))


@scene("limits", "picture", [2])
def limits_particles_4096(s: Scene) -> None:
    """4096 particles (MAX_PARTICLES), a cube of colour ramps"""
    room(s)
    ps = [
        ((120 + (k % 16) * 6, 80 + ((k // 16) % 16) * 6, 8 + (k // 256) * 6), (k * 7) % 255, 0.8) for k in range(4096)
    ]
    for _ in range(2):
        s.frame(EYE, particles=ps)


@scene("limits", "picture", [2])
def limits_dlights_32(s: Scene) -> None:
    """32 dynamic lights (MAX_DLIGHTS), in a ring on the floor and walls, around one model"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    dl = [
        (
            (128 + 90 * math.cos(k * 0.196), 128 + 90 * math.sin(k * 0.196), 16 + (k % 4) * 24),
            tuple(float(k % 3 == c) for c in range(3)),
            120.0,
        )
        for k in range(32)
    ]
    for _ in range(2):
        s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], dlights=dl)


@scene("limits", "picture", [3])
def limits_lists_full(s: Scene) -> None:
    """weather particles at 6000, light flares at 64, lightpaints at 32 (the engine's caps of the Kingpin lists); all
    light styles animated (values 0 and 2)"""
    room(s)
    wp = [
        ((40 + (k % 60) * 7, 8 + ((k // 60) % 100) * 2.4, 10 + (k * 37) % 110), 15 + (k % 4) * 16, 0.6)
        for k in range(6000)
    ]
    fl = [((128 + k * 2, 64 + (k % 8) * 16, 100), (1, 1, 1), 64.0) for k in range(64)]
    lp = [((32 + (k % 8) * 28, 32 + (k // 8) * 48, 0), 48.0) for k in range(32)]
    for n in range(3):
        styles = {k: ((2.0, 2.0, 2.0) if (k + n) % 2 else (0.0, 0.0, 0.0)) for k in range(256)}
        s.frame(EYE, weather=wp, flare_dlights=fl, lightpaints=lp, styles=styles)


# ---- entity paths ----


@scene("entity", "picture", [2])
def ent_translucent_fullbright_minlight(s: Scene) -> None:
    """translucent (alpha 0.5 and 0), full-bright, minimum-light and dim entities side by side"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    e: list[Entity] = [{"model": two, "origin": (180, 40 + 34 * k, 0), "angles": (0, 30, 0)} for k in range(5)]
    e[0].update({"flags": RF_TRANSLUCENT, "alpha": 0.5})
    e[1].update({"flags": RF_TRANSLUCENT, "alpha": 0.0})
    e[2].update({"flags": RF_FULLBRIGHT})
    e[3].update({"flags": RF_MINLIGHT})
    e[4].update({"flags": RF_GLOW})
    for _ in range(2):
        s.frame(EYE, e)


@scene("entity", "picture", [2])
def ent_shells(s: Scene) -> None:
    """each powerup shell colour and their sum on one model"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    fl = [RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE, RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE]
    e: list[Entity] = [
        {"model": two, "origin": (170, 50 + 45 * k, 0), "angles": (0, 45, 0), "flags": fl[k]} for k in range(4)
    ]
    for _ in range(2):
        s.frame(EYE, e)


@scene("entity", "picture", [2])
def ent_weapon_depthhack_gunfov(s: Scene) -> None:
    """a view weapon (weapon model, depth hack, minimum light) drawn with its own vertical fov (gun_fov_y 40 against
    73.7)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    gun: Entity = {
        "model": two,
        "origin": (EYE["org"][0] + 30, 120, 40),
        "angles": (0, 200, 0),
        "flags": RF_WEAPONMODEL | RF_DEPTHHACK | RF_MINLIGHT,
    }
    s.frame(EYE, [gun])
    s.frame(EYE, [gun], gun_fov_y=40.0)


@scene("entity", "picture", [2, 3])
def ent_lerp_scale(s: Scene) -> None:
    """frame interpolation (backlerp 0.5 between frames 0 and 4) and entity scale 0.5, 1, 2"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    for n in range(3):
        e: list[Entity] = [
            {
                "model": two,
                "origin": (180, 60 + 60 * k, 0),
                "frame": 4,
                "oldframe": 0,
                "backlerp": 0.5 * n,
                "scale": (0.5, 1.0, 2.0)[k],
            }
            for k in range(3)
        ]
        s.frame(EYE, e)


@scene("entity", "survive")
def ent_frames_out_of_range(s: Scene) -> None:
    """frame numbers past the last and negative, an oldframe far from frame, backlerp outside 0..1"""
    (two, box), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2"])
    e: list[Entity] = [
        {"model": two, "origin": (180, 60, 0), "frame": 8, "oldframe": 0},
        {"model": two, "origin": (180, 120, 0), "frame": -1, "oldframe": -5},
        {"model": box, "origin": (180, 180, 0), "frame": 1000, "oldframe": 3, "backlerp": 1.5},
        {"model": box, "origin": (150, 90, 0), "backlerp": -0.5},
    ]
    for _ in range(2):
        s.frame(EYE, e)


@scene("entity", "picture", [2])
def ent_beam(s: Scene) -> None:
    """beams as the engine sends them (RF_BEAM: no model, alpha 0.3, origin to oldorigin, frame as the diameter,
    skinnum as the palette colour): four rising beams across the room, diameters 4 and 16, two with RF_BEAM alone and
    two with RF_TRANSLUCENT too, in red, green, blue and yellow; and two that draw nothing, one of diameter 0 and one
    whose oldorigin is its origin"""
    room(s)
    beam: Entity = {"model": "0", "alpha": 0.3}
    flags = (RF_BEAM, RF_BEAM, RF_BEAM | RF_TRANSLUCENT, RF_BEAM | RF_TRANSLUCENT)
    e: list[Entity] = [
        {
            **beam,
            "flags": flags[k],
            "origin": (140, 56 + 40 * k, 8),
            "oldorigin": (200, 76 + 40 * k, 112),
            "frame": (4, 16)[k % 2],
            "skinnum": (0x0F, 0x9F, 0x6F, 0xDF)[k],
        }
        for k in range(4)
    ]
    e += [
        {**beam, "flags": RF_BEAM, "origin": (120, 40, 20), "oldorigin": (120, 216, 20), "frame": 0, "skinnum": 0x0F},
        {**beam, "flags": RF_BEAM, "origin": (120, 128, 40), "oldorigin": (120, 128, 40), "frame": 16, "skinnum": 0x9F},
    ]
    for _ in range(2):
        s.frame(EYE, e)


@scene("entity", "picture", [2])
def ent_parts_skins_lighting(s: Scene) -> None:
    """sub-object masks (invisible_objects), per-part skins (skinnum_parts), and directional model lighting with three
    lights"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.model_skin(two, "models/gen/twobox_b.tga")
    ml: Entity = {
        "renderfx2": RF2_DIR_LIGHTS,
        "num_dir_lights": 3,
        "light_indexes": (1, 2, 3),
        "light_vecs": (1, 0, 0, 0, 1, 0, 0, 0, 1),
        "light_colors": (1, 0.2, 0.2, 0.2, 1, 0.2, 0.2, 0.2, 1),
        "light_intensities": (1, 0.8, 0.6),
        "light_orgs": (200, 0, 60, 0, 200, 60, 200, 200, 100),
    }
    e: list[Entity] = [
        {"model": two, "origin": (180, 50, 0), "has_parts": 1, "invisible_objects": 2},
        {"model": two, "origin": (180, 110, 0), "has_parts": 1, "skinnum_parts": (1, 0, 0, 0, 0, 0, 0, 0)},
        {"model": two, "origin": (180, 170, 0), **ml},
    ]
    for _ in range(2):
        s.frame(EYE, e)


# ---- animation ----


@scene("animation", "picture", [2, 4])
def anim_requests(s: Scene) -> None:
    """the animation layer: ModelAnimDef gives anim.frames' declaration; each frame a two-sample request (idle and walk
    poses blended 50:50, then 25:75) on entity_t.anim = 1"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    for w in (0.5, 0.5, 0.25, 0.25):
        req: AnimRequest = {"samples": [(1.0, 0, 4, 1, w), (5.5, 4, 4, 1, 1 - w)]}
        s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "frame": 5, "oldframe": 1, "anim": 1}], anims=[req])


@scene("animation", "picture", [2])
def anim_rigid_layer(s: Scene) -> None:
    """a request with a rigid offset and angles (the layer the client evaluated) on one of two entities"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    for _ in range(2):
        reqs: list[AnimRequest] = [{"samples": [(4.0, 4, 4, 1, 1.0)], "offset": (0, 0, 8), "angles": (0, 25, 0)}]
        e: list[Entity] = [
            {"model": am, "origin": (180, 90, 0), "frame": 4, "anim": 1},
            {"model": am, "origin": (180, 170, 0), "frame": 4},
        ]
        s.frame(EYE, e, anims=reqs)


@scene("animation", "survive")
def anim_stale_and_bad_handles(s: Scene) -> None:
    """handles that point at no request: past the count, a handle left from the frame before with no SetEntityAnims
    this frame, and requests whose weights do not sum to 1"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    req: AnimRequest = {"samples": [(0.0, 0, 4, 1, 3.0), (5.0, 4, 4, 1, 2.0)]}
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 5}], anims=[req])
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 1}])
    s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "anim": 65535}], anims=[])


@scene("animation", "picture", [2], caps=0)
def anim_handles_without_caps(s: Scene) -> None:
    """a host that does not declare REFEX_HOST_ENTITY_ANIM: non-zero anim bytes must be ignored (the picture is the
    plain frame)"""
    (am,), _ = room(s, models=["models/gen/anim.mdx"])
    s.anim_def(am)
    for _ in range(2):
        s.frame(EYE, [{"model": am, "origin": (180, 128, 0), "frame": 5, "anim": 1}])


# ---- model formats ----


@scene("models", "picture", [2])
def models_mdx_md2_sprite(s: Scene) -> None:
    """an MDX with two sub-objects and two skins (skinnum 1), an MD2, and a sprite"""
    (two, box, spr), _ = room(s, models=["models/gen/twobox.mdx", "models/gen/box.md2", "sprites/gen_flare.sp2"])
    e: list[Entity] = [
        {"model": two, "origin": (180, 70, 0), "skinnum": 1, "frame": 2},
        {"model": box, "origin": (180, 130, 0), "frame": 1},
        {"model": spr, "origin": (180, 190, 48), "flags": RF_TRANSLUCENT, "alpha": 0.9},
    ]
    for _ in range(2):
        s.frame(EYE, e)


@scene("models", "picture", [2, 3])
def models_md3_replacement(s: Scene) -> None:
    """an MD3 replacement of an MDX (same frame count, a .frames range line): drawn in place of the original"""
    (m,), _ = room(s, models=["models/gen/md3box.mdx"])
    for n in range(3):
        e: Entity = {
            "model": m,
            "origin": (180, 128, 0),
            "frame": n,
            "oldframe": max(0, n - 1),
            "backlerp": 0.5 if n else 0,
        }
        s.frame(EYE, [e])


@scene("models", "picture", [2])
def models_gltf_replacement(s: Scene) -> None:
    """a static glTF replacement with an embedded PNG and a .props file (lighting = flat)"""
    (m,), _ = room(s, models=["models/gen/gltfbox.mdx"])
    for _ in range(2):
        s.frame(EYE, [{"model": m, "origin": (180, 128, 0), "angles": (0, 30, 0)}])


@scene("models", ("refuse", "replacement for models/gen/badgltf.mdx rejected"))
def models_gltf_refused(s: Scene) -> None:
    """a glTF replacement with a base colour factor above 1: refused for that documented reason; the original is
    drawn"""
    (m,), _ = room(s, models=["models/gen/badgltf.mdx"])
    for _ in range(2):
        s.frame(EYE, [{"model": m, "origin": (180, 128, 0)}])


@scene("models", "picture", [2, 3])
def models_inline_door_missing(s: Scene) -> None:
    """the map's inline model (*1, the door) moved and turned by its entity; a model that does not exist (registered
    as NULL, drawn as nothing)"""
    (door,), _ = room(s, models=["*1"])
    missing = s.missing_model("models/gen/nosuch.mdx")
    for n in range(3):
        e: list[Entity] = [
            {"model": door, "origin": (0, 40 * n, 0), "angles": (0, 10 * n, 0)},
            {"model": missing, "origin": (150, 128, 0)},
        ]
        s.frame(EYE, e)


# ---- view ----


@scene("view", "picture", [1, 2, 3])
def view_fov_extremes(s: Scene) -> None:
    """fields of view 10, 90 and 170 degrees"""
    room(s)
    for fov in (10.0, 90.0, 170.0):
        fy = math.degrees(2 * math.atan(math.tan(math.radians(fov) / 2) * 480 / 640))
        s.frame({**EYE, "fov_x": fov, "fov_y": fy})


@scene("view", "picture", [2])
def view_underwater_quarter(s: Scene) -> None:
    """the view inside room B's water (RDF_UNDERWATER), drawn into a quarter-screen viewport off the centre, with a
    full-screen blend, over a full-screen 2D background drawn first (see view_model_without_world)"""
    room(s, pics=["/pics/gen_back.tga"])
    view: View = {
        "org": (380, 128, 12),
        "ang": (-10, 180, 0),
        "x": 320,
        "y": 120,
        "w": 320,
        "h": 240,
        "fov_x": 90,
        "fov_y": 73.7397953,
        "blend": (0, 0.2, 0.4, 0.3),
    }
    for _ in range(2):
        s.frame(view, rdflags=RDF_UNDERWATER, extra_calls=['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"'])


@scene("view", "picture", "marked")
def view_model_without_world(s: Scene) -> None:
    """a model view with no world (RDF_NOWORLDMODEL: the player setup screen) over a full-screen 2D background drawn
    first (a frame that leaves pixels undrawn shows whatever the last swap left, which differs between platforms)"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"], pics=["/pics/gen_back.tga"])
    s.frame(EYE, [{"model": two, "origin": (EYE["org"][0] + 80, 128, 30), "angles": (0, 150, 0)}], shot=True)
    s.frame(
        {"org": (0, 0, 20), "ang": (0, 0, 0), "x": 160, "y": 120, "w": 320, "h": 240},
        [{"model": two, "origin": (80, 0, 0), "angles": (0, 150, 0)}],
        worldmodel=False,
        extra_calls=['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"'],
        twod=['DrawStretchPic 0 0 160 480 "/pics/gen_panel.tga"'],
        shot=True,
    )


@scene("view", "picture", [1, 2])
def view_areabits(s: Scene) -> None:
    """area visibility: only room A's area set (room B is not drawn through the doorway, which shows the full-screen 2D
    background drawn first), then no areabits (everything)"""
    room(s, pics=["/pics/gen_back.tga"])
    back = ['DrawStretchPic 0 0 640 480 "/pics/gen_back.tga"']
    s.frame(EYE, areabits="02" + "00" * 31, extra_calls=back)
    s.frame(EYE, areabits=None, extra_calls=back)


@scene("view", "survive")
def view_viewport_edges(s: Scene) -> None:
    """viewports at the screen's edges: the full screen, a 40x40 corner, 1x1"""
    room(s)
    s.frame({**EYE, "x": 0, "y": 0, "w": 640, "h": 480})
    s.frame({**EYE, "x": 600, "y": 440, "w": 40, "h": 40})
    s.frame({**EYE, "x": 0, "y": 0, "w": 1, "h": 1})


# ---- 2D ----


@scene("2d", "picture", [1])
def twod_every_call(s: Scene) -> None:
    """every retail 2D call once over a world frame: pictures (plain, alpha, stretched), fills, tile clear, the three
    fonts, the scoreboard font, a fade, a picture size query"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    calls = [
        'DrawGetPicSize "/pics/gen_panel.tga" -> 64 32',
        'DrawPic 8 8 "/pics/gen_panel.tga"',
        'DrawPicAlpha 80 8 "/pics/gen_icon.tga" 0.5',
        'DrawStretchPic 120 8 128 64 "/pics/gen_panel.tga"',
        'DrawStretchPicAlpha 260 8 64 64 "/pics/gen_icon.tga" 0.7',
        "DrawFill 340 8 40 40 79",
        "DrawFillRGBAlpha 390 8 40 40 0.2 0.8 0.3 0.6",
        'DrawTileClear 440 8 64 64 "/pics/gen_back.tga"',
    ]
    calls += [f"DrawChar {8 + (c % 32) * 8} {100 + (c // 32) * 10} {c}" for c in range(256)]
    calls += [f"DrawNewChar {8 + k * 8} 200 {65 + k}" for k in range(26)]
    calls += [f"DrawCharNote {8 + k * 8} 212 {97 + k}" for k in range(26)]
    calls += [f"DrawCharScoreboard {8 + k * 12} 230 {48 + k} 1,0.6,0.2 1.5 0.9" for k in range(10)]
    s.frame(EYE, twod=calls)
    s.frame(EYE, twod=["DrawFadeScreen", 'DrawPic 300 300 "gen_cross"'])


@scene("2d", "picture", [1, 2])
def twod_scale_and_colour(s: Scene) -> None:
    """Set2DScale 2 then the same pictures (half the virtual screen), DrawCharColor and DrawPicColor; the scale resets
    next frame"""
    room(s, pics=["/pics/gen_panel.tga", "/pics/gen_icon.tga"])
    body = [
        'DrawPic 8 8 "/pics/gen_panel.tga"',
        "DrawCharColor 8 60 65 1,0.2,0.2",
        "DrawCharColor 16 60 66 0.2,1,0.2",
        'DrawPicColor 40 40 "/pics/gen_icon.tga" 0.2,0.6,1,0.8',
        'DrawPicColor 80 40 "/pics/gen_panel.tga" 1,1,1,0.5',
    ]
    s.frame(EYE, twod=["Set2DScale 2", *body])
    s.frame(EYE, twod=body)


@scene("2d", "picture", [1])
def twod_stretchraw_palette(s: Scene) -> None:
    """a cinematic frame: DrawStretchRaw with a generated 256x256 image and palette (setting a palette clears the
    screen, as in 1999), then the palette reset in the next frame"""
    room(s)
    pal = "".join(f"{k:02x}{255 - k:02x}{(k * 3) % 256:02x}" for k in range(256))
    s.blob = bytes(((x ^ y) & 255) for y in range(256) for x in range(256))
    sha = hashlib.sha256(s.blob).hexdigest()
    s.frame(EYE, twod=["CinematicSetPalette " + pal, "DrawStretchRaw 64 48 512 384 256 256 blob=0 sha256=" + sha])
    s.frame(EYE, twod=["CinematicSetPalette null"])


@scene("2d", "survive")
def twod_off_screen_and_empty(s: Scene) -> None:
    """2D calls half off the screen, past every edge, with zero and negative sizes, and a picture that does not
    exist"""
    room(s, pics=["/pics/gen_panel.tga"])
    calls = [
        'DrawPic -32 -16 "/pics/gen_panel.tga"',
        'DrawPic 620 470 "/pics/gen_panel.tga"',
        'DrawStretchPic 10 10 0 0 "/pics/gen_panel.tga"',
        'DrawStretchPic 10 10 -50 -50 "/pics/gen_panel.tga"',
        "DrawFill -10 -10 2000 4 3",
        "DrawFill 100 100 -5 -5 3",
        'DrawTileClear -64 -64 32 32 "/pics/gen_back.tga"',
        'DrawPic 50 50 "gen_nosuch"',
        "DrawChar -8 -8 65",
        "DrawChar 2000 2000 65",
        'DrawGetPicSize "gen_nosuch" -> -1 -1',
    ]
    for _ in range(2):
        s.frame(EYE, twod=calls)


# ---- state changes ----


@scene("state", "picture", "marked")
def state_maps_a_b_a(s: Scene) -> None:
    """map A, map B, map A again: registration reuses and frees models and images across maps (each map one world
    frame)"""
    for mapname, sky in (("gen_rooms", "gen"), ("gen_rooms2", "gen2"), ("gen_rooms", "gen")):
        (two,), _ = room(s, mapname, models=["models/gen/twobox.mdx"], sky=sky)
        s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], shot=True)


@scene("state", "picture", "marked")
def state_vid_restart(s: Scene) -> None:
    """a video restart in the middle: Shutdown, the library loaded again, Init, the map registered again"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], shot=True)
    s.restart()
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    s.frame(EYE, [{"model": two, "origin": (180, 128, 0)}], shot=True)


@scene("state", "picture", [1, 2, 3])
def state_cvars_activate_depth(s: Scene) -> None:
    """cvar changes between frames (directional lighting 0, 1, 2), the window losing and regaining focus, and a depth
    clear before a second model"""
    (two,), _ = room(s, models=["models/gen/twobox.mdx"])
    ents: list[Entity] = [{"model": two, "origin": (180, 128, 0), "renderfx2": RF2_DIR_LIGHTS}]
    for v in ("0", "1", "2"):
        s.cvar("r_directional_lighting", v)
        if v == "1":
            s.x("AppActivate 0")
            s.x("AppActivate 1")
        s.frame(EYE, ents, twod=["ClearDepthBuffer"] if v == "2" else ())


@scene("state", "picture", [1, 2])
def state_sky_fog(s: Scene) -> None:
    """SetSky to the second sky between frames, and the fog of SetEnvironmentMap"""
    room(s)
    s.frame({**EYE, "org": (300, 128, 64), "ang": (-40, 0, 0)})
    s.sky("gen2")
    s.x("SetEnvironmentMap 0.004 0.5,0.4,0.3 0.002 0.3,0.3,0.4")
    s.frame({**EYE, "org": (300, 128, 64), "ang": (-40, 0, 0)})


@scene("state", ("drop", "gen_nosuch"))
def state_drop_missing_map(s: Scene) -> None:
    """BeginRegistration of a map that does not exist: the renderer drops (ERR_DROP); the scene goes on with a 2D
    frame"""
    s.drop('BeginRegistration "gen_nosuch"', "maps/gen_nosuch.bsp not found")
    s.frame(None, twod=["DrawFill 0 0 640 480 4"])


def build(spec: SceneSpec) -> Scene:
    s = Scene(spec.name, caps=spec.caps)
    s.start()
    spec.build(s)
    return s
