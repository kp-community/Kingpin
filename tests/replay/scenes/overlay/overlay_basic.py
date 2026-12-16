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
from gen.scene import Scene
from scenes.common import EYE, caption, room, scene


@scene("picture", "marked")
def overlay_basic(s: Scene) -> None:
    """a map with an overlay (gen_ovl.overlay.glb): its floor and its north wall are pieces of the overlay that hide the
    map's faces and carry their own textures, and a pillar of the overlay replaces nothing"""
    room(s, "gen_ovl")
    s.frame(EYE, [], twod=caption("overlay: replaced floor and wall, a pillar"), shot=True)
