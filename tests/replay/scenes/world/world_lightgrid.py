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

from gen.bspxlight import MIX_GRID, MIX_Y, MODEL
from gen.scene import Entity, Scene
from scenes.common import BELOW_CAPTION, EYE, RF2_DIR_LIGHTS, caption, room, scene

TWOBOX = "models/gen/twobox.mdx"
DARK = "no grid, or the grid occluded at the model: dark as the floor under it"


def _model(handle: str, origin: tuple[float, float, float]) -> Entity:
    """the model as the game sends it (with directional lights asked for, none given)"""
    return {"model": handle, "origin": origin, "angles": (0, 30, 0), "renderfx2": RF2_DIR_LIGHTS, "num_dir_lights": 0}


def _shot(s: Scene, handle: str, directional: str, text: str) -> None:
    s.cvar("r_directional_lighting", directional)
    s.frame(EYE, [_model(handle, MODEL)], twod=caption(text), shot=True)


@scene("picture", "marked", same=[(3, 5)], differ=[(1, 3, BELOW_CAPTION), (2, 4, BELOW_CAPTION)])
def world_lightgrid(s: Scene) -> None:
    """a model over room A's dark floor in the maps of a BSPX light grid (gen/bspxlight.py), the same dark two-room map
    with different grids: a grid bright at the model (a node over eight leaves), with r_directional_lighting 0 (the
    light point alone) and 2 (its floor term); the map without the grid, at 0 and 2; a grid whose block holding the
    model is occluded, which must give the frame of the map without the grid (same=); and three models on a grid of a
    red row and a blue row 128 units apart: at the red row, halfway (lit by the mix of the two, neither colour alone)
    and at the blue row. The maps have no water or sky, so nothing in view changes with the time and the frames of two
    maps can be equal"""
    (two,), _ = room(s, "gen_lgrid", models=[TWOBOX])
    _shot(s, two, "0", "the grid bright at the model: the model is bright")
    _shot(s, two, "2", "r_directional_lighting 2: the floor term from the bright grid")
    (two,), _ = room(s, "gen_lgrid_none", models=[TWOBOX])
    _shot(s, two, "0", DARK)
    _shot(s, two, "2", "r_directional_lighting 2 without the grid: dark")
    (two,), _ = room(s, "gen_lgrid_occl", models=[TWOBOX])
    _shot(s, two, "0", DARK)
    (two,), _ = room(s, "gen_lgrid_mix", models=[TWOBOX])
    s.cvar("r_directional_lighting", "0")
    x, z = MIX_GRID[2][0], MIX_GRID[2][2]
    s.frame(
        EYE,
        [_model(two, (x, y, z)) for y in MIX_Y],
        twod=caption("left: at the red grid row, middle: halfway, their mix, right: the blue row"),
        shot=True,
    )
