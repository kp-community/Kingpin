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

from collections.abc import Sequence

from gen.bspxlight import FINE_MODELS
from gen.scene import Entity, Light, Lightpaint, Scene
from scenes.common import BELOW_CAPTION, EYE, RF2_DIR_LIGHTS, caption, room, scene

TWOBOX = "models/gen/twobox.mdx"
PATHS = (("0", "fixed-function path"), ("1", "world shader"))  # r_worldshader, and how a caption names it
# a dynamic light in front of the middle of the wall, reaching the floor; a light-paint stroke on the wall's left half;
# both where the models do not hide the wall
LIGHT: Light = ((216, 128, 64), (1.0, 0.5, 0.25), 96.0)
PAINT: Lightpaint = ((248, 176, 80), 40.0, (0.75, 1.0, 1.0, 0.25))
FINE = "fine: wall checkered, floor and models red (left) and blue"
FINE_LIGHT = "fine: a round light mid-wall, as large as the twin's"
FINE_PAINT = "fine: a round stroke on the left, as the twin's"
GREY = "r_finelightmaps 0, or the map without the lump: all grey"


def _models(handle: str) -> list[Entity]:
    """a model on each half of the floor, as the game sends it (directional lights asked for, none given)"""
    return [
        {"model": handle, "origin": at, "angles": (0, 30, 0), "renderfx2": RF2_DIR_LIGHTS, "num_dir_lights": 0}
        for at in FINE_MODELS
    ]


def _load(s: Scene, mapname: str) -> str:
    (two,), _ = room(s, mapname, models=[TWOBOX])
    return two


def _shot(
    s: Scene, two: str, ws: str, text: str, *, dlights: Sequence[Light] = (), lightpaints: Sequence[Lightpaint] = ()
) -> None:
    s.cvar("r_worldshader", ws)
    s.frame(EYE, _models(two), dlights=dlights, lightpaints=lightpaints, twod=caption(text), shot=True)


def _both_paths(s: Scene, mapname: str, text: str) -> None:
    """the map loaded, a frame on each path"""
    two = _load(s, mapname)
    for ws, path in PATHS:
        _shot(s, two, ws, f"{text}, {path}")


def _light_and_paint(s: Scene, mapname: str, light: str, paint: str) -> None:
    """the map loaded: the dynamic light on each path, then the paint stroke on the page program (r_worldshader 0), and
    the map loaded again (the paint stays in the lightmap) for the stroke on the world shader"""
    two = _load(s, mapname)
    for ws, path in PATHS:
        _shot(s, two, ws, f"{light}, {path}", dlights=[LIGHT])
    for ws, path in PATHS:
        if ws != PATHS[0][0]:
            two = _load(s, mapname)
        _shot(s, two, ws, f"{paint}, {path}", lightpaints=[PAINT])


@scene(
    "picture",
    "marked",
    same=[(3, 5), (4, 6), *((k, k + 6) for k in range(11, 17))],
    differ=[(1, 3, BELOW_CAPTION), (2, 4, BELOW_CAPTION)],
)
def world_finelightmaps(s: Scene) -> None:
    """fine lightmaps (BSPX DECOUPLED_LM) in a room of the maps of gen/bspxlight.py fine_maps(), two models standing on
    the floor's two halves, on the page program (r_worldshader 0) and on the world shader:
    1-2 gen_finelm: the wall a checkerboard of 4-unit luxels, the floor red on the left half and blue on the right, and
    each model lit by the colour under it (the light point reads the fine lightmap), over grey 16-unit lightmaps;
    3-4 r_finelightmaps 0 and the map loaded again: all grey; 5-6 gen_finelm_none, the map without the lump, which must
    give frames 3-4 (same=); 7-10 gen_finelm with a dynamic light on the wall and the floor, and a light-paint stroke on
    the wall, on the fine luxels; 11-16 twin a, ordinary 16-unit lightmaps of a pattern on the wall and the floor:
    plain, a dynamic light, a paint stroke; 17-22 twin b, the same pattern as fine lightmaps of 16-unit luxels on the
    texture axes over grey 16-unit ones, which must give twin a's frames exactly (same=): every reader of the lightmap
    frame (the polygon's lightmap coordinates, the world shader's axes, dynamic lights, light paint, the light point
    under the models) gives the same numbers through the fine frame as through the texture's. The maps have no water,
    sky or animated style, so nothing in view changes with the time"""
    s.cvar("r_directional_lighting", "0")
    s.cvar("r_finelightmaps", "1")
    _both_paths(s, "gen_finelm", FINE)
    s.cvar("r_finelightmaps", "0")
    _both_paths(s, "gen_finelm", GREY)
    s.cvar("r_finelightmaps", "1")
    _both_paths(s, "gen_finelm_none", GREY)
    _light_and_paint(s, "gen_finelm", FINE_LIGHT, FINE_PAINT)
    for twin in ("gen_finelm_twin_a", "gen_finelm_twin_b"):
        _both_paths(s, twin, "twin")
        _light_and_paint(s, twin, "twin: a dynamic light", "twin: light paint")
