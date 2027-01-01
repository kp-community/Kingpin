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
from gen.scene import AnimRequest, Entity, Light, Scene
from scenes.common import BELOW_CAPTION, EYE, RF2_DIR_LIGHTS, caption, room, scene
from scenes.entity.ent_shadows import lit

MODELS = [
    "models/gen/feat_skin.mdx",
    "models/gen/feat_panel.mdx",
    "models/gen/feat_mask1.mdx",
    "models/gen/feat_mask2.mdx",
    "models/gen/feat_mask_same.mdx",
    "models/gen/feat_metal.mdx",
    "models/gen/feat_pbr_packed.mdx",
    "models/gen/feat_pbr_own.mdx",
    "models/gen/feat_skin_pbr.mdx",
    "models/gen/anim.mdx",
    "models/gen/feat_morph.mdx",
    "models/gen/feat_dlight.mdx",
]
# the fog of state_sky_fog: brown, density 0.004
FOG = "SetEnvironmentMap 0.004 0.5,0.4,0.3 0.002 0.3,0.3,0.4"


def two_lights(model: str, origin: tuple[float, float, float], **fields: object) -> Entity:
    """an entity under directional lighting with two static lights, a warm one and a cool one"""
    e: Entity = {
        "model": model,
        "origin": origin,
        "renderfx2": RF2_DIR_LIGHTS,
        "num_dir_lights": 2,
        "light_colors": (1, 0.85, 0.6, 0.3, 0.4, 1, 0, 0, 0),
        "light_intensities": (300, 250, 0),
        "light_orgs": (110, 230, 90, 110, 20, 90, 0, 0, 0, 0),
    }
    e.update(fields)  # type: ignore[typeddict-item]
    return e


@scene("picture", [2, 4, 6, 8, 10, 12, 14, 16], differ=[(14, 16, BELOW_CAPTION)])
def models_gltf_features(s: Scene) -> None:
    """glTF replacements, each frame drawn twice and the second one saved: a skinned model in its two poses and half
    way between; a double-sided panel with a texture transform and emission, from the front, the back and turned; an
    alpha mask with one material, with two materials of different cutoffs and with two of the same cutoff; a
    metal-roughness image with a specular highlight and an environment image; pbr with a normal map and occlusion
    packed with the metallic-roughness image, in an image of its own, and on a skinned model; a request of three
    frames on an MDX model and on a pbr morph model; the models under two directional lights and a dynamic light, with
    a ball lit per vertex by the dynamic light; and the same in fog"""
    bar, panel, mask1, mask2, mask_same, metal, packed, own, bar_pbr, anim, morph, ball = room(s, models=MODELS)[0]
    light: Light = ((130, 100, 70), (1.0, 0.9, 0.8), 220.0)
    blend: list[AnimRequest] = [
        {"samples": [(1.0, 0, 8, 1, 0.5), (4.0, 0, 8, 1, 0.3), (6.0, 0, 8, 1, 0.2)]},
        {"samples": [(0.0, 0, 4, 1, 0.5), (1.0, 0, 4, 1, 0.3), (3.0, 0, 4, 1, 0.2)]},
    ]
    together: list[Entity] = [
        two_lights(bar, (190, 220, 0), frame=1),
        two_lights(panel, (190, 185, 0), angles=(0, 150, 0)),
        two_lights(mask2, (190, 150, 0), angles=(0, 40, 0)),
        two_lights(metal, (190, 115, 0), angles=(0, 30, 0)),
        two_lights(packed, (190, 80, 0), angles=(0, 30, 0)),
        {"model": ball, "origin": (190, 45, 0)},
    ]
    cases: list[tuple[str, list[Entity], list[Light], list[AnimRequest] | None, bool]] = [
        (
            "skinned: pose 0 | pose 1 | half way",
            [
                {"model": bar, "origin": (180, 170, 0), "angles": (0, 30, 0)},
                {"model": bar, "origin": (180, 128, 0), "angles": (0, 30, 0), "frame": 1},
                {
                    "model": bar,
                    "origin": (180, 86, 0),
                    "angles": (0, 30, 0),
                    "frame": 1,
                    "oldframe": 0,
                    "backlerp": 0.5,
                },
            ],
            [],
            None,
            False,
        ),
        (
            "double sided, transform, emission: front | back | turned",
            [
                {"model": panel, "origin": (180, 170, 0)},
                {"model": panel, "origin": (180, 120, 0), "angles": (0, 180, 0)},
                {"model": panel, "origin": (180, 70, 0), "angles": (0, 60, 0)},
            ],
            [],
            None,
            False,
        ),
        (
            "alpha mask: one material | two, cutoffs 0.25 and 0.75 | two, both 0.5",
            [
                {"model": mask1, "origin": (150, 180, 0), "angles": (0, 40, 0)},
                {"model": mask2, "origin": (150, 128, 0), "angles": (0, 40, 0)},
                {"model": mask_same, "origin": (150, 76, 0), "angles": (0, 40, 0)},
            ],
            [],
            None,
            False,
        ),
        (
            "metal-roughness image: highlight and environment",
            [
                lit(metal, (180, 170, 0), (110, 200, 90), angles=(0, 30, 0)),
                lit(metal, (180, 100, 0), (110, 200, 90), angles=(0, 120, 0)),
            ],
            [],
            None,
            False,
        ),
        (
            "pbr, normal map: occlusion in the metal-roughness image | in its own | skinned",
            [
                {"model": packed, "origin": (180, 180, 0), "angles": (0, 30, 0)},
                {"model": own, "origin": (180, 130, 0), "angles": (0, 30, 0)},
                {"model": bar_pbr, "origin": (180, 80, 0), "angles": (0, 30, 0), "frame": 1},
            ],
            [],
            None,
            False,
        ),
        (
            "three frames blended: an mdx model | a pbr glTF morph model",
            [
                {"model": anim, "origin": (180, 150, 0), "angles": (0, 90, 0), "anim": 1},
                {"model": morph, "origin": (180, 90, 0), "angles": (0, 30, 0), "anim": 2},
            ],
            [],
            blend,
            False,
        ),
        ("two directional lights and a dynamic light", together, [light], None, False),
        ("the same in fog", together, [light], None, True),
    ]
    for text, ents, dlights, anims, fog in cases:
        if fog:
            s.x(FOG)
        for _ in range(2):
            s.frame(EYE, ents, dlights=dlights, anims=anims, twod=caption(text))
