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
"""content.py: writes the generated game folder (DIR/main) the synthetic scenes play on."""

import shutil
import struct
from collections.abc import Callable
from functools import partial
from pathlib import Path
from typing import Any

from gen import bsp, bspxlight, formats, glassroom, kerb, kindwall, lightsroom, limits, overlay, ovlslope, ramp, tiles
from gen.formats import RGB, Vec

ICON_RADIUS = 14
MANY_MODELS = 600  # more than the 512 slots the renderer's model table once had
MANY_SOUNDS = 500  # more than the 383 sounds protocol 32 holds
MANY_PICS = 900  # well inside the renderer's 1024 images, with the ones it makes itself and the map's
LONG_MODEL = "models/gen/" + "m" * 48 + ".md2"
LONG_PIC = "pics/gen/" + "p" * 50 + ".tga"


def write(root: Path, rel: str, data: bytes) -> None:
    p = root.joinpath("main", *rel.split("/"))
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)


def texture(base: RGB, alt: RGB, w: int = 64, h: int = 64, *, alpha: int = 255, cell: int = 8) -> bytes:
    return formats.tga(w, h, formats.checker(w, h, base, alt, cell=cell, alpha=alpha))


def tinted(colour: RGB, tint: RGB) -> RGB:
    r, g, b = (max(0, min(255, v + d)) for v, d in zip(colour, tint, strict=True))
    return r, g, b


def _pictures(root: Path, pal: list[RGB]) -> None:
    write(root, "pics/colormap.pcx", formats.pcx(256, 1, list(range(256)), pal))
    write(root, "pics/conchars.tga", formats.tga(128, 128, formats.font()))
    write(root, "pics/conchars2.tga", formats.tga(128, 128, formats.font(colour=(240, 200, 80))))
    write(root, "pics/conchars3.tga", formats.tga(128, 128, formats.font(colour=(120, 220, 120))))
    write(root, "pics/conchars_high_11x11.tga", formats.tga(176, 176, formats.font(176, 176, (220, 220, 255))))
    write(root, "pics/gen_panel.tga", texture((40, 60, 140), (220, 220, 240), 64, 32, cell=4))
    icon = [
        (250, 200, 40, 255 if (x - 16) ** 2 + (y - 16) ** 2 < ICON_RADIUS**2 else 0)
        for y in range(32)
        for x in range(32)
    ]
    write(root, "pics/gen_icon.tga", formats.tga(32, 32, icon))
    write(root, "pics/gen_back.tga", texture((30, 30, 30), (60, 50, 40), cell=16))
    # an 8 x 8 picture whose own .props clamps it (the default wrap is repeat): a different colour on each edge, which
    # the linear filter blends in from the opposite edge when the picture repeats
    red, green, blue = (230, 40, 40, 255), (40, 200, 40, 255), (40, 40, 230, 255)
    yellow, grey = (230, 220, 40, 255), (128, 128, 128, 255)
    rows = [[blue] * 8] + [[red] + [grey] * 6 + [green]] * 6 + [[yellow] * 8]
    write(root, "pics/gen_wrapclamp.tga", formats.tga(8, 8, [p for row in rows for p in row]))
    write(root, "pics/gen_wrapclamp.tga.props", b"texture wrap = clamp\n")
    cross = [15 if x in (7, 8) or y in (7, 8) else 255 for y in range(16) for x in range(16)]
    write(root, "pics/gen_cross.pcx", formats.pcx(16, 16, cross, pal))
    # the client's crosshair 1, which default.cfg turns on as the original game's does
    write(root, "pics/ch1.pcx", formats.pcx(16, 16, cross, pal))
    # a small 8-bit picture framed by its edge texels: red edge, blue inside
    framed = [15 if x in (0, 7) or y in (0, 7) else 95 for y in range(8) for x in range(8)]
    write(root, "pics/gen_framed.pcx", formats.pcx(8, 8, framed, pal))
    # the screen's fire overlay while burning: orange and yellow cells, so the 0.8 x 0.8 part of it the renderer draws,
    # moved at random each frame, shows where it is
    write(root, "sprites/firescreen.tga", texture((230, 90, 20), (250, 210, 60), cell=8))
    write(root, "default.cfg", b"set crosshair 1\n")


def _textures(root: Path, ts: str, tint: RGB) -> None:
    """a texture set and its sky, the colours moved by tint"""

    def c(r: int, g: int, b: int) -> RGB:
        return tinted((r, g, b), tint)

    write(root, f"textures/{ts}/wall.tga", texture(c(150, 120, 100), c(110, 90, 80)))
    write(root, f"textures/{ts}/floor.tga", texture(c(90, 110, 90), c(60, 80, 60), cell=16))
    write(root, f"textures/{ts}/ceil.tga", texture(c(120, 120, 140), c(100, 100, 120), cell=32))
    write(root, f"textures/{ts}/door.tga", texture(c(140, 90, 40), c(100, 60, 30), cell=4))
    write(root, f"textures/{ts}/water.tga", texture(c(40, 80, 160), c(60, 110, 190), cell=16))
    write(root, f"textures/{ts}/glass.tga", texture(c(180, 220, 230), c(150, 200, 210), cell=32))
    write(root, f"textures/{ts}/fence.tga", formats.fence(border=False))
    write(root, f"textures/{ts}/fenceb.tga", formats.fence(border=True))
    # the second picture of an animated fence (gen_fenceanim): red wire
    write(root, f"textures/{ts}/fenceb2.tga", formats.fence(border=True, wire_colour=(220, 40, 30, 255)))
    write(root, f"textures/{ts}/sky.tga", texture(c(100, 140, 220), c(100, 140, 220)))
    for k, suf in enumerate(("rt", "bk", "lf", "ft", "up", "dn")):
        sky = texture(c(60 + 25 * k, 110, 200 - 20 * k), c(90 + 25 * k, 140, 230 - 20 * k), cell=32)
        write(root, f"env/{ts}{suf}.tga", sky)


# the two-room maps by file name: the arguments of bsp.two_rooms (the texture set, and what differs from the default);
# DRY: no sky, water or window
DRY = {"sky": False, "water": False, "window": False}
ROOMS: dict[str, dict[str, Any]] = {
    "gen_rooms": {"texset": "gen"},
    "gen_rooms2": {"texset": "gen2", "light": (120, 140, 190), "styles_a": (0, 255, 255, 255)},
    "gen_glassdoor": {"texset": "gen", "door": "glass"},
    "gen_dry": {"texset": "gen", **DRY},
    "gen_panes": {"texset": "gen", "left": "panes"},
    "gen_fences": {"texset": "gen", "left": "fences"},
    # gen_fences with a fence door; the fence texture with a transparent border is an animation of two pictures
    "gen_fenceanim": {"texset": "gen", "left": "fences", "door": "fence", "animated": ("fenceb", "fenceb2")},
    "gen_unlit": {"texset": "gen", "lit": False},
    # 299 models with no faces before the door, which is *300: past protocol 32's 256 model entries, with a second brush
    # entity on *254, which has the door's faces too, beside it
    "gen_models300": {"texset": "gen", "padding": 299, "brush_entity": 254},
    "gen_img": {"texset": "genimg"},
    # room A's floor with the styles 0, none, 0, 0 and with 0, none, none, none: the same lighting (one style, as every
    # reader takes the styles up to the first unused one), so the two maps draw the same
    "gen_stylegap": {"texset": "gen", "styles_a": (0, 255, 0, 0), **DRY},
    "gen_stylegap_one": {"texset": "gen", "styles_a": (0, 255, 255, 255), **DRY},
    # the door with a warped panel as its first face and as its last: the same faces in another order, so the two maps
    # draw the same
    "gen_doorwarp_first": {"texset": "gen", "door_warp": "first", **DRY},
    "gen_doorwarp_last": {"texset": "gen", "door_warp": "last", **DRY},
    # the two rooms far from the origin, and with faces that reflect the sky
    "gen_far": {"texset": "gen", "offset": bsp.FAR_OFFSET},
    "gen_far_refl": {"texset": "gen", "reflect": True, "offset": bsp.FAR_OFFSET},
    # the fences of textures whose .props sets the alpha test's cutoff (_fence_props)
    "gen_fences_props": {"texset": "genf", "left": "fences"},
}
# the two-room maps in the QBSP map layout: each one's name, and the map of ROOMS whose QBSP twin it is
QBSP_ROOMS: dict[str, str] = {"gen_rooms_q": "gen_rooms"}
# the maps at the limits the QBSP layout lifts, by name: the builder, its size, and whether the file is in the QBSP
# layout (gen_areas' faces have more vertices than an IBSP edge can number)
LIMIT_MAPS: dict[str, tuple[Callable[..., bytes], int, bool]] = {
    "gen_chain": (bsp.deep_chain, 1500, False),
    "gen_deep": (bsp.deep_chain, 131072, False),
    "gen_areas": (bsp.many_areas, 3000, True),
    "gen_areas_i": (bsp.many_areas, 300, False),
    "gen_areas_o": (bsp.many_areas, 129, False),
    "gen_polys": (bsp.polygon_room, 200, False),
    # a lit face of 31 x 28 luxels (868, one more than the original game's renderer takes) and one of 51 x 17 (867)
    "gen_luxels_i": (partial(bsp.lightmap_room, rows=28), 31, False),
    "gen_luxels_o": (partial(bsp.lightmap_room, rows=17), 51, False),
    # a corridor 80,000 units long (wide movement's map), past the IBSP layout's 16-bit bounds
    "gen_wide": (bsp.wide_corridor, 40000, True),
    # a room with a water floor at x = 30,000, past the 16,384 units the warped faces' range has at least
    "gen_farwater": (bsp.far_water_room, 30000, True),
}
WARPSKY_OVERLAY_MAP = "gen_warpsky_ovl"  # the map of world_warp_sky's overlay (_warp_sky)
WARPSKY_OVERLAY2_MAP = "gen_warpsky_ovl2"  # the same room; its overlay has a still water piece over half the water
# maps made for one or two scenes, written in the IBSP layout: the twin of each is its builder's QBSP form
SCENE_MAPS: dict[str, Callable[..., bytes]] = {
    "gen_skydoor": bsp.sky_door_room,
    "gen_skydoor_t": partial(bsp.sky_door_room, translucent=True),
    glassroom.MAP: glassroom.glass_map,
    lightsroom.MAP: lightsroom.lights_map,
    "gen_warpsky": bsp.warpsky_hall,
    "gen_warpsky_sky": bsp.warpsky_sky,
    "gen_warpsky_far": bsp.warpsky_far,
    "gen_warpsky_all": bsp.warpsky_all,
    WARPSKY_OVERLAY_MAP: bsp.warpsky_overlay_room,
    WARPSKY_OVERLAY2_MAP: bsp.warpsky_overlay_room,
    ovlslope.MAP: bsp.overlay_slope_room,
    "gen_waterrefl": bsp.water_reflect_hall,
}


def _world(root: Path) -> None:
    _textures(root, "gen", (0, 0, 0))
    _textures(root, "gen2", (60, -20, -40))
    _fence_props(root)
    _reflection_sky(root)
    for name, kwargs in ROOMS.items():
        write(root, f"maps/{name}.bsp", bsp.two_rooms(**kwargs))
    for name, ibsp in QBSP_ROOMS.items():
        write(root, f"maps/{name}.bsp", bsp.two_rooms(**ROOMS[ibsp], qbsp=True))
    for name, (builder, size, qbsp) in LIMIT_MAPS.items():
        write(root, f"maps/{name}.bsp", builder(size, qbsp=qbsp))
    for name, data in bspxlight.maps().items():
        write(root, f"maps/{name}.bsp", data)
    for name, builder in SCENE_MAPS.items():
        write(root, f"maps/{name}.bsp", builder())
    for name, data in ramp.maps().items():
        write(root, f"maps/{name}.bsp", data)
    for name, data in kerb.maps().items():
        write(root, f"maps/{name}.bsp", data)
    _overlays(root)
    _images(root)
    _limits(root)
    for rel, data in kindwall.files().items():
        write(root, rel, data)
    for rel, data in glassroom.files().items():
        write(root, rel, data)
    _warp_sky(root)
    _water_reflect(root)
    write(root, f"maps/{ovlslope.MAP}.overlay.glb", ovlslope.overlay_glb(SCENE_MAPS[ovlslope.MAP]()))


def _fence_props(root: Path) -> None:
    """the texture set of gen_fences_props: the gen textures, with a .props on fence.tga that makes its alpha test
    GL_GEQUAL 0.2 (the default is GL_GREATER at the texture's own cutoff)"""
    _textures(root, "genf", (0, 0, 0))
    write(root, "textures/genf/fence.tga.props", b"alpha = mask 0.2\n")


def _warp_sky(root: Path) -> None:
    """the textures of world_warp_sky's maps whose .props sets what a warped face takes from it (a flow speed, a
    lighting colour, a blend, an alpha test), and the overlays of gen_warpsky_ovl and gen_warpsky_ovl2"""
    write(root, "textures/warpsky/flow.tga", texture((30, 70, 150), (170, 210, 240), cell=16))
    write(root, "textures/warpsky/flow.tga.props", b"flow speed = 48\n")
    grey = texture((250, 250, 250), (70, 70, 70), cell=16)
    write(root, "textures/warpsky/tint.tga", grey)
    write(root, "textures/warpsky/tint.tga.props", b"lighting rgb = 255, 110, 40\n")
    write(root, "textures/warpsky/blend.tga", texture((230, 120, 160), (160, 70, 110), cell=16))
    write(root, "textures/warpsky/blend.tga.props", b"alpha = blend 0.5\n")
    write(root, "textures/warpsky/mask.tga", formats.fence(border=True, wire_colour=(240, 220, 80, 255)))
    write(root, "textures/warpsky/mask.tga.props", b"alpha = mask 0.2\n")
    write(root, f"maps/{WARPSKY_OVERLAY_MAP}.overlay.glb", _warp_sky_overlay(WARPSKY_OVERLAY_MAP))
    write(root, f"maps/{WARPSKY_OVERLAY2_MAP}.overlay.glb", _warp_sky_overlay(WARPSKY_OVERLAY2_MAP, upper=True))


def _warp_sky_overlay(name: str, *, upper: bool = False) -> bytes:
    """the overlay of a bsp.warpsky_overlay_room map: a water piece over the brush entities; with upper, a second
    water piece, still, at WARPSKY_OVERLAY_UPPER over the first one's half at y > 256"""
    g = formats.Glb()
    base = g.texture("water", overlay.checker_png((60, 110, 150), (40, 80, 120), cell=16))
    material = g.material_pbr(
        "ovl_water",
        base=base,
        factor=(1.0, 1.0, 1.0, 0.3),
        mode="BLEND",
        extras={"kingpin": {"water": {"flow": 12, "warp": True}}},
    )
    z, lo, hi = bsp.WARPSKY_OVERLAY_WATER, 128, 384
    overlay.quad(g, "water", [(lo, lo, z), (hi, lo, z), (hi, hi, z), (lo, hi, z)], (0, 0, 1), material, tile=128.0)
    if upper:
        base = g.texture("upper", overlay.checker_png((150, 170, 60), (100, 120, 40), cell=16))
        still: dict[str, object] = {"kingpin": {"water": {"flow": 0}}}  # a layer of scum over the flowing water
        material = g.material_pbr("ovl_upper", base=base, factor=(1.0, 1.0, 1.0, 0.5), mode="BLEND", extras=still)
        z, lo_y = bsp.WARPSKY_OVERLAY_UPPER, (lo + hi) // 2
        corners = [(lo, lo_y, z), (hi, lo_y, z), (hi, hi, z), (lo, hi, z)]
        overlay.quad(g, "upper", corners, (0, 0, 1), material, tile=128.0)
    return overlay.pack(SCENE_MAPS[name](), g)


def _water_reflect(root: Path) -> None:
    """the two water textures of gen_waterrefl, each with a .props that gives it the window reflection of
    SURF_REFLECT_STRONG, as a mod would"""
    colours = {bsp.REFLWATER_OPAQUE: ((30, 90, 120), (20, 60, 90)), bsp.REFLWATER_TRANS: ((40, 140, 90), (20, 90, 60))}
    for name, (base, alt) in colours.items():
        write(root, f"textures/{name}.tga", texture(base, alt, cell=16))
        write(root, f"textures/{name}.tga.props", b"reflection strength = 0.3\n")


REFLECTION_SKY = "genrefl"  # a sky with a window reflection image (env/genreflwinrefl.tga)


def _reflection_sky(root: Path) -> None:
    """the gen textures and sky under another name, with the window reflection image its windows show: a checker of
    yellow and blue"""
    _textures(root, REFLECTION_SKY, (0, 0, 0))
    write(root, f"env/{REFLECTION_SKY}winrefl.tga", texture((250, 220, 90), (40, 160, 230)))


def _limits(root: Path) -> None:
    """the world-limit scenes' maps and their flat-colour textures"""
    for texdir, props, count in (("gen_t3", b"", tiles.TEXTURES), (limits.PROPS_DIR, limits.PROPS, 32)):
        for rel, data in tiles.textures(texdir, props, count).items():
            write(root, rel, data)
    for name, data in limits.maps().items():
        write(root, f"maps/{name}.bsp", data)
    for rel, data in limits.with_overlay().items():
        write(root, rel, data)


def _images(root: Path) -> None:
    """the textures of gen_img (ROOMS): its floor is a 48 x 40 TGA (not a power of two) with a .props that turns on the
    clarity filter"""
    _textures(root, "genimg", (0, 0, 0))
    write(root, "textures/genimg/floor.tga", texture((90, 110, 90), (60, 80, 60), 48, 40, cell=6))
    props = b"texture clarity = 1.5\ntexture clarity radius = 1.5\ntexture sharpen = 0.5\n"
    write(root, "textures/genimg/floor.tga.props", props)


def _overlays(root: Path) -> None:
    """maps with an overlay (maps/NAME.overlay.glb) and the files it names: each is the two-room map under its own
    name, so that no other scene gets an overlay"""
    m = bsp.two_rooms("gen")
    makers = {
        "gen_ovl": overlay.basic,
        "gen_ovl_fx": overlay.effects,
        "gen_ovl_lm": overlay.lit,
        "gen_ovl_rw": overlay.relief,
    }
    for name, make in makers.items():
        write(root, f"maps/{name}.bsp", m)
        glb, files = make(m)
        write(root, f"maps/{name}.overlay.glb", glb)
        for rel, data in files.items():
            write(root, rel, data)


def _models(root: Path) -> None:
    skin_a = texture((200, 60, 60), (240, 220, 220))
    skin_b = texture((60, 200, 60), (220, 240, 220))
    write(root, "models/gen/twobox.tga", skin_a)
    write(root, "models/gen/twobox_b.tga", skin_b)
    frames = [[(0, 0, 0), (0, 0, 4 * abs(4 - f))] for f in range(8)]
    two = formats.AliasMesh.boxes([(0, (-16, -16, 0), (16, 16, 24)), (1, (-8, -8, 24), (8, 8, 40))], frames)
    write(root, "models/gen/twobox.mdx", formats.mdx(two, ["models/gen/twobox.tga", "models/gen/twobox_b.tga"]))
    # a body of two models, each of two pieces, whose boxes meet face to face: the lower model's top face is the upper
    # one's bottom face (the entity pose scenes' joins), 4 frames that lift both by 2 a frame; the upper model's top
    # piece rises 4 a frame more, so it touches the piece below it at frame 0 only (no join); bodyup6 is bodyup with two
    # more frames at the end
    for name, z0, skin, nframes in (
        ("bodylow", 0, skin_a, 4),
        ("bodyup", 24, skin_b, 4),
        ("bodyup6", 24, skin_b, 6),
    ):
        lift = [[(0, 0, 2 * f), (0, 0, (2 if name == "bodylow" else 6) * f)] for f in range(nframes)]
        parts = [(0, (-16, -16, z0), (16, 16, z0 + 12)), (1, (-16, -16, z0 + 12), (16, 16, z0 + 24))]
        write(root, f"models/gen/{name}.tga", skin)
        write(
            root,
            f"models/gen/{name}.mdx",
            formats.mdx(formats.AliasMesh.boxes(parts, lift), [f"models/gen/{name}.tga"]),
        )
    box = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 24))], [[(0, 0, 3 * f)] for f in range(4)])
    write(root, "models/gen/box.tga", skin_b)
    write(root, "models/gen/box.md2", formats.md2(box, ["models/gen/box.tga"]))
    # a small cube (the 256-entity grid), 4 frames
    cube = formats.AliasMesh.boxes([(0, (-4, -4, 0), (4, 4, 8))], [[(0, 0, 0)]] * 4)
    write(root, "models/gen/cube.tga", texture((200, 60, 60), (240, 220, 220), cell=32))
    write(root, "models/gen/cube.md2", formats.md2(cube, ["models/gen/cube.tga"]))
    # a round model with shared vertices and smooth normals (the shells), two identical frames
    ball = _ball(2)
    write(root, "models/gen/ball.tga", skin_a)
    write(root, "models/gen/ball.mdx", formats.mdx(ball, ["models/gen/ball.tga"]))
    # the animation model: 8 frames, idle 0..3 (still), walk 4..7 (the top moves forward and back)
    aframes = [[(0, 0, 0), (0, 0, 0)] for _ in range(4)] + [
        [(0, 0, 0), (6 * (1 if f % 2 else -1), 0, 2 * f)] for f in range(4)
    ]
    anim = formats.AliasMesh.boxes(
        [(0, (-16, -16, 0), (16, 16, 24)), (1, (-8, -8, 24), (8, 8, 40))],
        aframes,
        ["idle01", "idle02", "idle03", "idle04", "walk01", "walk02", "walk03", "walk04"],
    )
    write(root, "models/gen/anim.tga", skin_a)
    write(root, "models/gen/anim.mdx", formats.mdx(anim, ["models/gen/anim.tga"]))
    write(
        root,
        "models/gen/anim.frames",
        b"# generated: states, blends and a rigid layer\n"
        b"state idle 0 4 loop\nstate walk 4 4 loop\nblend * * 0.2 smooth\nblend idle walk 0.3\n"
        b"layer lean rigid offset 0 0 4 angles 0 10 0 hold walk in 0.1 out 0.2 smooth\n",
    )
    # MD3 replacement of a 4-frame MDX: the same boxes, taller
    orig = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 24))], [[(0, 0, 2 * f)] for f in range(4)])
    write(root, "models/gen/md3box.tga", skin_b)
    write(root, "models/gen/md3box.mdx", formats.mdx(orig, ["models/gen/md3box.tga"]))
    repl = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 40))], [[(0, 0, 2 * f)] for f in range(4)])
    write(root, "models/gen/md3box.md3", formats.md3(repl, "models/gen/md3box.tga"))
    write(
        root,
        "models/gen/md3box.frames",
        b"# generated: the MD3's four frames as game frames 0..3\nrange 0 4 md3 0 0.3\n",
    )
    # replacement images of the original files: a hires/ TGA, a hires/ PNG and a PNG beside the original, each a
    # different colour and size so the picture shows which file was taken (the images keep the 32 x 32 of their
    # originals)
    red = texture((200, 60, 60), (240, 220, 220), 32, 32, cell=4)
    for k in "abc":
        write(root, f"models/gen/hskin_{k}.tga", red)
    write(root, "hires/models/gen/hskin_a.tga", texture((60, 60, 200), (220, 220, 240), 128, 128, cell=8))
    write(
        root,
        "hires/models/gen/hskin_b.png",
        formats.png(128, 128, formats.checker(128, 128, (60, 200, 60), (220, 240, 220), cell=8)),
    )
    write(
        root,
        "models/gen/hskin_c.png",
        formats.png(64, 64, formats.checker(64, 64, (230, 200, 40), (240, 240, 200), cell=8)),
    )
    # glTF replacement (static) with a .props file, and one refused for a documented reason
    one = formats.AliasMesh.boxes([(0, (-10, -10, 0), (10, 10, 20))], [[(0, 0, 0)]])
    write(root, "models/gen/gltfbox.tga", skin_a)
    write(root, "models/gen/gltfbox.mdx", formats.mdx(one, ["models/gen/gltfbox.tga"]))
    png_a = formats.png(16, 16, formats.checker(16, 16, (250, 180, 40), (40, 40, 200), cell=4))
    write(root, "models/gen/gltfbox.glb", formats.glb_box((-14, -14, 0), (14, 14, 28), png_a))
    write(root, "models/gen/gltfbox.mdx.props", b"# generated\nlighting = flat\n")
    write(root, "models/gen/badgltf.tga", skin_b)
    write(root, "models/gen/badgltf.mdx", formats.mdx(one, ["models/gen/badgltf.tga"]))
    bad = formats.glb_box((-14, -14, 0), (14, 14, 28), png_a, factor=[2.0, 0.5, 0.5, 1.0])
    write(root, "models/gen/badgltf.glb", bad)
    flare = [
        (255, 220, 120, max(0, 255 - 16 * int(((x - 16) ** 2 + (y - 16) ** 2) ** 0.5)))
        for y in range(32)
        for x in range(32)
    ]
    write(root, "sprites/gen_flare.tga", formats.tga(32, 32, flare))
    write(root, "sprites/gen_flare.sp2", formats.sp2([(32, 32, 16, 16, "sprites/gen_flare.tga")]))
    _props_models(root, ball, one, skin_a, png_a)


def _props_models(root: Path, ball: formats.AliasMesh, box: formats.AliasMesh, skin: bytes, png: bytes) -> None:
    """the ball with a .props that sets the model keys (lighting, glow, normals, shadow), and a glTF replacement with
    the PBR shading keys and a material block"""
    write(root, "models/gen/propsball.tga", skin)
    write(root, "models/gen/propsball.mdx", formats.mdx(ball, ["models/gen/propsball.tga"]))
    write(
        root,
        "models/gen/propsball.mdx.props",
        b"# generated: the model keys\n"
        b"lighting = directional\n"
        b"lighting directional = vertex3\n"
        b"lighting ambient = 0.3\n"
        b"lighting min = 0.1\n"
        b"lighting point scale = 1.5\n"
        b"lighting lights = 4, 2\n"
        b"glow = 0.2, 0.1, 0\n"
        b"normals = smooth\n"
        b"shadow = mdx\n",
    )
    write(root, "models/gen/pbrbox.tga", skin)
    write(root, "models/gen/pbrbox.mdx", formats.mdx(box, ["models/gen/pbrbox.tga"]))
    write(root, "models/gen/pbrbox.glb", formats.glb_box((-14, -14, 0), (14, 14, 28), png))
    write(
        root,
        "models/gen/pbrbox.mdx.props",
        b"# generated: PBR shading of a glTF model\n"
        b"shading = pbr\n"
        b"metallic = 0.6\n"
        b"roughness = 0.35\n"
        b"env = none\n"
        b"reflection strength = 0.5\n"
        b"material 0:\n"
        b"roughness = 0.8\n"
        b"metallic = 0.1\n",
    )


OWN_SKIN = "# generated\nskin = embedded\n"  # .props: the skin is the glTF file's own image, not the original's
PBR = "# generated\nshading = pbr\nenv = none\n"  # .props: pbr shading, no environment image


def _ball(nframes: int) -> formats.AliasMesh:
    """the rounded model of the model scenes: a sphere of radius 16 standing on the origin"""
    return formats.AliasMesh.sphere((0, 0, 16), 16, stacks=8, slices=12, nframes=nframes)


def _replacement(
    root: Path, name: str, skin: bytes, mesh: formats.AliasMesh, glb: bytes, *, props: str = "", frames: str = ""
) -> None:
    """models/gen/NAME.mdx with its skin, the glTF file NAME.glb that replaces it, and its .props and .frames when
    given. The original only gives the frame count and the bounds"""
    write(root, f"models/gen/{name}.tga", skin)
    write(root, f"models/gen/{name}.mdx", formats.mdx(mesh, [f"models/gen/{name}.tga"]))
    write(root, f"models/gen/{name}.glb", glb)
    if props:
        write(root, f"models/gen/{name}.mdx.props", props.encode())
    if frames:
        write(root, f"models/gen/{name}.frames", frames.encode())


def _one_box(mn: formats.Vec, mx: formats.Vec, nframes: int) -> formats.AliasMesh:
    """one box with nframes identical frames: the original a glTF file replaces"""
    return formats.AliasMesh.boxes([(0, mn, mx)], [[(0, 0, 0)]] * nframes)


def _skinned(root: Path, name: str, g: formats.Glb, material: int, *, skin: bytes, props: str) -> None:
    """a skinned glTF bar that replaces a 2-frame model: frame 0 is the bind pose, frame 1 bends the top half 60
    degrees"""
    lo, hi = (-8, -8, 0), (8, 8, 48)
    g.skinned_bar(lo, hi, material, pivot_z=24, degrees=60)
    _replacement(root, name, skin, _one_box(lo, hi, 2), g.pack(), props=props, frames="range 0 2 bend 0 1\n")


def _feature_skins(root: Path) -> None:
    """the skinned bars: with the MDX shadow (the default), with the MD2 shadow, and with a pbr material and a normal
    map"""
    cells = formats.png(16, 16, formats.checker(16, 16, (230, 170, 40), (60, 90, 200), cell=4))
    for name, props in (("feat_skin", ""), ("feat_skin_md2", "shadow = md2\n")):
        g = formats.Glb()
        mat = g.material_png("bar", cells)
        g.tune_material(mat, metallic=0.0)
        _skinned(root, name, g, mat, skin=texture((200, 60, 60), (240, 220, 220)), props=OWN_SKIN + props)
    # pbr with a normal map, so the skinned pbr program reads tangents
    g = formats.Glb()
    mat = g.material_pbr(
        "bar",
        base=g.texture("base", cells),
        normal=g.texture("normal", overlay.normal_png(64, overlay.bricks, strength=3.0)),
        roughness=0.6,
    )
    g.tune_material(mat, metallic=0.0)
    _skinned(root, "feat_skin_pbr", g, mat, skin=texture((60, 160, 90), (220, 240, 220)), props=PBR)


def _feature_panel(root: Path, skin: bytes) -> None:
    """a double-sided glTF panel with a texture transform and emission"""
    cells = formats.png(32, 32, formats.checker(32, 32, (240, 200, 60), (50, 70, 190), cell=8))
    g = formats.Glb()
    transform: formats.Json = {"offset": [0.25, 0.0], "rotation": 0.4, "scale": [1.5, 1.5]}
    mat = g.material_pbr("panel", base=g.texture("panel", cells), emissive=(0.2, 0.1, 0.0), strength=1.0)
    g.tune_material(mat, metallic=0.0, double_sided=True, transform=transform)
    g.panel([(0, 20, 0), (0, -20, 0), (0, -20, 40), (0, 20, 40)], mat)
    _replacement(root, "feat_panel", skin, _one_box((-1, -20, 0), (1, 20, 40), 1), g.pack(), props=OWN_SKIN)


def _feature_masks(root: Path, skin: bytes) -> None:
    """glTF boxes with an alpha mask: one material; two materials of different cutoffs; two of the same cutoff (the
    second run then keeps the mask set for the first)"""
    # an alpha ramp: opaque on the right, clear on the left
    ramp = [(240, 150, 50, round(255 * x / 31)) for _ in range(32) for x in range(32)]
    ramp_png = formats.png(32, 32, ramp)
    lo, hi = (-12, -14, 0), (12, 14, 32)
    for name, cutoffs in (("feat_mask1", (0.5,)), ("feat_mask2", (0.25, 0.75)), ("feat_mask_same", (0.5, 0.5))):
        g = formats.Glb()
        for k, cutoff in enumerate(cutoffs):
            m = g.material_pbr(f"mask{k}", base=g.texture(f"mask{k}", ramp_png), mode="MASK")
            # the second material is double-sided, so its run binds another program
            g.tune_material(m, metallic=0.0, cutoff=cutoff, double_sided=k == 1)
            y0 = lo[1] + (hi[1] - lo[1]) * k // len(cutoffs)
            g.box((lo[0], y0, lo[2]), (hi[0], y0 + (hi[1] - lo[1]) // len(cutoffs), hi[2]), m, name=f"box{k}")
        _replacement(root, name, skin, _one_box(lo, hi, 1), g.pack(), props=OWN_SKIN)


def _feature_metal(root: Path, skin: bytes) -> None:
    """a glTF ball with a metal-roughness texture and an environment image"""
    cells = formats.png(32, 32, formats.checker(32, 32, (240, 200, 60), (50, 70, 190), cell=8))
    # a metal-roughness image (green: roughness, blue: metallic): rough dull cells and polished metal cells
    mr = [(0, 60, 255, 255) if (x // 4 + y // 4) & 1 else (0, 170, 40, 255) for y in range(16) for x in range(16)]
    g = formats.Glb()
    m = g.material_pbr("metal", base=g.texture("base", cells), roughness=1.0)
    g.tune_material(m, metallic=1.0, mr=g.texture("mr", formats.png(16, 16, mr)))
    ball = _ball(1)
    g.alias_mesh(ball, m)
    write(root, "models/gen/feat_env.tga", texture((250, 250, 255), (60, 90, 140), 32, 32, cell=8))
    props = OWN_SKIN + "env = models/gen/feat_env.tga\nenv strength = 0.7\n"
    _replacement(root, "feat_metal", skin, ball, g.pack(), props=props)


def _feature_pbr(root: Path) -> None:
    """pbr boxes with a normal map and occlusion: one keeps the occlusion in the metallic-roughness image's red
    channel, one in an image of its own"""
    cells = formats.png(16, 16, formats.checker(16, 16, (200, 200, 210), (90, 110, 150), cell=4))
    normal = overlay.normal_png(64, overlay.bricks, strength=3.0)
    orm = [(255 if (x // 8 + y // 8) & 1 else 70, 140, 30, 255) for y in range(16) for x in range(16)]
    occ = [(255 if (x // 4 + y // 4) & 1 else 70, 0, 0, 255) for y in range(16) for x in range(16)]
    mr = [(0, 140, 30, 255)] * 256
    lo, hi = (-14, -14, 0), (14, 14, 28)
    for name, packed in (("feat_pbr_packed", True), ("feat_pbr_own", False)):
        g = formats.Glb()
        base, nrm = g.texture("base", cells), g.texture("normal", normal)
        if packed:
            both = g.texture("orm", formats.png(16, 16, orm))
            mat = g.material_pbr("pbr", base=base, normal=nrm, roughness=1.0)
            g.tune_material(mat, metallic=1.0, mr=both, occlusion=both)
        else:
            mat = g.material_pbr("pbr", base=base, normal=nrm, roughness=1.0)
            g.tune_material(
                mat,
                metallic=1.0,
                mr=g.texture("mr", formats.png(16, 16, mr)),
                occlusion=g.texture("occ", formats.png(16, 16, occ)),
            )
        g.box(lo, hi, mat)
        skin = texture((90, 110, 150), (220, 220, 240))
        _replacement(root, name, skin, _one_box(lo, hi, 1), g.pack(), props=PBR)


def _feature_morph(root: Path) -> None:
    """a pbr glTF box with one morph target per frame: frame k is the box raised by 3 k"""
    lifts = [3.0 * k for k in range(4)]
    lo, hi = (-14, -14, 0), (14, 14, 28)
    g = formats.Glb()
    mat = g.material_pbr(
        "pbr",
        base=g.texture("base", formats.png(16, 16, formats.checker(16, 16, (200, 90, 70), (230, 220, 210), cell=4))),
        roughness=0.5,
    )
    g.tune_material(mat, metallic=0.0)
    g.morph_box(lo, hi, mat, lifts)
    original = formats.AliasMesh.boxes([(0, lo, hi)], [[(0, 0, lift)] for lift in lifts])
    _replacement(root, "feat_morph", texture((200, 90, 70), (230, 220, 210)), original, g.pack(), props=PBR)


def _feature_others(root: Path) -> None:
    """the view weapon (a gun with a sight on one side), a ball whose .props sets a shell offset of 10, and a ball
    whose .props lights it per vertex by dynamic lights"""
    gun = formats.AliasMesh.boxes(
        [(0, (0, -3, -4), (24, 3, 2)), (0, (-6, -2, -10), (2, 2, 0)), (0, (14, 3, 2), (18, 5, 5))],
        [[(0, 0, 0)] * 3],
    )
    write(root, "models/gen/feat_gun.tga", texture((120, 120, 130), (200, 160, 60), cell=4))
    write(root, "models/gen/feat_gun.mdx", formats.mdx(gun, ["models/gen/feat_gun.tga"]))
    write(root, "models/gen/feat_shell.tga", texture((200, 160, 60), (240, 230, 200)))
    write(root, "models/gen/feat_shell.mdx", formats.mdx(_ball(2), ["models/gen/feat_shell.tga"]))
    write(root, "models/gen/feat_shell.mdx.props", b"# generated: the shell grows by 10 units\nshell offset = 10\n")
    write(root, "models/gen/feat_dlight.tga", texture((220, 220, 230), (120, 120, 150)))
    write(root, "models/gen/feat_dlight.mdx", formats.mdx(_ball(1), ["models/gen/feat_dlight.tga"]))
    write(
        root, "models/gen/feat_dlight.mdx.props", b"# generated: dynamic lights per vertex\ndlight response = vertex\n"
    )


def _feature_models(root: Path) -> None:
    _feature_skins(root)
    skin = texture((200, 120, 60), (240, 230, 210))
    _feature_panel(root, skin)
    _feature_masks(root, skin)
    _feature_metal(root, skin)
    _feature_pbr(root)
    _feature_morph(root)
    _feature_others(root)


def _alpha_pair(root: Path) -> None:
    """two boxes one behind the other, the near one (-x) first in the file. The skin has opaque, half-opaque and
    transparent cells, like a prop with an alpha skin (a stack of pallets, a tree top). The same boxes go into the
    models of _alpha_own_skin"""
    near, far = (0, (-20, -12, 0), (-4, 12, 24)), (0, (4, -12, 0), (20, 12, 24))
    pair = formats.AliasMesh.boxes([near, far], [[(0, 0, 0)] * 2])
    cells = [(230, 150, 50, 255), (60, 60, 60, 0), (40, 120, 220, 128), (230, 150, 50, 255)]
    skin = [cells[(x // 16 + y // 16) % 4] for y in range(64) for x in range(64)]
    write(root, "models/gen/alphapair.tga", formats.tga(64, 64, skin))
    write(root, "models/gen/alphapair.md2", formats.md2(pair, ["models/gen/alphapair.tga"]))
    _alpha_own_skin(root, near, far)


def _alpha_own_skin(root: Path, near: tuple[int, Vec, Vec], far: tuple[int, Vec, Vec]) -> None:
    """the two boxes of _alpha_pair as two sub-objects, in two models. The far box has an image of its own (skin =
    PATH). The near box has the model's alpha skin: alphamix leaves it to the model, alphaown names it as a path, so
    the two must draw the same"""
    pair = formats.AliasMesh.boxes([near, (1, far[1], far[2])], [[(0, 0, 0)] * 2])
    write(root, "models/gen/alphamix_far.tga", texture((60, 200, 60), (220, 240, 220)))
    far_props = b"material 1:\nskin = models/gen/alphamix_far.tga\n"
    for name, near_props in (("alphamix", b""), ("alphaown", b"material 0:\nskin = models/gen/alphapair.tga\n")):
        write(root, f"models/gen/{name}.mdx", formats.mdx(pair, ["models/gen/alphapair.tga"]))
        write(root, f"models/gen/{name}.mdx.props", b"# generated\n" + near_props + far_props)


def _replacements(root: Path) -> None:
    """replacements refused for a documented reason, a hires/ model that replaces its original, models that are only
    a replacement, a missing skin"""
    skin_c = texture((60, 60, 200), (220, 220, 240))
    four = [[(0, 0, 2 * f)] for f in range(4)]
    orig = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 24))], four)
    tall = formats.AliasMesh.boxes([(0, (-12, -12, 0), (12, 12, 40))], [[(0, 0, 2 * f)] for f in range(6)])
    write(root, "models/gen/md3bad.tga", skin_c)
    write(root, "models/gen/md3bad.mdx", formats.mdx(orig, ["models/gen/md3bad.tga"]))
    write(root, "models/gen/md3bad.md3", formats.md3(tall, "models/gen/md3bad.tga"))
    png_c = formats.png(16, 16, formats.checker(16, 16, (60, 200, 60), (240, 240, 240), cell=4))
    write(root, "models/gen/twice.tga", skin_c)
    write(root, "models/gen/twice.mdx", formats.mdx(orig, ["models/gen/twice.tga"]))
    write(root, "models/gen/twice.glb", formats.glb_box((-14, -14, 0), (14, 14, 28), png_c))
    write(root, "models/gen/twice.md3", formats.md3(orig, "models/gen/twice.tga"))
    cone = formats.AliasMesh.boxes([(0, (-8, -8, 0), (8, 8, 48)), (0, (-16, -16, 0), (16, 16, 8))], [[(0, 0, 0)] * 2])
    write(root, "models/gen/md3only.tga", texture((220, 140, 40), (250, 230, 200)))
    write(root, "models/gen/md3only.md3", formats.md3(cone, "models/gen/md3only.tga"))
    write(root, "models/gen/glbonly.glb", formats.glb_box((-16, -8, 0), (16, 8, 40), png_c))
    write(root, "models/gen/hiresbad.tga", skin_c)
    write(root, "models/gen/hiresbad.mdx", formats.mdx(orig, ["models/gen/hiresbad.tga"]))
    two = formats.AliasMesh.boxes([(0, (-20, -20, 0), (20, 20, 16))], four[:2])
    write(root, "hires/models/gen/hiresbad.mdx", formats.mdx(two, ["models/gen/hiresbad.tga"]))
    write(root, "models/gen/noskin.mdx", formats.mdx(orig, ["models/gen/noskin_none.tga"]))
    write(root, "models/gen/hiresok.tga", skin_c)
    write(root, "models/gen/hiresok.mdx", formats.mdx(orig, ["models/gen/hiresok.tga"]))
    wide = formats.AliasMesh.boxes([(0, (-24, -24, 0), (24, 24, 12))], four)
    write(root, "hires/models/gen/hiresok.mdx", formats.mdx(wide, ["models/gen/hiresok.tga"]))


def _many(root: Path) -> None:
    """copies of one model and of one small picture, for the renderer's registration slots, and the long names"""
    colours = ((200, 60, 60), (60, 180, 60), (60, 90, 220), (220, 200, 60))
    cube = formats.AliasMesh.boxes([(0, (-4, -4, 0), (4, 4, 8))], [[(0, 0, 0)]])
    for k, c in enumerate(colours):
        write(root, f"models/gen/many/s{k}.tga", texture(c, c))
    for k in range(MANY_MODELS):
        write(root, f"models/gen/many/c{k:03d}.md2", formats.md2(cube, [f"models/gen/many/s{k % 4}.tga"]))
    write(root, LONG_MODEL, formats.md2(cube, ["models/gen/many/s3.tga"]))
    for k in range(MANY_SOUNDS):
        write(root, f"sound/gen/many/w{k:03d}.wav", formats.wav())
    for k in range(MANY_PICS):
        c = (40 + (k % 30) * 7, 40 + (k // 30) * 7, 200 - (k % 30) * 5)
        write(root, f"pics/gen/many/p{k:03d}.tga", texture(c, c, 8, 8))
    write(root, LONG_PIC, texture((250, 120, 200), (250, 120, 200), 16, 16))


def _damaged(root: Path) -> None:
    """files the renderer refuses: maps whose lumps or nodes do not fit, pictures (one with a .props) and a sprite model
    that end early"""
    rooms = bsp.two_rooms("gen")
    lump_planes, lump_nodes = 1, 4
    outside = bytearray(rooms)
    struct.pack_into("<i", outside, 8 + lump_planes * 8, len(rooms) + 100)  # the planes lump starts past the file's end
    write(root, "maps/gen_bad_lump.bsp", bytes(outside))
    write(root, "maps/gen_bad_short.bsp", rooms[:100])
    lump_faces, lightofs_at = 6, 16
    faces_ofs = struct.unpack_from("<i", rooms, 8 + lump_faces * 8)[0]
    badlight = bytearray(rooms)
    # the first face's lightmap starts past the lighting
    struct.pack_into("<i", badlight, faces_ofs + lightofs_at, len(rooms))
    write(root, "maps/gen_bad_lighting.bsp", bytes(badlight))
    nodes_ofs = struct.unpack_from("<i", rooms, 8 + lump_nodes * 8)[0]
    loop = bytearray(rooms)
    struct.pack_into("<i", loop, nodes_ofs + 4, 0)  # the first node's first child is the first node
    write(root, "maps/gen_bad_nodeloop.bsp", bytes(loop))
    write(root, "textures/gen/damaged.tga", texture((200, 60, 60), (240, 220, 220))[:200])
    write(root, "textures/gen/damaged_props.tga", texture((200, 60, 60), (240, 220, 220))[:200])
    write(root, "textures/gen/damaged_props.tga.props", b"texture scale = raw\ntexture max size = 16\n")
    write(root, "sprites/gen_damaged.sp2", formats.sp2([(16, 16, 8, 8, "sprites/gen_flare.tga")] * 2)[:100])


def effects_folder(root: Path) -> Path:
    """the second generated game folder, for the scenes with game="effects": the first folder's files and a
    sprites/effects.props"""
    return root.with_name(root.name + "-effects")


EFFECTS_PROPS = b"""effect particle:
blend = add
color = 255, 220, 160
intensity = 1.5
size = 1.5
fog = off
soft = 32
fade near = 10, 40

effect particle 50:
ramp = 255, 255, 200, 255, 160, 40, 120, 20, 0, 0.5

effect particle 51:
size = 2
color = 200, 255, 255

effect particle 52:
size = 0.5
alpha = mask 0.4

effect weather:
blend = add
color = 200, 200, 255
size = 2

effect beam:
width = 2
color = 255, 100, 100
"""


def build_effects(root: Path) -> None:
    """the folder of effects_folder: a copy of the generated folder with sprites/effects.props. The renderer reads that
    file at SetEnvironmentMap, which the engine sends for every map, so in the first folder it would change the effects
    of every scene that sends it"""
    out = effects_folder(root)
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(root, out)
    write(out, "sprites/effects.props", EFFECTS_PROPS)


def _pak(files: dict[str, bytes]) -> bytes:
    """a pak file of the files: the header, the files one after the other, the directory"""
    body = b"".join(files.values())
    directory = b""
    pos = 12
    for name, data in files.items():
        directory += struct.pack("<56sii", name.encode(), pos, len(data))
        pos += len(data)
    return b"PACK" + struct.pack("<ii", 12 + len(body), len(directory)) + body + directory


def _download_pak(root: Path) -> None:
    """a pak with a map and a picture: the server's download checks refuse the map (it is not sent from a pak) and send
    the picture"""
    files = {"maps/gen_dlpak.bsp": b"a map in a pak", "pics/gen_dlpak.tga": b"a picture in a pak"}
    write(root, "pak9.pak", _pak(files))


def _lights(root: Path) -> None:
    """the scene lights' map's own textures and models"""
    for rel, data in lightsroom.files().items():
        write(root, rel, data)


def build(root: Path) -> None:
    pal = formats.palette()
    _pictures(root, pal)
    _world(root)
    _lights(root)
    _models(root)
    _alpha_pair(root)
    _feature_models(root)
    _replacements(root)
    _many(root)
    _damaged(root)
    _download_pak(root)
