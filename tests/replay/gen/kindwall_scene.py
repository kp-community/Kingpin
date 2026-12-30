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

from collections.abc import Sequence

from gen import drawcvars, drawpaths, kindwall
from gen.drawpaths import ALIAS_MODELS, DRAWERS, ENTITY_FLAGS, VIEWS, ShotState
from gen.scene import Entity, Scene, View
from scenes.common import caption

NO_FOG = "0 0,0,0 0 0,0,0"  # SetEnvironmentMap's arguments for a map without fog


def begin(s: Scene, mapname: str, fog: str = "") -> list[str]:
    """the map's registration as the engine does it: the board (inline model *1), the alias models, the sky and the
    fog; returns the board's handle, then each alias model's in ALIAS_MODELS' order"""
    s.begin(mapname)
    board = s.model("*1")
    paths = {m.model: "" for m in ALIAS_MODELS.values()}
    for path in paths:
        paths[path] = s.model(path)
    s.sky(kindwall.SKY)
    s.x(f"SetEnvironmentMap {fog or NO_FOG}")
    s.end()
    return [board, *[paths[m.model] for m in ALIAS_MODELS.values()]]


def entity_flags(names: Sequence[str]) -> Entity:
    """an entity's flags and renderfx2 fields from flag names (drawpaths.ENTITY_FLAGS)"""
    fields = {"flags": 0, "renderfx2": 0}
    for name in names:
        bit, which = ENTITY_FLAGS[name]
        fields[which] |= bit
    return {"flags": fields["flags"], "renderfx2": fields["renderfx2"]}


WEAPON: Entity = {"origin": (30, -10, 300), "angles": (0, 200, 0)}  # the view weapon, in front of the wall's eye
PARTICLES = [((200, y, z), 0xD0 + (y + z) % 16, 1.0) for y in range(-60, 61, 12) for z in range(260, 381, 12)]
SCREEN_BLEND = (0.5, 0.2, 0.1, 0.3)
# a round picture stretched four times, so its edge has texels between clear and opaque
SCREEN_PIC = 'DrawStretchPic 32 352 128 128 "/pics/gen_icon.tga"'


def entities(state: ShotState, handles: Sequence[str]) -> list[Entity]:
    """what the shot sends: the board, or the alias models (with RF_GLOW and RF2_DIR_LIGHTS when it has the extra
    glow), and the view weapon when it has the extra weapon"""
    surface = VIEWS[DRAWERS[state.drawer].view].surface
    out: list[Entity] = []
    if surface == "board":
        out.append({"model": handles[0], "frame": state.frame, **entity_flags(DRAWERS[state.drawer].flags)})
    elif surface == "alias":
        glow = ("RF_GLOW", "RF2_DIR_LIGHTS") if "glow" in state.extras else ()
        for (name, m), handle in zip(ALIAS_MODELS.items(), handles[1:], strict=True):
            e: Entity = {"model": handle, "origin": drawpaths.alias_origin(name), "angles": (0, m.yaw, 0)}
            e |= {"alpha": m.alpha, **entity_flags((*m.flags, *glow))}
            if m.lerp:
                e |= {"frame": 1, "oldframe": 0, "backlerp": state.backlerp}
            out.append(e)
    if "weapon" in state.extras:
        out.append({"model": handles[1], **WEAPON, **entity_flags(("RF_WEAPONMODEL", "RF_DEPTHHACK", "RF_MINLIGHT"))})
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
    handles: list[str] = []
    for k, state in enumerate(plan):
        if state.restart or k == 0:
            set_cvars(s, cvars, dict(state.cvars))
            cvars = dict(state.cvars)
            if state.restart:
                s.restart()
            handles = begin(s, mapname, fog)
        set_cvars(s, cvars, dict(state.cvars))
        cvars = dict(state.cvars)
        v = VIEWS[DRAWERS[state.drawer].view]
        screen = "screen" in state.extras
        view: View = {"org": v.org, "ang": (0, v.yaw, 0), **({"blend": SCREEN_BLEND} if screen else {})}
        style = state.style
        s.frame(
            view,
            entities(state, handles),
            dlights=drawpaths.dlights(DRAWERS[state.drawer].view) if state.dlight else [],
            particles=PARTICLES if "particles" in state.extras else [],
            styles={1: (style, style, style)} if style != 1 else {},
            dt=state.time - s.time,
            twod=([SCREEN_PIC] if screen else []) + caption(state.caption),
            shot=not state.warm,
        )
