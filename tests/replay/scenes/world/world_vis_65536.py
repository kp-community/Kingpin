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
from gen.visgrid import eye
from scenes.common import BELOW_CAPTION, caption, room, scene

BARS = "bars Z A B C D, left to right"


@scene(
    "picture",
    list(range(1, 11)),
    counts={
        1: {"batched": 0, "immediate": 4, "style": 4},
        2: {"batched": 2, "draws": 2, "immediate": 0, "style": 0},
        3: {"batched": 2, "draws": 2, "immediate": 0, "style": 0},
        4: {"batched": 2, "draws": 2, "immediate": 0, "style": 0},
        5: {"batched": 4, "draws": 4, "immediate": 1, "style": 1},
        6: {"batched": 5, "draws": 5, "immediate": 0, "style": 0},
        7: {"batched": 5, "draws": 5, "immediate": 0, "style": 0},
        8: {"batched": 5, "draws": 5, "immediate": 0, "style": 0},
        9: {"batched": 5, "draws": 5, "immediate": 0, "style": 0},
        10: {"batched": 5, "draws": 5, "immediate": 0, "style": 0},
    },
    logs=["world vertex buffer: 5 surfaces, 20 vertices"],
    differ=[(1, 7, BELOW_CAPTION), (1, 8, BELOW_CAPTION)],
)
def world_vis_65536(s: Scene) -> None:
    """a map of 65,536 leaves and 65,536 clusters (rows of 8,192 bytes), the most a map has, and five bars that are
    each listed by one leaf: the camera's own row and its probe's merged (the probe 16 units below the camera is in
    a leaf of another cluster) show Z, A (the camera's), B and C (the probe's, C in the highest cluster a leaf has,
    32,767), and with the same cluster of the camera and another of the probe the merged rows are marked again; a row
    with zeros for longer than its length, and a row that the file ends in, show Z and A; a camera with no cluster
    sees every bar, so does r_novis, and so does a probe with no cluster; with gl_lockpvs the marking of the frame
    before stays"""
    room(s, "gen_t3_vis65536")
    s.cvar("gl_clear", "1")
    s.frame(eye((60, 100)), twod=caption(f"two rows merged: Z A B C, not D ({BARS})"))
    s.frame(eye((60, 105)), twod=caption(f"the same cluster, another probe: Z A ({BARS})"))
    s.frame(eye((60, 102)), twod=caption(f"a row with too many zeros: Z A ({BARS})"))
    s.frame(eye((60, 103)), twod=caption(f"a row that the file ends in: Z A ({BARS})"))
    s.frame(eye((60, 104)), twod=caption(f"no cluster: all ({BARS})"))
    s.frame(eye((60, 104)), twod=caption(f"no cluster again: all ({BARS})"))
    s.cvar("r_novis", "1")
    s.frame(eye((60, 100)), twod=caption(f"r_novis: all ({BARS})"))
    s.frame(eye((60, 100)), twod=caption(f"r_novis again: all ({BARS})"))
    s.cvar("r_novis", "0")
    s.frame(eye((60, 101)), twod=caption(f"the probe has no cluster: all ({BARS})"))
    s.cvar("gl_lockpvs", "1")
    s.frame(eye((60, 102)), twod=caption(f"gl_lockpvs, in the cell of a row with Z A only: all ({BARS})"))
