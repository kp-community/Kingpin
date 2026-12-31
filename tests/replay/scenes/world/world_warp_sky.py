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

from gen import bsp
from gen.content import REFLECTION_SKY, WARPSKY_OVERLAY_MAP
from gen.scene import Entity, Scene, View
from scenes.common import RF_TRANSLUCENT, caption, room, scene

FOG = "SetEnvironmentMap 0.003 0.45,0.55,0.65 0 0,0,0"  # grey-blue: half the colour at about 230 units
# gen_warpsky's four bays (gen/bsp.py warpsky_hall), each seen from above and behind, looking along +x
POOLS: View = {"org": (150, 256, 150), "ang": (60, 0, 0)}
REFLECTING_FLOOR: View = {"org": (560, 256, 150), "ang": (50, 0, 0)}
TRANSLUCENT_STACK: View = {"org": (190, 768, 130), "ang": (45, 0, 0)}
BRUSH_ENTITIES: View = {"org": (560, 768, 120), "ang": (40, 0, 0)}
SKY_EYE = (512, 512, 128)  # gen_warpsky_sky's middle; the sky's x = 1024 wall is ahead
FAR_WATER: View = {"org": bsp.far((40, 256, 110)), "ang": (35, 0, 0)}
ALL_WARPED: View = {"org": (64, 64, 96), "ang": (30, 45, 0)}
OVERLAY_WATER: View = {"org": (64, 256, 170), "ang": (40, 0, 0)}


def sky_view(pitch: float, yaw: float = 0) -> View:
    return {"org": SKY_EYE, "ang": (pitch, yaw, 0)}


def props_line(texture: str, differs: str) -> str:
    """the renderer's log line for a texture whose .props it took; differs: the keys it took, as it prints them
    (hex: 4 lighting rgb, 8 alpha, 20 flow speed)"""
    return f"textures/warpsky/{texture}.tga: material from its .props (differs {differs})"


LOGS = [
    props_line("flow", "20"),
    props_line("tint", "4"),
    props_line("blend", "8"),
    props_line("mask", "8"),
    f"map overlay: maps/{WARPSKY_OVERLAY_MAP}.overlay.glb: 1 pieces, 2 surfaces",
]


@scene("picture", "marked", logs=LOGS)
def world_warp_sky(s: Scene) -> None:
    """water and the sky box on generated maps made for this scene, one picture each. gen_warpsky, from above: 1 two
    pools, one whose texture's .props sets a flow speed (seen after a second) and one whose .props sets a lighting
    colour; 2 a floor of 4 x 4 pieces of 64 units that reflects the sky, the reflection on one piece only, as the
    renderer draws it; 3 three warped faces stacked over one another, drawn back to front in the alpha pass so each
    shows through the ones above: a trans33 one, one blended and one alpha-tested by their textures' .props; 4 two brush
    entities moved off their model's origin, each a slab with a warped top (the right one opaque, the left trans33).
    gen_warpsky_sky, from its middle, a floor, a ceiling and a wall of one large sky face: 5 the sky box straight up, 6
    straight down, 7 along the edge between its up face and the one ahead, with the side faces at the picture's edges,
    8 into the corner of three faces, 9 looking back, where its last face shows over the plain wall. 10 gen_warpsky_far:
    water filling the view in fog, about 30,000 units from the origin. 11 gen_warpsky_all: a room of nothing but warped
    faces. 12 gen_warpsky_ovl: two translucent brush entities, one with a trans66 warped top and one with a plain warped
    top, under the water of the map's overlay: the alpha pass draws them while it draws the overlay's translucent
    group"""
    (slab, trans_slab), _ = room(s, "gen_warpsky", models=["*1", "*2"], sky=REFLECTION_SKY)
    s.frame(POOLS, dt=1.0, twod=caption("pools: flow speed, lighting colour"), shot=True)
    s.frame(REFLECTING_FLOOR, twod=caption("reflecting warped floor: the reflection on one piece"), shot=True)
    s.frame(TRANSLUCENT_STACK, twod=caption("trans33, blended and masked warped faces"), shot=True)
    ents: list[Entity] = [  # bay 4, side by side across y
        {"model": slab, "origin": (720, 700, 0)},
        {"model": trans_slab, "origin": (720, 836, 0)},
    ]
    s.frame(BRUSH_ENTITIES, ents, twod=caption("brush entities with a warped top, moved"), shot=True)

    room(s, "gen_warpsky_sky")
    for pitch, yaw, text in (
        (-90, 0, "sky box: straight up"),
        (90, 0, "sky box: straight down"),
        (-45, 0, "sky box: the edge of two faces"),
        (-35.26, 45, "sky box: the corner of three faces"),
        (-30, 180, "sky box: behind, over the plain wall"),
    ):
        s.frame(sky_view(pitch, yaw), twod=caption(text), shot=True)

    room(s, "gen_warpsky_far")
    s.x(FOG)
    s.frame(FAR_WATER, twod=caption("water far from the origin, in fog"), shot=True)

    room(s, "gen_warpsky_all")
    s.frame(ALL_WARPED, twod=caption("a room of warped faces only"), shot=True)

    (trans66_slab, warp_slab), _ = room(s, WARPSKY_OVERLAY_MAP, models=["*1", "*2"])
    translucent: list[Entity] = [
        {"model": trans66_slab, "origin": (256, 256, 24), "flags": RF_TRANSLUCENT},
        {"model": warp_slab, "origin": (256, 400, 24), "flags": RF_TRANSLUCENT},
    ]
    s.frame(OVERLAY_WATER, translucent, twod=caption("overlay water over translucent brush entities"), shot=True)
