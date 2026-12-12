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
"""the synthetic scenes: one file per scene, scenes/GROUP/NAME.py, with one @scene function NAME (common.py).

load() imports every file under the group folders, so a new scene is a new file. The scenes run group by group, in
GROUPS order (a group folder not in GROUPS comes after them, by name), and within a group by their order numbers.
"""

import importlib
import pkgutil

from scenes.common import SCENES, SceneSpec

GROUPS = ("limits", "entity", "animation", "models", "view", "twod", "state")


def run_order(spec: SceneSpec) -> tuple[int, str, int, str]:
    rank = GROUPS.index(spec.group) if spec.group in GROUPS else len(GROUPS)
    return rank, spec.group, spec.order, spec.name


def load() -> list[SceneSpec]:
    """every scene, in the order they run"""
    for module in pkgutil.walk_packages(__path__, f"{__name__}."):
        importlib.import_module(module.name)
    return sorted(SCENES, key=run_order)
