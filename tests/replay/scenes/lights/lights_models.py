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

from gen.lightsroom import EMITTER_MODEL, EYE, SPEC_MODEL, VIEW, around, enter, point, show, spot
from gen.scene import RLIGHT_SHADOWS, Entity, Scene
from scenes.common import BELOW_CAPTION, RF2_DIR_LIGHTS, RF2_PASSALPHA, RF_TRANSLUCENT, scene, view_weapon

WHITE = (1.0, 1.0, 1.0)
ROW_X = 180.0  # the models stand in a row across the hall, in front of the pillar
HOVER = 90.0  # the floating models' height: the floor is beyond a small light's reach
LIGHT_AT_ROW = (130.0, 256.0, 100.0)
FLOATING = (200.0, 256.0, HOVER)
NEAR_FLOATING = (170.0, 256.0, HOVER + 12.0)  # 14 units in front of the floating box's near face
AROUND_FLOATING = around(VIEW, (200.0, 256.0, HOVER + 12.0), 40)
SHADOW = around(VIEW, (215.0, 256.0, 0.0), 48)


@scene(
    "picture",
    "marked",
    counts={14: {"sprites": 1}, 15: {"sprites": 2}},
    same=[(2, 4, BELOW_CAPTION), (8, 9, AROUND_FLOATING), (10, 11, AROUND_FLOATING)],
    differ=[
        (2, 3, BELOW_CAPTION),
        (6, 7, SHADOW),
        (12, 13, AROUND_FLOATING),
        (16, 17, BELOW_CAPTION),
        (18, 19, BELOW_CAPTION),
        (20, 21, BELOW_CAPTION),
    ],
)
def lights_models(s: Scene) -> None:
    """gen_lights with models in a row: a box MDX, a box MDX with directional lighting, a box MDX with a .props
    that asks for a specular highlight, and a glTF ball with a metal-roughness texture. 1: no light. 2: a point
    light beside the row: each model lit from its side. 3: the same light with r_lights 0: the picture of 1. 4:
    a view weapon with a light beside it (the pass stays on the weapon). 5: a spot with the shadow flag over a
    box MDX whose entry is the light's holder: the box casts no shadow on the floor. 6: the same spot with no
    holder: the box's shadow is on the floor. 7, 8: a translucent model with a small light in front of it, and
    the same with r_lights 0: the same picture (a translucent model takes no scene light). 9, 10: the same with
    a fading model. 11, 12: the same box opaque, lit and with r_lights 0: the light shows on it. 13, 14: a model
    that emits sprites, lit and with r_lights 0. Each frame's draw emits one sprite: one is alive in the lit
    frame and two in the next; a light pass that submitted the mesh again would emit a second. 15, 16: a glTF box
    with pbr shading under the point light, lit and with r_lights 0: the light shows on it. 17, 18: a glTF box with
    an alpha mask under the shadowed spot, and under the same spot without the shadow flag: the cut-out holes of the
    mask are in the shadow. 19, 20: a skinned glTF bar, the same two: the bar's shadow. The frame numbers of the
    counts and the pairs are one past the numbers here (frame 1 is the warm-up)"""
    models = [
        "models/gen/twobox.mdx",
        SPEC_MODEL,
        "models/gen/feat_metal.mdx",
        "models/gen/feat_gun.mdx",
        EMITTER_MODEL,
        "models/gen/pbrbox.mdx",
        "models/gen/feat_mask1.mdx",
        "models/gen/feat_skin.mdx",
    ]
    (box, spec, metal, gun, emitter, pbr, mask, bar), _ = enter(s, models=models)
    row: list[Entity] = [
        {"model": box, "origin": (ROW_X, 340.0, 0.0)},
        {"model": box, "origin": (ROW_X, 290.0, 0.0), "renderfx2": RF2_DIR_LIGHTS, "num_dir_lights": 0},
        {"model": spec, "origin": (ROW_X, 220.0, 0.0)},
        {"model": metal, "origin": (ROW_X, 160.0, 0.0)},
    ]
    beside = [point(LIGHT_AT_ROW, WHITE, 250.0)]
    show(s, "models in a row, no light", (), VIEW, row)
    show(s, "a point light beside the row", beside, VIEW, row)
    s.cvar("r_lights", "0")
    show(s, "the same with r_lights 0", beside, VIEW, row)
    s.cvar("r_lights", "1")
    held: list[Entity] = [{**view_weapon(gun), "origin": (EYE[0] + 30.0, EYE[1] - 8.0, EYE[2] - 16.0)}]
    show(s, "view weapon with a light beside it", [point((EYE[0] + 20.0, 256.0, 90.0), WHITE, 120.0)], VIEW, held)
    caster = spot((120.0, 256.0, 150.0), (180.0, 256.0, 0.0), WHITE, 300.0, (80.0, 40.0), flags=RLIGHT_SHADOWS)
    under: list[Entity] = [{"model": box, "origin": (ROW_X, 256.0, 0.0)}]
    show(s, "holder: the box casts no shadow", [{**caster, "holder": 1}], VIEW, under, keys=[1])
    show(s, "no holder: the box's shadow is on the floor", [caster], VIEW, under, keys=[1])
    small = [point(NEAR_FLOATING, WHITE, 40.0)]
    translucent: list[Entity] = [{"model": box, "origin": FLOATING, "flags": RF_TRANSLUCENT, "alpha": 0.5}]
    fading: list[Entity] = [
        {"model": box, "origin": FLOATING, "flags": RF_TRANSLUCENT, "alpha": 0.5, "renderfx2": RF2_PASSALPHA}
    ]
    opaque: list[Entity] = [{"model": box, "origin": FLOATING}]
    for text, ents in (("translucent model", translucent), ("fading model", fading), ("opaque model", opaque)):
        show(s, f"{text}, a small light in front", small, VIEW, ents)
        s.cvar("r_lights", "0")
        show(s, f"{text}, r_lights 0", small, VIEW, ents)
        s.cvar("r_lights", "1")
    sprays: list[Entity] = [{"model": emitter, "origin": FLOATING}]
    show(s, "a model that emits sprites, lit", small, VIEW, sprays)
    s.cvar("r_lights", "0")
    show(s, "the same with r_lights 0", small, VIEW, sprays)
    s.cvar("r_lights", "1")
    # from the side, so that the shadow falls beside the model where the view sees it
    side_at, side_aim = (ROW_X, 170.0, 120.0), (ROW_X, 256.0, 0.0)
    side = spot(side_at, side_aim, WHITE, 300.0, (90.0, 50.0), flags=RLIGHT_SHADOWS)
    plain = spot(side_at, side_aim, WHITE, 300.0, (90.0, 50.0))

    def standing(model: str) -> list[Entity]:
        return [{"model": model, "origin": (ROW_X, 256.0, 0.0)}]

    show(s, "a pbr box, lit", beside, VIEW, standing(pbr))
    s.cvar("r_lights", "0")
    show(s, "a pbr box, r_lights 0", beside, VIEW, standing(pbr))
    s.cvar("r_lights", "1")
    for text, model in (("a masked box", mask), ("a skinned bar", bar)):
        show(s, f"{text}, its shadow", [side], VIEW, standing(model))
        show(s, f"{text}, a spot with no shadow", [plain], VIEW, standing(model))
