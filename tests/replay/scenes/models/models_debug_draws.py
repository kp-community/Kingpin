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
from scenes.common import BELOW_CAPTION, EYE, RF_TRANSLUCENT, caption, room, scene
from scenes.models.models_gltf_features import FOG


@scene("picture", [2, 4, 6, 8, 10, 12, 14, 16], differ=[(14, 16, BELOW_CAPTION)])
def models_debug_draws(s: Scene) -> None:
    """r_showbbox 1 over a model of two objects drawn opaque with its top object hidden, translucent and posed; the
    null model (the marker of a model that does not exist) opaque and translucent; models listed right after a brush
    entity and right after a null model; r_debug_lighting 1; a reflective model near the eye and far from it (its sight
    line per vertex, then per entity); a null model and a translucent model with boxes under the water of a map overlay
    (drawn between its translucent surfaces); and the null model with boxes in fog, then without the boxes"""
    door, two, bar, metal, pair = room(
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
        {"model": two, "origin": (180, 170, 0), "frame": 2, "invisible_objects": 2},
        {"model": two, "origin": (180, 120, 0), "frame": 2, **half},
        {"model": two, "origin": (180, 70, 0), "frame": 2, "anim": RPOSE_HANDLE},
    ]
    for _ in range(2):
        s.frame(
            EYE, boxes, poses=(poses, [(0, 0)]), twod=caption("boxes: opaque, top object hidden | translucent | posed")
        )
    s.cvar("r_showbbox", "0")
    marks: list[Entity] = [
        {"model": missing, "origin": (180, 150, 20)},
        {"model": missing, "origin": (180, 90, 20), **half},
    ]
    for _ in range(2):
        s.frame(EYE, marks, twod=caption("null model: opaque | in the translucent pass (it does not fade)"))
    order: list[Entity] = [
        {"model": door, "origin": (0, 0, 0)},
        {"model": two, "origin": (150, 190, 0)},
        {"model": missing, "origin": (150, 140, 20)},
        {"model": two, "origin": (150, 90, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, order, twod=caption("after a brush entity: a model | a null model | a model"))
    s.cvar("r_debug_lighting", "1")
    flat: list[Entity] = [
        {"model": two, "origin": (180, 180, 0)},
        {"model": bar, "origin": (180, 130, 0), "frame": 1},
        {"model": metal, "origin": (180, 80, 0), "angles": (0, 30, 0)},
    ]
    for _ in range(2):
        s.frame(EYE, flat, twod=caption("r_debug_lighting 1: models without their textures"))
    s.cvar("r_debug_lighting", "0")
    back: View = {"org": (8, 128, 56), "ang": (10, 0, 0)}
    reflective: list[Entity] = [
        {"model": pair, "origin": (100, 170, 16), "angles": (0, 25, 0)},
        {"model": pair, "origin": (235, 90, 16), "angles": (0, 25, 0)},
    ]
    for _ in range(2):
        s.frame(back, reflective, twod=caption("reflective model: sight line per vertex (near) | per entity (far)"))
    s.cvar("r_showbbox", "1")
    water: list[Entity] = [  # in room B, under the overlay's water
        {"model": missing, "origin": (400, 170, 8), **half},
        {"model": two, "origin": (400, 90, 0), **half},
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
        {"model": two, "origin": (200, 100, 0), "invisible_objects": 2},
        {"model": two, "origin": (200, 40, 0), **half},
    ]
    for _ in range(2):
        s.frame(EYE, fog, twod=caption("in fog: null model, opaque | translucent; boxes, top hidden | translucent"))
    s.cvar("r_showbbox", "0")
    for _ in range(2):
        s.frame(EYE, fog, twod=caption("in fog, r_showbbox 0: the same without the boxes"))
