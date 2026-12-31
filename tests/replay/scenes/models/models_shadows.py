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
from gen.scene import Entity, Scene
from scenes.common import (
    BELOW_CAPTION,
    EYE,
    RF2_DIR_LIGHTS,
    RF_DEPTHHACK,
    RF_SHELL_GREEN,
    RF_SHELL_RED,
    RF_TRANSLUCENT,
    caption,
    room,
    scene,
)
from scenes.entity.ent_shadows import lit

STYLES = ((1, "blended"), (0, "opaque"))


@scene(
    "picture",
    [2, 4, 6, 8, 10, 12],
    differ=[(2, 8, BELOW_CAPTION), (4, 10, BELOW_CAPTION), (6, 12, BELOW_CAPTION)],
)
def models_shadows(s: Scene) -> None:
    """each of the two shadow styles (gl_shadowstyle 1 blended, 0 opaque) with shadows on: a model with a colour shell
    (a shell entity casts no shadow, the model entity beside it does); a depth-hack model that is not a weapon; and a
    skinned model with the MD2 shadow, the MDX shadow and the MDX shadow under directional lighting"""
    shell, two, skin_md2, skin = room(
        s,
        models=[
            "models/gen/feat_shell.mdx",
            "models/gen/twobox.mdx",
            "models/gen/feat_skin_md2.mdx",
            "models/gen/feat_skin.mdx",
        ],
    )[0]
    s.cvar("gl_shadows", "1")
    for style, name in STYLES:
        s.cvar("gl_shadowstyle", str(style))
        ents: list[Entity] = [
            lit(shell, (170, 215, 12), (110, 150, 90)),
            lit(shell, (170, 170, 12), (110, 150, 90), flags=RF_SHELL_RED),
            lit(shell, (170, 125, 12), (110, 150, 90), flags=RF_SHELL_GREEN | RF_TRANSLUCENT, alpha=0.5),
            lit(shell, (170, 80, 12), (110, 150, 90)),
            lit(shell, (170, 80, 12), (110, 150, 90), flags=RF_SHELL_RED | RF_TRANSLUCENT, alpha=0.5),
            lit(shell, (170, 35, 12), (110, 150, 90), frame=1, oldframe=0, backlerp=0.5),
            lit(
                shell,
                (170, 35, 12),
                (110, 150, 90),
                flags=RF_SHELL_GREEN | RF_TRANSLUCENT,
                alpha=0.5,
                frame=1,
                oldframe=0,
                backlerp=0.5,
            ),
        ]
        for _ in range(2):
            s.frame(
                EYE, ents, twod=caption(f"{name}: a shell entity casts no shadow; the shadow is the model entity's")
            )
        hack: list[Entity] = [
            lit(two, (170, 170, 12), (110, 120, 90), flags=RF_DEPTHHACK),
            lit(two, (170, 100, 12), (110, 120, 90)),
        ]
        for _ in range(2):
            s.frame(EYE, hack, twod=caption(f"{name} shadows: a depth-hack model | a plain one"))
        skins: list[Entity] = [
            lit(skin_md2, (170, 190, 12), (110, 150, 90), frame=1),
            lit(skin, (170, 130, 12), (110, 150, 90), frame=1),
            lit(skin, (170, 70, 12), (110, 150, 90), frame=1, renderfx2=RF2_DIR_LIGHTS),
        ]
        for _ in range(2):
            s.frame(EYE, skins, twod=caption(f"{name} shadows, skinned: md2 | mdx | mdx, directional"))
