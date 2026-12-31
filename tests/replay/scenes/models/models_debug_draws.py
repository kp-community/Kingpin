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
from gen.scene import IDENTITY, RPOSE_HANDLE, Entity, PoseRequest, Scene, View, turn
from scenes.common import EYE, RF_TRANSLUCENT, caption, room, scene
from scenes.models.models_gltf_features import FOG

POOL: tuple[tuple[float, float, float], ...] = ((400, 170, 8), (400, 90, 8))  # in room B, under the overlay's water


@scene("picture", [2, 4, 6, 8, 10, 12, 14])
def models_debug_draws(s: Scene) -> None:
    """r_showbbox 1 over a model of two objects drawn opaque, translucent and posed; the null model (the marker of a
    model that does not exist) opaque and translucent; models listed right after a brush entity and right after a null
    model; r_debug_lighting 1; a null model and a translucent model with boxes under the water of a map overlay (drawn
    between its translucent surfaces); and the null model with boxes in fog"""
    door, two, skin, metal, glass = room(
        s,
        "gen_ovl_rw",
        models=[
            "*1",
            "models/gen/twobox.mdx",
            "models/gen/feat_skin.mdx",
            "models/gen/feat_metal.mdx",
            "models/gen/alphapair.md2",
        ],
    )[0]
    missing = s.missing_model("models/gen/nosuch.mdx")
    poses: list[PoseRequest] = [{"pieces": [IDENTITY, turn(0, 90, (0, 0, 24))]}]
    half: Entity = {"flags": RF_TRANSLUCENT, "alpha": 0.5}

    s.cvar("r_showbbox", "1")
    boxes: list[Entity] = [
        {"model": two, "origin": (180, 170, 0), "frame": 2},
        {"model": two, "origin": (180, 120, 0), "frame": 2, **half},
        {"model": two, "origin": (180, 70, 0), "anim": RPOSE_HANDLE},
    ]
    for _ in range(2):
        s.frame(EYE, boxes, poses=(poses, [(0, 0)]), twod=caption("boxes: opaque | translucent | posed"))
    s.cvar("r_showbbox", "0")
    marks: list[Entity] = [
        {"model": missing, "origin": (180, 150, 20)},
        {"model": missing, "origin": (180, 90, 20), **half},
    ]
    for _ in range(2):
        s.frame(EYE, marks, twod=caption("null model: opaque | translucent"))
    order: list[Entity] = [
        {"model": door, "origin": (0, 0, 0)},
        {"model": two, "origin": (150, 190, 0)},
        {"model": missing, "origin": (150, 140, 20)},
        {"model": two, "origin": (150, 90, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, order, twod=caption("a model after a brush entity | a null model | a model after it"))
    s.cvar("r_debug_lighting", "1")
    flat: list[Entity] = [
        {"model": two, "origin": (180, 180, 0)},
        {"model": skin, "origin": (180, 130, 0), "frame": 1},
        {"model": metal, "origin": (180, 80, 0), "angles": (0, 30, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, flat, twod=caption("r_debug_lighting 1"))
    s.cvar("r_debug_lighting", "0")
    far: View = {"org": (8, 128, 56), "ang": (10, 0, 0)}
    reflective: list[Entity] = [
        {"model": glass, "origin": (100, 170, 16), "angles": (0, 25, 0)},
        {"model": glass, "origin": (235, 90, 16), "angles": (0, 25, 0)},
    ]
    for _ in range(2):
        s.frame(far, reflective, twod=caption("reflective model: sight line per vertex (near) | per entity (far)"))
    s.cvar("r_showbbox", "1")
    water: list[Entity] = [
        {"model": missing, "origin": POOL[0], **half},
        {"model": two, "origin": (POOL[1][0], POOL[1][1], 0), **half},
    ]
    for _ in range(2):
        s.frame(
            {"org": (300, 128, 70), "ang": (28, 0, 0)},
            water,
            twod=caption("translucent null model and boxes under water"),
        )
    s.x(FOG)
    fog: list[Entity] = [
        {"model": missing, "origin": (200, 190, 20)},
        {"model": missing, "origin": (200, 150, 20), **half},
        {"model": two, "origin": (200, 100, 0)},
        {"model": two, "origin": (200, 40, 0), **half},
    ]
    for _ in range(2):
        s.frame(EYE, fog, twod=caption("null model and boxes in fog"))
