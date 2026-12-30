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
shot as one frame. Retail calls only, so a scene also plays through GetRefAPI."""

from collections.abc import Mapping, Sequence

from gen import drawcvars, drawpaths, kindwall
from gen.drawpaths import ALIAS_MODELS, DRAWERS, ENTITY_FLAGS, VIEWS, ShotState
from gen.scene import Entity, Scene, View
from scenes.common import caption, map_end


def begin(s: Scene, mapname: str, fog: str) -> tuple[str, dict[str, str]]:
    """the map's registration as the engine does it: the board (inline model *1), the alias models, the sky and the
    fog ("" for none); returns the board's handle and each alias model's by name"""
    s.begin(mapname)
    board = s.model("*1")
    models = {path: s.model(path) for path in dict.fromkeys(m.model for m in ALIAS_MODELS.values())}
    if fog:
        map_end(s, kindwall.SKY, fog)
    else:
        map_end(s, kindwall.SKY)
    return board, {name: models[m.model] for name, m in ALIAS_MODELS.items()}


def entity_flags(names: Sequence[str]) -> Entity:
    """an entity's flags and renderfx2 fields from flag names (drawpaths.ENTITY_FLAGS)"""
    fields = {"flags": 0, "renderfx2": 0}
    for name in names:
        bit, which = ENTITY_FLAGS[name]
        fields[which] |= bit
    return {"flags": fields["flags"], "renderfx2": fields["renderfx2"]}


SCREEN_BLEND = (0.5, 0.2, 0.1, 0.3)
# a round picture stretched four times, so its edge has texels between clear and opaque
SCREEN_PIC = 'DrawStretchPic 32 352 128 128 "/pics/gen_icon.tga"'


def entities(state: ShotState, board: str, models: Mapping[str, str]) -> list[Entity]:
    """the shot's entities: none for the world, the board, or the alias models (with RF_GLOW and RF2_DIR_LIGHTS for
    the extra glow)"""
    surface = VIEWS[DRAWERS[state.drawer].view].surface
    if surface == "board":
        return [{"model": board, "frame": state.frame, **entity_flags(DRAWERS[state.drawer].flags)}]
    if surface != "alias":
        return []
    glow = ("RF_GLOW", "RF2_DIR_LIGHTS") if "glow" in state.extras else ()
    out: list[Entity] = []
    for name, m in ALIAS_MODELS.items():
        e: Entity = {"model": models[name], "origin": drawpaths.alias_origin(name), "angles": (0, m.yaw, 0)}
        e |= {"alpha": m.alpha, **entity_flags((*m.flags, *glow))}
        if m.lerp:
            e |= {"frame": 1, "oldframe": 0, "backlerp": state.backlerp}
        out.append(e)
    return out


def set_cvars(s: Scene, before: dict[str, str], after: dict[str, str]) -> None:
    """the cvar changes from one shot's values to the next's (a cvar left out is at its default)"""
    for name in sorted(before.keys() | after.keys()):
        old = before.get(name, drawcvars.CVARS[name].default)
        new = after.get(name, drawcvars.CVARS[name].default)
        if old != new:
            s.cvar(name, new)


def play(s: Scene, plan: Sequence[ShotState], mapname: str, fog: str = "") -> None:
    """registers the map, then plays each shot as one frame, saved (marked) unless it is a warm-up; a shot with a
    restart sets its cvars, restarts the renderer and registers the map again"""
    cvars: dict[str, str] = {}
    board: str = ""
    models: dict[str, str] = {}
    for k, state in enumerate(plan):
        set_cvars(s, cvars, dict(state.cvars))
        cvars = dict(state.cvars)
        if state.restart:
            s.restart()
        if state.restart or k == 0:
            board, models = begin(s, mapname, fog)
        v = VIEWS[DRAWERS[state.drawer].view]
        screen = "screen" in state.extras
        view: View = {"org": v.org, "ang": (0, v.yaw, 0), **({"blend": SCREEN_BLEND} if screen else {})}
        s.frame(
            view,
            entities(state, board, models),
            dlights=drawpaths.dlights(DRAWERS[state.drawer].view) if state.dlight else [],
            styles={1: (state.style,) * 3},
            dt=state.time - s.time,
            twod=([SCREEN_PIC] if screen else []) + caption(state.caption),
            shot=not state.warm,
        )
