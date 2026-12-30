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
"""kindwall_scene.py: plays the draw-path map's shots (drawpaths.ShotState) on its wall: the registration, and each
shot as one frame."""

from collections.abc import Sequence

from gen.drawpaths import ShotState
from gen.scene import Scene


def begin(s: Scene, mapname: str) -> list[str]:
    """the map's registration: the board's inline model, the alias models and the sky; returns the model handles"""
    raise NotImplementedError(s, mapname)


def play(s: Scene, plan: Sequence[ShotState]) -> None:
    """each shot as one frame, marked (saved) unless it is a warm-up"""
    raise NotImplementedError(s, plan)
